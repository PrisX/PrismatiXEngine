// The rollback ring keeps a step as the change from the step before, with a
// whole step every RollbackHistory::kKeyframeInterval steps. Random play of
// a Story with choices, calls, loops, list edits, transitions, music and
// full-screen text, with random rollbacks, backlog jumps, language switches
// and save round trips, checks that every step restores byte for byte the
// state a ring of full snapshots (kept here, in the test only) holds.
//
// Eight seeds of 250 actions each. A sanitized build (Debug with ASan and
// UBSan) runs this code some 70 times slower, so it plays one seed of 100
// actions, with the expectations scaled to match: every kind of action still
// runs there, under the sanitizers.

#include "Engine/Audio/AudioEngine.h"
#include "Engine/Graphics/AssetCache.h"
#include "Engine/Graphics/Renderer2D.h"
#include "Engine/IO/VFS.h"
#include "Engine/Progression/RollbackHistory.h"
#include "Engine/Progression/SaveJsonInternal.h"
#include "Engine/Progression/SaveSystem.h"
#include "Engine/SDK/RuntimeIr.h"
#include "Engine/Session/RuntimeIrAdapter.h"
#include "Engine/Session/RuntimeSession.h"
#include "Engine/Session/StoryRelocalize.h"
#include "Engine/VN/Runtime/Backlog.h"
#include "Engine/VN/Runtime/VM.h"
#include "Engine/VN/Runtime/VariableStore.h"
#include "Tests/TestSupport/TestHarness.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

using px::progress::RollbackHistory;
using px::progress::SaveSnapshot;

int g_failures = 0;

void ShowDifference(const std::string& left, const std::string& right) {
    std::size_t at = 0;
    while (at < left.size() && at < right.size() && left[at] == right[at]) ++at;
    const std::size_t from = at > 150 ? at - 150 : 0;
    std::cerr << "  compact: " << left.substr(from, 300) << "\n  full:    " << right.substr(from, 300) << '\n';
}

void Expect(const bool condition, const std::string& what) {
    if (condition) return;
    ++g_failures;
    std::cerr << "FAIL: " << what << '\n';
}

// The Story's program; `translated`: in another language, every line with
// other words and the same identities, as a locale's program lines up.
std::shared_ptr<const px::vn::Program> LoadIr(const char* path, const bool translated) {
    std::ifstream file(path, std::ios::binary);
    assert(file.good());
    std::ostringstream text;
    text << file.rdbuf();
    auto parsed = px::sdk::ParseRuntimeIr(text.str());
    assert(parsed.Valid());
    if (translated)
        for (auto& operation : parsed.document.operations)
            if (const auto words = operation.arguments.find("text"); words != operation.arguments.end())
                words->second = "【訳】" + words->second;
    px::vn::Program compiled = px::CompileRuntimeIr(parsed.document);
    assert(compiled.errors.empty());
    return std::make_shared<const px::vn::Program>(std::move(compiled));
}

// The Player's rollback checkpoint of the session (PlayerApp::MakeSnapshot),
// with the full-screen text page the Player keeps beside it.
SaveSnapshot Checkpoint(px::RuntimeSession& session, const std::uint64_t playtimeMs,
                        const std::vector<px::vn::BacklogEntry>& nvlLines) {
    const auto state = session.CaptureState(playtimeMs, false);
    SaveSnapshot snapshot;
    snapshot.gameId = "rollback-property";
    snapshot.packageFingerprint = "fingerprint";
    snapshot.contentVersion = "1";
    snapshot.anchor = {session.VM().CurrentDocumentId(), session.VM().CurrentSourceId(),
                       session.VM().CurrentOperationId()};
    snapshot.runtimeProgram = state.runtimeProgram;
    snapshot.scriptPath = state.vm.scriptPath;
    snapshot.pc = session.VM().SavePoint();
    snapshot.chapter = state.vm.chapter;
    snapshot.bgmPath = state.vm.currentBgm;
    snapshot.stage = state.stage;
    snapshot.audio = state.audio;
    snapshot.typedVariables = state.typedVariables;
    snapshot.vm = state.vm;
    snapshot.dialogue = state.dialogue;
    snapshot.routes = state.routes;
    snapshot.timelines = state.timelines;
    snapshot.animationClips = state.animationClips;
    snapshot.ui = state.ui;
    snapshot.nvlMode = !nvlLines.empty();
    snapshot.nvlLines = nvlLines;
    snapshot.playtimeMs = playtimeMs;
    snapshot.timestamp = 1'700'000'000 + playtimeMs / 1000;
    return snapshot;
}

// What a save writes of a state: the bytes the two rings must agree on.
std::string Bytes(const SaveSnapshot& snapshot) {
    const auto text = px::progress::SerializeSaveEnvelope(snapshot);
    assert(text);
    return *text;
}

// The ring as it was before steps were kept as changes: a full snapshot per
// step, with the same step bookkeeping, and the bytes a save writes of it
// (serialized once: the snapshot never changes while it is held).
struct FullRing {
    struct Entry {
        SaveSnapshot checkpoint;
        RollbackHistory::Step step;
        std::string bytes;
    };
    std::deque<Entry> entries;
    std::size_t capacity = 64;

    void Record(SaveSnapshot checkpoint, const std::uint64_t first, const std::uint64_t last, const bool flowsOn,
                const bool startsWithLine) {
        std::string bytes = Bytes(checkpoint);
        Entry entry{std::move(checkpoint), {first, last, flowsOn}, std::move(bytes)};
        if (!entries.empty() && entries.back().step.flowsOn && startsWithLine) {
            entry.step.firstBacklogSequence = entries.back().step.firstBacklogSequence;
            entries.pop_back();
        }
        entries.push_back(std::move(entry));
        while (entries.size() > capacity) entries.pop_front();
    }
    std::optional<std::size_t> Find(const std::uint64_t sequence) const {
        for (std::size_t index = entries.size(); index > 0; --index) {
            const auto& step = entries[index - 1].step;
            if (sequence >= step.firstBacklogSequence && sequence <= step.backlogSequence) return index - 1;
        }
        return std::nullopt;
    }
    void TruncateAfter(const std::size_t index) {
        if (index + 1 < entries.size())
            entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(index + 1), entries.end());
    }
};

// What PlayerApp::ApplyRollback restores from a step.
px::RuntimeSession::GameState StateOf(const SaveSnapshot& snapshot, const std::uint64_t backlogSequence,
                                      const std::vector<px::vn::BacklogEntry>& backlog) {
    px::RuntimeSession::GameState state;
    state.vm = snapshot.vm;
    state.dialogue = snapshot.dialogue;
    state.typedVariables = snapshot.typedVariables;
    state.stage = snapshot.stage;
    state.audio = snapshot.audio;
    state.routes = snapshot.routes;
    state.timelines = snapshot.timelines;
    state.animationClips = snapshot.animationClips;
    state.ui = snapshot.ui;
    state.runtimeProgram = snapshot.runtimeProgram;
    for (const auto& entry : backlog)
        if (entry.sequence <= backlogSequence) state.backlog.push_back(entry);
    return state;
}

// A step in another language (PlayerApp::PlaceRollbackStep without moving it).
RollbackHistory::Rewrite Relocalize(SaveSnapshot& step, const RollbackHistory::Step& meta,
                                    const std::shared_ptr<const px::vn::Program>& program, const std::string& path,
                                    const std::string& locale, const px::RuntimeSession& session) {
    const auto& backlog = session.Backlog().Entries();
    if (std::ranges::none_of(backlog, [&meta](const auto& line) { return line.sequence == meta.backlogSequence; }))
        return RollbackHistory::Rewrite::Drop;
    auto state = StateOf(step, meta.backlogSequence, {});
    std::vector<px::vn::BacklogEntry> history;
    for (const auto& entry : backlog)
        if (entry.sequence <= meta.backlogSequence) history.push_back(entry);
    if (!px::RelocalizeRuntimeState(state, program, path, {}, session.Variables(), locale, &history))
        return RollbackHistory::Rewrite::Fail;
    step.vm = state.vm;
    step.dialogue = state.dialogue;
    step.runtimeProgram = state.runtimeProgram;
    step.scriptPath = path;
    step.pc = state.vm.pc;
    return RollbackHistory::Rewrite::Keep;
}

struct Totals {
    std::size_t steps = 0;
    std::size_t compactBytes = 0;
    std::size_t fullBytes = 0;
    double restoreMs = 0;
    std::size_t restored = 0;
    std::size_t rollbacks = 0;
    std::size_t jumps = 0;
    std::size_t switches = 0;
    std::size_t saves = 0;
};

void Play(const unsigned seed, const int actions, const std::shared_ptr<const px::vn::Program>& zh,
          const std::shared_ptr<const px::vn::Program>& ja, px::RuntimeSession::Services services, Totals& totals) {
    std::mt19937 rng(seed);
    const auto chance = [&rng](const int percent) {
        return std::uniform_int_distribution<int>(0, 99)(rng) < percent;
    };
    px::RuntimeSession session(services);
    session.VM().SetDefaultTextSpeed(0);
    const std::string zhPath = "memory://rollback-property.pxir";
    const std::string jaPath = "memory://rollback-property.ja-JP.pxir";
    bool japanese = false;
    // The Story's [var]s, as the game catalogue declares them.
    auto& variables = session.Variables();
    variables.Reset(false);
    variables.SetTextLocale("zh-TW");
    variables.SetValue("所持品", px::vn::Value(px::VariantArray{}));
    variables.SetValue("回数", px::vn::Value(std::int64_t{0}));
    variables.SetValue("名前", px::vn::Value(std::string("湊")));
    const bool started = session.StartPreparedRuntimeIr(zh, zhPath, false);
    assert(started);
    (void)started;
    RollbackHistory ring;
    FullRing full;
    std::uint64_t seen = 0;
    std::uint64_t now = 1000;
    // The NVL page: the lines it shows grow, and a new page starts now and then.
    std::vector<px::vn::BacklogEntry> nvlLines;
    const auto context = [&](const std::string& what) { return "seed " + std::to_string(seed) + ": " + what; };

    // Every step of the two rings, byte for byte.
    const auto compareAll = [&](const std::string& when) {
        Expect(ring.size() == full.entries.size(), context(when + ": the rings have as many steps"));
        for (std::size_t index = 0; index < std::min(ring.size(), full.entries.size()); ++index) {
            const auto restored = ring.Snapshot(index);
            const std::string& expected = full.entries[index].bytes;
            const std::string actual = restored ? Bytes(*restored) : std::string();
            if (restored && actual != expected) ShowDifference(actual, expected);
            Expect(restored && actual == expected &&
                       restored->runtimeProgram == full.entries[index].checkpoint.runtimeProgram,
                   context(when + ": step " + std::to_string(index) + " restores the full snapshot"));
            Expect(ring[index].firstBacklogSequence == full.entries[index].step.firstBacklogSequence &&
                       ring[index].backlogSequence == full.entries[index].step.backlogSequence &&
                       ring[index].flowsOn == full.entries[index].step.flowsOn,
                   context(when + ": step " + std::to_string(index) + " shows the same lines"));
        }
    };
    // What PlayerApp::RecordStorySteps does after each frame.
    const auto record = [&] {
        const auto added = session.Backlog().EntriesAfter(seen);
        if (added.empty()) return;
        if (nvlLines.size() > 6 || chance(10)) nvlLines.clear();
        nvlLines.insert(nvlLines.end(), added.begin(), added.end());
        auto checkpoint = Checkpoint(session, now, nvlLines);
        const bool flowsOn = checkpoint.dialogue.state.advanceAtEnd;
        const bool kept = ring.Record(checkpoint, added.front().sequence, added.back().sequence, flowsOn,
                                      !added.front().isChoice);
        Expect(kept, context("a checkpoint a save can keep is a step"));
        full.Record(std::move(checkpoint), added.front().sequence, added.back().sequence, flowsOn,
                    !added.front().isChoice);
        seen = session.Backlog().LastSequence();
    };
    const auto frames = [&](const int count) {
        for (int frame = 0; frame < count; ++frame) {
            now += 50;
            session.Update(now, 0.05f);
            record();
        }
    };
    // Restores step `index` of the ring as the Player does, after checking it.
    const auto restore = [&](const std::size_t index) {
        const auto begin = std::chrono::steady_clock::now();
        const auto snapshot = ring.Snapshot(index);
        totals.restoreMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
        ++totals.restored;
        Expect(snapshot && Bytes(*snapshot) == full.entries[index].bytes,
               context("the step rolled back to is the full snapshot"));
        if (!snapshot) return false;
        const auto state = StateOf(*snapshot, ring[index].backlogSequence, session.Backlog().Entries());
        const bool restoredState = static_cast<bool>(session.RestoreState(state, now));
        Expect(restoredState, context("the session restores the step"));
        if (!restoredState) return false;
        nvlLines = snapshot->nvlLines;
        seen = session.Backlog().LastSequence();
        return true;
    };

    record();
    frames(4);
    for (int action = 0; action < actions; ++action) {
        if (chance(55)) {
            // Forward: a click, or a random option of the choice.
            auto& vm = session.VM();
            if (vm.State() == px::vn::VMState::WaitingChoice) {
                std::vector<int> enabled;
                for (std::size_t option = 0; option < vm.Choices().size(); ++option)
                    if (!vm.Choices()[option].disabled) enabled.push_back(static_cast<int>(option));
                if (!enabled.empty())
                    session.SelectChoice(enabled[std::uniform_int_distribution<std::size_t>(0, enabled.size() - 1)(rng)]);
            } else {
                session.Advance();
            }
            frames(1 + std::uniform_int_distribution<int>(0, 8)(rng));
        } else if (chance(45)) {
            // Back one step.
            if (ring.size() >= 2) {
                const std::size_t target = ring.size() - 2;
                Expect(ring.StepBackTarget() == std::optional<std::size_t>(target), context("one step back"));
                if (restore(target)) {
                    ring.StepBack();
                    full.TruncateAfter(target);
                    ++totals.rollbacks;
                }
                frames(1);
            }
        } else if (chance(35)) {
            // Back to a line of the backlog (the backlog screen).
            if (!ring.empty()) {
                const auto first = ring[0].firstBacklogSequence;
                const auto last = ring[ring.size() - 1].backlogSequence;
                const auto sequence = std::uniform_int_distribution<std::uint64_t>(first, last)(rng);
                const auto index = ring.Find(sequence);
                Expect(index == full.Find(sequence), context("a backlog line finds the same step"));
                if (index && restore(*index)) {
                    ring.TruncateAfter(*index);
                    full.TruncateAfter(*index);
                    ++totals.jumps;
                }
                frames(1);
            }
        } else if (chance(25)) {
            // A language switch: the game and every step in the other language.
            const auto& program = japanese ? zh : ja;
            const std::string& path = japanese ? zhPath : jaPath;
            const std::string locale = japanese ? "zh-TW" : "ja-JP";
            auto state = session.CaptureState(now, true);
            if (px::RelocalizeRuntimeState(state, program, path, {}, session.Variables(), locale)) {
                const auto rewrite = [&](SaveSnapshot& step, const RollbackHistory::Step& meta) {
                    return Relocalize(step, meta, program, path, locale, session);
                };
                auto localized = ring.Rewritten(rewrite);
                FullRing localizedFull;
                bool fullFailed = false;
                for (auto& entry : full.entries) {
                    auto checkpoint = entry.checkpoint;
                    const auto result = rewrite(checkpoint, entry.step);
                    if (result == RollbackHistory::Rewrite::Fail) fullFailed = true;
                    if (result == RollbackHistory::Rewrite::Keep) {
                        std::string bytes = Bytes(checkpoint);
                        localizedFull.entries.push_back({std::move(checkpoint), entry.step, std::move(bytes)});
                    }
                }
                Expect(localized.has_value() == !fullFailed, context("both rings switch language or neither"));
                if (localized && session.RestoreState(state, now)) {
                    session.Variables().SetTextLocale(locale);
                    ring = std::move(*localized);
                    full = std::move(localizedFull);
                    japanese = !japanese;
                    seen = session.Backlog().LastSequence();
                    ++totals.switches;
                    compareAll("after a language switch");
                }
            }
        } else if (chance(50)) {
            // A save keeps the newest steps; a load rebuilds the ring from them.
            const auto count = std::uniform_int_distribution<std::size_t>(0, 64)(rng);
            const auto saved = ring.Saved(count);
            Expect(saved.size() == std::min(count, ring.size()), context("a save keeps the steps asked for"));
            const auto json = px::progress::save_json::RollbackStepsToJson(saved);
            const auto read = px::progress::save_json::RollbackStepsFromJson(nlohmann::json::parse(json.dump()));
            Expect(read == saved, context("the saved steps read back as written"));
            const auto loaded = RollbackHistory::FromSaved(read, japanese ? ja : zh);
            Expect(loaded && loaded->size() == saved.size(), context("the saved steps form a ring"));
            if (loaded) {
                const std::size_t offset = full.entries.size() - saved.size();
                for (std::size_t index = 0; index < loaded->size(); ++index) {
                    const auto restored = loaded->Snapshot(index);
                    Expect(restored && Bytes(*restored) == full.entries[offset + index].bytes,
                           context("a loaded step restores the full snapshot"));
                }
            }
            ++totals.saves;
        } else if (chance(20)) {
            compareAll("at random");
        }
    }
    compareAll("at the end");
    totals.steps += ring.size();
    totals.compactBytes += ring.Bytes();
    for (const auto& entry : full.entries) totals.fullBytes += entry.bytes.size();
}

}  // namespace

int main() {
    // The pictures and music the Story shows (a restore checks they exist).
    const px::test::TempDirectory assetsRoot("rollback-property");
    std::filesystem::create_directories(assetsRoot.path / "Assets");
    for (const char* name : {"a.png", "b.png", "a.ogg", "b.ogg"})
        std::ofstream(assetsRoot.path / "Assets" / name, std::ios::binary) << "asset";
    px::io::VFS vfs;
    vfs.MountDirectory(assetsRoot.path.string());
    px::audio::AudioEngine audio(vfs);
    px::graphics::AssetCache assets(nullptr, vfs);
    px::graphics::Renderer2D renderer(nullptr, assets);
    const auto zh = LoadIr(PRISMATIX_ROLLBACK_PROPERTY_IR_PATH, false);
    const auto ja = LoadIr(PRISMATIX_ROLLBACK_PROPERTY_IR_PATH, true);
    Totals totals;
    constexpr unsigned seeds = px::test::kSanitizedBuild ? 1 : 8;
    constexpr int actions = px::test::kSanitizedBuild ? 100 : 250;
    for (unsigned seed = 1; seed <= seeds; ++seed) Play(seed, actions, zh, ja, {vfs, audio, renderer, assets}, totals);
    // Every kind of action ran, as often per action however many play.
    constexpr std::size_t played = seeds * actions;
    Expect(totals.rollbacks > 100 * played / 2000 && totals.jumps > 20 * played / 2000 &&
               totals.switches > 10 * played / 2000 && totals.saves > 20 * played / 2000,
           "random play rolled back, jumped, switched language and saved");
    std::cout << "rollback property: " << seeds << " seed(s) of " << actions << " actions; " << totals.steps << " steps held, compact "
              << totals.compactBytes / std::max<std::size_t>(1, totals.steps) << " bytes/step, full snapshot "
              << totals.fullBytes / std::max<std::size_t>(1, totals.steps) << " bytes/step; "
              << totals.restored << " restores, " << totals.restoreMs / std::max<std::size_t>(1, totals.restored)
              << " ms each; " << totals.rollbacks << " rollbacks, " << totals.jumps << " backlog jumps, "
              << totals.switches << " language switches, " << totals.saves << " save round trips\n";
    if (g_failures > 0) {
        std::cerr << g_failures << " rollback property failure(s)\n";
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
