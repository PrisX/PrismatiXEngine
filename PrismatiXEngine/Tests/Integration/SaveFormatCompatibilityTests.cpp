// Save, settings and profile files written by released engines keep loading.
//
// Tests/Data/SaveCompat holds, for every persistence format revision the
// engine has shipped, the files that revision wrote (formats.json lists
// them): a save made at the choice of the save-compatibility story
// (Tests/TestSupport/SaveCompatibilityFixture.h) after a first playthrough
// marked its lines as read, the profile and settings beside it, each both in
// plain text and encrypted with the game-data-v1 key, and a pure-data save
// migration with the save it must produce.
//
// - Every revision's files load with the current engine and keep the story
//   state, variables, position, read flags and stable IDs, and the save
//   continues the story from its line.
// - Every revision's save goes through the content migration (the
//   PrismatiXSaveMigration chain the Player applies when a game updates) and
//   gives the committed result.
// - Guard: the revision each format is written with, and the highest one
//   its reader accepts, must be formats.json's "current"; every revision up
//   to it needs committed files; and the current revision's files must be
//   written again byte for byte. Changing what is written therefore fails
//   until the change bumps the revision, commits that revision's files
//   (--write-goldens) and keeps the earlier revisions loading (a migration).
//
//   PrismatiXIntegrationTests SaveFormatCompatibility --write-goldens <dir>
//
// writes the current revision's files into <dir> (Tests/Data/SaveCompat/<release>).
#include "Engine/Core/Variant.h"
#include "Engine/Platform/Input.h"
#include "Engine/Progression/GameSettings.h"
#include "Engine/Progression/GlobalProfile.h"
#include "Engine/Progression/GlobalProfileStore.h"
#include "Engine/Progression/Persist.h"
#include "Engine/Progression/SaveSystem.h"
#include "Engine/Support/Utf8Path.h"
#include "Tests/TestSupport/SaveCompatibilityFixture.h"
#include "Tests/TestSupport/TestHarness.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#ifndef PRISMATIX_SAVE_COMPAT_DATA
#error PRISMATIX_SAVE_COMPAT_DATA must name Tests/Data/SaveCompat
#endif

namespace {

namespace fs = std::filesystem;
namespace savecompat = px::test::savecompat;
using Json = nlohmann::json;

constexpr int kSaveSlot = 4;  // the choice: savecompat save point 3
constexpr std::string_view kGameDataId = "save-compatibility";
constexpr std::string_view kMigrationAsset = "Content/Migrations/fixture-v1-to-v2.pxsave-migration";

const std::vector<std::string> kFormats{"PrismatiXSave", "PrismatiXSettings", "PrismatiXProfile",
                                        "PrismatiXSaveMigration"};

std::string ReadFile(const fs::path& path) {
    std::ifstream stream(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}

bool WriteFile(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    stream.write(text.data(), static_cast<std::streamsize>(text.size()));
    return static_cast<bool>(stream);
}

px::crypto::Key GameKey() { return px::progress::DeriveGameDataPersistenceKey(kGameDataId); }

// The migration a game update ships: renames a variable, adds one and keeps
// the save's position.
std::string MigrationDocument() {
    return R"({
  "format": "PrismatiXSaveMigration",
  "schemaRevision": 1,
  "id": "fixture-v1-to-v2",
  "from": {"contentVersion": "fixture-v1", "saveVersion": 1},
  "to": {"contentVersion": "fixture-v2", "saveVersion": 2},
  "anchor": {"policy": "preserve"},
  "operations": [
    {"op": "renameVariable", "from": "affection", "to": "aoiAffection"},
    {"op": "setVariable", "name": "chapterTwoUnlocked", "value": true}
  ]
}
)";
}

const px::progress::SaveMigrationTarget kMigrationTarget{
    std::string(kGameDataId), std::string(64, 'd'), "fixture-v2", 2};

px::Result<px::progress::SaveSnapshot> Migrate(const px::progress::SaveSnapshot& save,
                                               const std::string& document) {
    const std::vector<px::progress::SaveMigrationDescriptor> chain{
        {"fixture-v1-to-v2", "fixture-v1", 1, "fixture-v2", 2, std::string(kMigrationAsset)}};
    return px::progress::MigrateSaveSnapshot(
        save, kMigrationTarget, chain,
        [&document](const std::string_view asset) -> std::optional<std::string> {
            if (asset == kMigrationAsset) return document;
            return std::nullopt;
        });
}

px::progress::GameSettings GoldenSettings() {
    px::progress::GameSettings settings;
    settings.masterVolume = 101;
    settings.bgmVolume = 64;
    settings.seVolume = 90;
    settings.voiceVolume = 120;
    settings.voiceProfileVolumes["aoi"] = 77;
    settings.voiceProfileMuted["narrator"] = true;
    settings.bgmMuted = true;
    settings.duckBgmOnVoice = false;
    settings.continueVoiceOnAdvance = true;
    settings.textSpeedMs = 35;
    settings.autoWaitMs = 1800;
    settings.skipReadOnly = false;
    settings.options["dialogOpacity"] = 80;
    settings.fullscreen = true;
    settings.windowWidth = 1600;
    settings.windowHeight = 900;
    settings.language = "ja-JP";
    settings.textScale = 1.25f;
    settings.highContrast = true;
    settings.reducedMotion = true;
    settings.selfVoicing = true;
    settings.keyboardBindings["quick-save"] = {px::Input::KeyCode("F11").value_or(0)};
    settings.wheelBindings["backlog"] = {px::WheelDirection::Up, 1.5f};
    return settings;
}

// Read-flag keys the VM reports: "<document>:<source>:<operation>".
std::string ReadKey(const std::string_view source, const std::string_view operation) {
    return std::string(savecompat::kDocumentId) + ":" + std::string(source) + ":" +
           std::string(operation);
}

void WireProfile(px::RuntimeSession& session, px::progress::GlobalProfile& profile) {
    session.VM().SetSeenHook([&profile](const std::string& key) { return !profile.MarkSeen(key); });
    session.VM().SetChoiceSeenHook([&profile](const std::string& key) { profile.MarkChoiceSeen(key); });
}

// The observable state a save keeps, as SaveSystem writes it.
std::string Fingerprint(px::RuntimeSession& session) {
    auto snapshot = savecompat::Snapshot(session);
    std::sort(snapshot.animationClips.begin(), snapshot.animationClips.end(),
              [](const auto& left, const auto& right) {
                  return left.id.ToString() < right.id.ToString();
              });
    return px::progress::SerializeSaveEnvelope(snapshot).value_or("<unsaveable>");
}

// A composite persistent variable the profile keeps.
px::Variant LastEnding() {
    px::VariantObject ending;
    ending.emplace("route", px::Variant("leave"));
    ending.emplace("seen", px::Variant(true));
    return px::Variant(std::move(ending));
}

// A first playthrough that leaves the room (marking every line on the way as
// read), then a second one saved at the choice.
struct Playthrough {
    px::progress::GlobalProfile profile;
    px::progress::SaveSnapshot save;
};

std::optional<Playthrough> Play(const fs::path& assets) {
    Playthrough played;
    {
        savecompat::Headless first(assets);
        WireProfile(first.session, played.profile);
        if (!savecompat::AdvanceTo(first.session, savecompat::kSavePoints - 1)) return std::nullopt;
        first.session.SelectChoice(1);
        if (first.session.Dialogue().State().fullText != "See you.") return std::nullopt;
    }
    played.profile.RegisterClear("route.leave");
    played.profile.UnlockScene("scene.chapter-one");
    played.profile.UnlockCG("cg.morning-room");
    played.profile.UnlockMusic("music.quiet-room");
    played.profile.SetVariable("bestAffection", px::Variant(std::int64_t{5}));
    played.profile.SetVariable("lastEnding", LastEnding());

    savecompat::Headless second(assets);
    WireProfile(second.session, played.profile);
    if (!savecompat::AdvanceTo(second.session, savecompat::kSavePoints - 1)) return std::nullopt;
    played.save = savecompat::Snapshot(second.session);
    played.save.playtimeMs = 754'321;
    played.save.comment = "Before the choice";
    return played;
}

bool WriteGoldens(const fs::path& assets, const fs::path& out) {
    const auto played = Play(assets);
    if (!played) return false;
    const px::crypto::Key key = GameKey();
    const auto settings = GoldenSettings();
    for (const bool encrypted : {false, true}) {
        const fs::path directory = out / (encrypted ? "encrypted" : "plain");
        fs::create_directories(directory);
        const px::crypto::Key* useKey = encrypted ? &key : nullptr;
        px::progress::SaveSystem saves;
        saves.Configure(directory.string(), useKey);
        fs::remove(saves.SlotPath(kSaveSlot));
        if (!saves.Save(kSaveSlot, played->save)) return false;
        if (!px::progress::SaveGlobalProfile(played->profile, px::PathToUtf8(directory / "profile.dat"), useKey))
            return false;
        if (!settings.Save(px::PathToUtf8(directory / "config.dat"), useKey)) return false;
    }
    const std::string migration = MigrationDocument();
    if (!WriteFile(out / "migrations" / "fixture-v1-to-v2.pxsave-migration", migration)) return false;
    auto migrated = Migrate(played->save, migration);
    if (!migrated) return false;
    // Migration stamps the running engine; the committed result names the release.
    auto result = migrated.Value();
    result.engineVersion = savecompat::GoldenEngineVersion();
    const auto envelope = px::progress::SerializeSaveEnvelope(result);
    return envelope && WriteFile(out / "migrations" / "fixture-v2-save.json",
                                 Json::parse(*envelope).dump(2) + "\n");
}

// formats.json --------------------------------------------------------------

struct GoldenFile {
    fs::path path;
    bool encrypted = false;
};

struct FormatRevision {
    int revision = 0;
    std::string release;
    std::vector<GoldenFile> files;
};

struct Format {
    int current = 0;
    std::map<int, FormatRevision> revisions;
};

std::map<std::string, Format> ReadManifest(px::test::Suite& suite, const fs::path& root) {
    std::map<std::string, Format> formats;
    const Json manifest = Json::parse(ReadFile(root / "formats.json"), nullptr, false);
    suite.Require(manifest.is_object() && manifest.contains("formats") &&
                      manifest.at("formats").is_object(),
                  "Tests/Data/SaveCompat/formats.json is readable");
    for (const auto& [name, entry] : manifest.at("formats").items()) {
        Format format;
        format.current = entry.value("current", 0);
        for (const auto& [revisionText, revisionEntry] : entry.at("revisions").items()) {
            FormatRevision revision;
            revision.revision = std::stoi(revisionText);
            revision.release = revisionEntry.value("release", std::string{});
            for (const auto& file : revisionEntry.at("files"))
                revision.files.push_back({root / px::PathFromUtf8(file.at("path").get<std::string>()),
                                          file.value("encrypted", false)});
            format.revisions.emplace(revision.revision, std::move(revision));
        }
        formats.emplace(name, std::move(format));
    }
    return formats;
}

std::optional<Json> ReadPersisted(const GoldenFile& file) {
    const px::crypto::Key key = GameKey();
    return px::progress::LoadJson(px::PathToUtf8(file.path), file.encrypted ? &key : nullptr);
}

std::vector<GoldenFile> FilesOf(const Format& format, const std::string& filename) {
    std::vector<GoldenFile> files;
    for (const auto& [revision, entry] : format.revisions)
        for (const auto& file : entry.files)
            if (file.path.filename().string() == filename ||
                file.path.extension().string() == filename)
                files.push_back(file);
    return files;
}

std::optional<GoldenFile> CurrentPlainFile(const Format& format, const std::string& filename) {
    const auto found = format.revisions.find(format.current);
    if (found == format.revisions.end()) return std::nullopt;
    for (const auto& file : found->second.files)
        if (!file.encrypted && (file.path.filename().string() == filename ||
                                file.path.extension().string() == filename))
            return file;
    return std::nullopt;
}

// Whether the current reader of `format` accepts `document` (a JSON object).
bool ReaderAccepts(const std::string& format, const Json& document, const fs::path& scratch) {
    if (format == "PrismatiXSave") return px::progress::ParseSaveEnvelope(document.dump()).has_value();
    if (format == "PrismatiXProfile") {
        px::progress::GlobalProfile profile;
        return profile.ApplyJson(document);
    }
    if (format == "PrismatiXSettings") {
        const auto path = px::PathToUtf8(scratch / "config.dat");
        if (!px::progress::SaveJson(path, document, nullptr)) return false;
        px::progress::GameSettings settings;
        return settings.Load(path, nullptr);
    }
    if (format == "PrismatiXSaveMigration") {
        px::progress::SaveSnapshot save;
        save.gameId = std::string(kGameDataId);
        save.packageFingerprint = std::string(64, 'c');
        save.contentVersion = "fixture-v1";
        save.saveVersion = 1;
        save.anchor = {"document", "source", "operation"};
        save.typedVariables["affection"] = px::vn::Value(std::int64_t{1});
        return static_cast<bool>(Migrate(save, document.dump()));
    }
    return false;
}

// The revision the current engine writes `format` with; nothing for a format
// the engine only reads.
std::optional<int> WrittenRevision(const std::string& format, const fs::path& scratch,
                                   const px::progress::SaveSnapshot& save) {
    if (format == "PrismatiXSave") {
        const auto envelope = px::progress::SerializeSaveEnvelope(save);
        if (!envelope) return -1;
        return Json::parse(*envelope).value("schemaRevision", -1);
    }
    if (format == "PrismatiXProfile")
        return px::progress::GlobalProfile{}.ToJson().value("schemaRevision", -1);
    if (format == "PrismatiXSettings") {
        const auto path = px::PathToUtf8(scratch / "written-config.dat");
        if (!px::progress::GameSettings{}.Save(path, nullptr)) return -1;
        const auto json = px::progress::LoadJson(path, nullptr);
        return json ? json->value("schemaRevision", -1) : -1;
    }
    return std::nullopt;
}

// Checks -------------------------------------------------------------------

std::optional<std::int64_t> IntOf(const px::vn::Value& value) {
    if (const auto* number = value.TryGet<std::int64_t>()) return *number;
    return std::nullopt;
}

std::optional<bool> BoolOf(const px::vn::Value& value) {
    if (const auto* flag = value.TryGet<bool>()) return *flag;
    return std::nullopt;
}

void CheckSave(px::test::Suite& suite, const px::progress::SaveSnapshot& save,
               const std::string& context) {
    // Identity and lineage.
    suite.Expect(save.engineVersion == "0.1.0" && save.gameId == kGameDataId &&
                     save.packageFingerprint == std::string(64, 'c') &&
                     save.contentVersion == "fixture-v1" && save.saveVersion == 1,
                 "save keeps the release, game and content identity it was written with", context);
    // Position: the stable anchor and the VM at the choice.
    suite.Expect(save.anchor.runtimeDocumentId == savecompat::kDocumentId &&
                     save.anchor.sourceId == "s18" && save.anchor.operationId == "o18",
                 "save keeps the stable ID of its line",
                 context + ": " + save.anchor.runtimeDocumentId + "/" + save.anchor.sourceId + "/" +
                     save.anchor.operationId);
    suite.Expect(save.vm.scriptPath == savecompat::kStoryPath && save.scriptPath == savecompat::kStoryPath &&
                     save.vm.state == px::vn::VMState::WaitingChoice && save.chapter == "Chapter One" &&
                     save.pc == 19 && save.vm.pc == 19,
                 "save keeps the script, chapter and that the story waits at a choice", context);
    suite.Expect(save.vm.choices.size() == 2 && save.vm.choices[0].text == "Stay" &&
                     save.vm.choices[0].target == "@stay" && save.vm.choices[0].sourceId == "s18" &&
                     save.vm.choices[0].operationId == "o18" && save.vm.choices[1].text == "Leave" &&
                     save.vm.choices[1].sourceId == "s19" && save.vm.choices[1].operationId == "o19",
                 "save keeps the choices with their stable IDs", context);
    // Variables and their types.
    const auto affection = save.typedVariables.find("affection");
    const auto met = save.typedVariables.find("met");
    suite.Expect(affection != save.typedVariables.end() && IntOf(affection->second) == 5 &&
                     met != save.typedVariables.end() && BoolOf(met->second) == true,
                 "save keeps the story variables and their types", context);
    // Read flags: every line before the choice was read in the first playthrough.
    suite.Expect(save.vm.currentLineSeen, "save keeps that its line was already read", context);
    std::vector<std::string> backlog;
    for (const auto& entry : save.backlog) backlog.push_back(entry.sourceId + "/" + entry.operationId);
    const std::vector<std::string> expectedBacklog{"s8/o8", "s11/o11", "s13/o13"};
    suite.Expect(backlog == expectedBacklog && save.backlog.size() == 3 &&
                     save.backlog[0].text == "Good morning." && save.backlog[0].speaker == "Aoi",
                 "save keeps the backlog lines with their stable IDs", context);
    // Presentation the story built up.
    suite.Expect(save.stage.background == "Content/Images/room.png" && !save.stage.actors.empty(),
                 "save keeps the stage", context);
    suite.Expect(save.timestamp == 1'700'000'000 && save.playtimeMs == 754'321 &&
                     save.comment == "Before the choice",
                 "save keeps its slot metadata", context);
}

void CheckProfile(px::test::Suite& suite, const px::progress::GlobalProfile& profile,
                  const std::string& context) {
    for (const auto& [source, operation] :
         std::vector<std::pair<const char*, const char*>>{{"s8", "o8"}, {"s11", "o11"},
                                                          {"s13", "o13"}, {"s24", "o24"}})
        suite.Expect(profile.HasSeen(ReadKey(source, operation)), "profile keeps a read line",
                     context + ": " + ReadKey(source, operation));
    suite.Expect(!profile.HasSeen(ReadKey("s21", "o21")), "a line never shown is not read", context);
    suite.Expect(profile.HasChoiceSeen(ReadKey("s19", "o19")) &&
                     !profile.HasChoiceSeen(ReadKey("s18", "o18")),
                 "profile keeps the choice taken by its stable ID", context);
    suite.Expect(profile.ClearCount() == 1 && profile.RouteCleared("route.leave"),
                 "profile keeps clears", context);
    suite.Expect(profile.SceneUnlocked("scene.chapter-one") && profile.CGUnlocked("cg.morning-room") &&
                     profile.MusicUnlocked("music.quiet-room"),
                 "profile keeps unlocks", context);
    const px::Variant* best = profile.Variable("bestAffection");
    const px::Variant* ending = profile.Variable("lastEnding");
    suite.Expect(best && best->TryGet<std::int64_t>() && *best->TryGet<std::int64_t>() == 5 && ending &&
                     *ending == LastEnding(),
                 "profile keeps persistent variables", context);
}

void CheckSettings(px::test::Suite& suite, const px::progress::GameSettings& settings,
                   const std::string& context) {
    const auto expected = GoldenSettings();
    suite.Expect(settings.masterVolume == expected.masterVolume && settings.bgmVolume == expected.bgmVolume &&
                     settings.seVolume == expected.seVolume && settings.voiceVolume == expected.voiceVolume &&
                     settings.voiceProfileVolumes == expected.voiceProfileVolumes &&
                     settings.voiceProfileMuted == expected.voiceProfileMuted && settings.bgmMuted &&
                     !settings.duckBgmOnVoice && settings.continueVoiceOnAdvance,
                 "settings keep audio", context);
    suite.Expect(settings.textSpeedMs == 35 && settings.autoWaitMs == 1800 && !settings.skipReadOnly &&
                     settings.options == expected.options,
                 "settings keep reading options", context);
    suite.Expect(settings.fullscreen && settings.windowWidth == 1600 && settings.windowHeight == 900 &&
                     settings.language == "ja-JP" && settings.textScale == 1.25f &&
                     settings.highContrast && settings.reducedMotion && settings.selfVoicing,
                 "settings keep display, language and accessibility", context);
    suite.Expect(settings.keyboardBindings == expected.keyboardBindings &&
                     settings.wheelBindings.contains("backlog") &&
                     settings.wheelBindings.at("backlog").direction == px::WheelDirection::Up &&
                     settings.wheelBindings.at("backlog").threshold == 1.5f,
                 "settings keep input bindings", context);
}

std::optional<px::progress::SaveSnapshot> LoadSave(const GoldenFile& file) {
    const px::crypto::Key key = GameKey();
    px::progress::SaveSystem saves;
    saves.Configure(px::PathToUtf8(file.path.parent_path()), file.encrypted ? &key : nullptr);
    const std::string name = file.path.filename().string();
    const int slot = std::stoi(name.substr(5, name.size() - 5 - 6));  // save_<n>.pxsav
    return saves.Load(slot);
}

px::RuntimeSession::GameState StateOf(px::RuntimeSession& session,
                                      const px::progress::SaveSnapshot& save) {
    px::RuntimeSession::GameState state;
    state.runtimeProgram = session.PrepareRuntimeIr(save.scriptPath);
    state.vm = save.vm;
    state.dialogue = save.dialogue;
    state.typedVariables = save.typedVariables;
    state.stage = save.stage;
    state.audio = save.audio;
    state.backlog = save.backlog;
    state.routes = save.routes;
    state.timelines = save.timelines;
    state.animationClips = save.animationClips;
    state.ui = save.ui;
    state.playtimeMs = save.playtimeMs;
    return state;
}

void TestGuard(px::test::Suite& suite, const fs::path& root, const fs::path& assets) {
    suite.Run("EveryFormatRevisionHasGoldenFiles", [&] {
        const auto formats = ReadManifest(suite, root);
        px::test::TempDirectory scratch("save-format-guard");
        std::set<std::string> named;
        for (const auto& [name, format] : formats) named.insert(name);
        suite.Expect(named == std::set<std::string>(kFormats.begin(), kFormats.end()),
                     "formats.json lists exactly the persistence formats the engine reads");
        const auto played = Play(assets);
        suite.Require(played.has_value(), "the save-compatibility story plays to its choice");
        for (const auto& name : kFormats) {
            const auto found = formats.find(name);
            if (found == formats.end()) continue;
            const Format& format = found->second;
            if (const auto written = WrittenRevision(name, scratch.path, played->save))
                suite.Expect(*written == format.current,
                             "the engine writes the revision formats.json calls current; a new "
                             "revision needs its golden files and a migration from the last one",
                             name + ": writes " + std::to_string(*written) + ", formats.json says " +
                                 std::to_string(format.current));
            for (int revision = 1; revision <= format.current; ++revision) {
                const auto entry = format.revisions.find(revision);
                suite.Expect(entry != format.revisions.end() && !entry->second.files.empty(),
                             "every revision up to the current one has golden files",
                             name + " revision " + std::to_string(revision));
                if (entry == format.revisions.end()) continue;
                for (const auto& file : entry->second.files) {
                    suite.Expect(fs::is_regular_file(file.path), "golden file exists",
                                 px::PathToUtf8(file.path));
                    std::optional<Json> json;
                    if (file.path.extension() == ".pxsave-migration" || file.path.extension() == ".json")
                        json = Json::parse(ReadFile(file.path), nullptr, false);
                    else
                        json = ReadPersisted(file);
                    if (file.path.filename() == "fixture-v2-save.json") continue;  // a save, not this format
                    suite.Expect(json && json->is_object() && json->value("format", std::string{}) == name &&
                                     json->value("schemaRevision", 0) == revision,
                                 "golden file is that format at that revision", px::PathToUtf8(file.path));
                }
            }
            suite.Expect(!format.revisions.contains(format.current + 1),
                         "formats.json lists no revision beyond the current one", name);
            // The reader accepts every revision up to the current one (later
            // revisions read earlier files through a migration) and refuses
            // the next, which this engine cannot know.
            const auto plain = CurrentPlainFile(format, name == "PrismatiXSave" ? ".pxsav"
                                                       : name == "PrismatiXSettings" ? "config.dat"
                                                       : name == "PrismatiXProfile" ? "profile.dat"
                                                       : ".pxsave-migration");
            suite.Require(plain.has_value(), "the current revision has a plain-text golden file", name);
            Json document = plain->path.extension() == ".pxsave-migration"
                                ? Json::parse(ReadFile(plain->path), nullptr, false)
                                : ReadPersisted(*plain).value_or(Json{});
            suite.Require(document.is_object(), "the current golden file parses", name);
            suite.Expect(ReaderAccepts(name, document, scratch.path),
                         "the reader accepts its current revision", name);
            document["schemaRevision"] = format.current + 1;
            suite.Expect(!ReaderAccepts(name, document, scratch.path),
                         "the reader refuses a revision newer than formats.json's current one; "
                         "a reader change needs a new revision in formats.json",
                         name + " revision " + std::to_string(format.current + 1));
        }
    });

    suite.Run("CurrentRevisionWritesItsGoldenFilesAgain", [&] {
        const auto formats = ReadManifest(suite, root);
        px::test::TempDirectory written("save-format-rewrite");
        const px::crypto::Key key = GameKey();
        const auto& save = formats.at("PrismatiXSave");
        for (const auto& file : save.revisions.at(save.current).files) {
            const auto loaded = LoadSave(file);
            suite.Require(loaded.has_value(), "current save golden loads", px::PathToUtf8(file.path));
            const fs::path directory = written.path / (file.encrypted ? "encrypted" : "plain");
            px::progress::SaveSystem saves;
            saves.Configure(px::PathToUtf8(directory), file.encrypted ? &key : nullptr);
            suite.Require(saves.Save(kSaveSlot, *loaded), "loaded save writes again");
            suite.Expect(ReadFile(directory / file.path.filename()) == ReadFile(file.path),
                         "a loaded save is written again byte for byte: what a save keeps changed "
                         "without a new format revision",
                         px::PathToUtf8(file.path));
        }
        const auto& settings = formats.at("PrismatiXSettings");
        for (const auto& file : settings.revisions.at(settings.current).files) {
            px::progress::GameSettings loaded;
            suite.Require(loaded.Load(px::PathToUtf8(file.path), file.encrypted ? &key : nullptr),
                          "current settings golden loads", px::PathToUtf8(file.path));
            const fs::path out = written.path / (file.encrypted ? "encrypted" : "plain") / "config.dat";
            suite.Require(loaded.Save(px::PathToUtf8(out), file.encrypted ? &key : nullptr),
                          "loaded settings write again");
            suite.Expect(ReadFile(out) == ReadFile(file.path),
                         "loaded settings are written again byte for byte: what settings keep "
                         "changed without a new format revision",
                         px::PathToUtf8(file.path));
        }
        const auto& profiles = formats.at("PrismatiXProfile");
        for (const auto& file : profiles.revisions.at(profiles.current).files) {
            px::progress::GlobalProfile loaded;
            suite.Require(px::progress::LoadGlobalProfile(loaded, px::PathToUtf8(file.path),
                                                          file.encrypted ? &key : nullptr),
                          "current profile golden loads", px::PathToUtf8(file.path));
            const fs::path out = written.path / (file.encrypted ? "encrypted" : "plain") / "profile.dat";
            suite.Require(px::progress::SaveGlobalProfile(loaded, px::PathToUtf8(out),
                                                          file.encrypted ? &key : nullptr),
                          "loaded profile writes again");
            suite.Expect(ReadFile(out) == ReadFile(file.path),
                         "a loaded profile is written again byte for byte: what the profile keeps "
                         "changed without a new format revision",
                         px::PathToUtf8(file.path));
        }
    });

    suite.Run("CurrentEngineWritesTheCurrentGoldenFiles", [&] {
        // The same playthrough today gives the committed files, so the
        // fixture story still reaches the state the goldens describe.
        const auto formats = ReadManifest(suite, root);
        px::test::TempDirectory written("save-format-goldens");
        suite.Require(WriteGoldens(assets, written.path), "current engine writes the golden set");
        const auto& save = formats.at("PrismatiXSave");
        for (const auto& file : save.revisions.at(save.current).files) {
            const fs::path again = written.path / (file.encrypted ? "encrypted" : "plain") / file.path.filename();
            const std::string writtenBytes = ReadFile(again);
            const std::string committedBytes = ReadFile(file.path);
            suite.Expect(writtenBytes == committedBytes,
                         "the story saved at the choice today is the committed save",
                         px::PathToUtf8(file.path) + ": " +
                             px::test::savecompat::DescribeDifference(writtenBytes, committedBytes));
        }
    });
}

void TestReleasedFiles(px::test::Suite& suite, const fs::path& root, const fs::path& assets) {
    suite.Run("ReleasedSavesLoadAndContinue", [&] {
        const auto formats = ReadManifest(suite, root);
        const auto files = FilesOf(formats.at("PrismatiXSave"), ".pxsav");
        suite.Require(!files.empty(), "formats.json lists save golden files");
        std::optional<std::string> plainEnvelope;
        for (const auto& file : files) {
            const std::string context = px::PathToUtf8(file.path.lexically_relative(root));
            const auto save = LoadSave(file);
            suite.Require(save.has_value(), "released save loads with the current engine", context);
            CheckSave(suite, *save, context);
            const auto envelope = px::progress::SerializeSaveEnvelope(*save);
            if (!file.encrypted) plainEnvelope = envelope;
            else if (plainEnvelope)
                suite.Expect(envelope == plainEnvelope,
                             "the encrypted save holds the same state as the plain one", context);

            // Restored, it is the state the story reaches today, and it continues.
            savecompat::Headless loaded(assets);
            suite.Require(static_cast<bool>(loaded.session.RestoreState(StateOf(loaded.session, *save))),
                          "released save restores into a session", context);
            savecompat::Headless executed(assets);
            suite.Require(savecompat::AdvanceTo(executed.session, savecompat::kSavePoints - 1),
                          "the story reaches the choice");
            suite.Expect(Fingerprint(loaded.session) == Fingerprint(executed.session),
                         "a released save restores the state the story reaches today", context);
            loaded.session.SelectChoice(0);
            suite.Expect(loaded.session.Dialogue().State().fullText == "Then stay a while.",
                         "a released save continues the story from its choice", context);
        }
    });

    suite.Run("ReleasedProfilesLoad", [&] {
        const auto formats = ReadManifest(suite, root);
        const px::crypto::Key key = GameKey();
        for (const auto& file : FilesOf(formats.at("PrismatiXProfile"), "profile.dat")) {
            const std::string context = px::PathToUtf8(file.path.lexically_relative(root));
            px::progress::GlobalProfile profile;
            suite.Require(px::progress::LoadGlobalProfile(profile, px::PathToUtf8(file.path),
                                                          file.encrypted ? &key : nullptr),
                          "released profile loads with the current engine", context);
            CheckProfile(suite, profile, context);
        }
    });

    suite.Run("ReleasedSettingsLoad", [&] {
        const auto formats = ReadManifest(suite, root);
        const px::crypto::Key key = GameKey();
        for (const auto& file : FilesOf(formats.at("PrismatiXSettings"), "config.dat")) {
            const std::string context = px::PathToUtf8(file.path.lexically_relative(root));
            px::progress::GameSettings settings;
            suite.Require(settings.Load(px::PathToUtf8(file.path), file.encrypted ? &key : nullptr),
                          "released settings load with the current engine", context);
            CheckSettings(suite, settings, context);
            // A fresh input map takes the saved bindings.
            px::Input input;
            suite.Expect(settings.ApplyInputBindings(input) &&
                             input.KeyBindings("quick-save") ==
                                 std::vector<int>{px::Input::KeyCode("F11").value_or(0)},
                         "released key bindings apply to the current input map", context);
        }
    });

    suite.Run("EverySaveRevisionMigrates", [&] {
        // A save of every revision goes through the content migration of
        // every migration revision and gives the committed result.
        const auto formats = ReadManifest(suite, root);
        const auto saves = FilesOf(formats.at("PrismatiXSave"), ".pxsav");
        const auto migrations = FilesOf(formats.at("PrismatiXSaveMigration"), ".pxsave-migration");
        suite.Require(!saves.empty() && !migrations.empty(), "formats.json lists saves and migrations");
        for (const auto& migration : migrations) {
            const fs::path expectedPath = migration.path.parent_path() / "fixture-v2-save.json";
            const Json expected = Json::parse(ReadFile(expectedPath), nullptr, false);
            suite.Require(expected.is_object(), "the migration's expected save is committed",
                          px::PathToUtf8(expectedPath));
            for (const auto& file : saves) {
                const std::string context = px::PathToUtf8(file.path.lexically_relative(root)) + " through " +
                                            px::PathToUtf8(migration.path.lexically_relative(root));
                const auto save = LoadSave(file);
                suite.Require(save.has_value(), "released save loads", context);
                auto migrated = Migrate(*save, ReadFile(migration.path));
                suite.Require(static_cast<bool>(migrated), "released save migrates", context);
                const auto& value = migrated.Value();
                const auto renamed = value.typedVariables.find("aoiAffection");
                const auto added = value.typedVariables.find("chapterTwoUnlocked");
                suite.Expect(value.contentVersion == "fixture-v2" && value.saveVersion == 2 &&
                                 value.packageFingerprint == std::string(64, 'd') &&
                                 !value.typedVariables.contains("affection") &&
                                 renamed != value.typedVariables.end() && IntOf(renamed->second) == 5 &&
                                 added != value.typedVariables.end() && BoolOf(added->second) == true,
                             "migration renames and adds variables and moves the save to the new content",
                             context);
                suite.Expect(value.anchor.runtimeDocumentId == save->anchor.runtimeDocumentId &&
                                 value.anchor.sourceId == save->anchor.sourceId &&
                                 value.anchor.operationId == save->anchor.operationId &&
                                 value.backlog.size() == save->backlog.size(),
                             "migration keeps the stable position and backlog", context);
                // Migration stamps the running engine; the committed result names the release.
                auto comparable = value;
                comparable.engineVersion = savecompat::GoldenEngineVersion();
                const auto envelope = px::progress::SerializeSaveEnvelope(comparable);
                suite.Expect(envelope && Json::parse(*envelope) == expected,
                             "migrated save is the committed fixture-v2 save", context);
                // The source is untouched: a failed or partial migration never
                // changes the save it started from.
                CheckSave(suite, *save, context + " (source after migration)");
            }
        }
    });
}

}  // namespace

int main(int argc, char** argv) {
    px::test::TempDirectory assets("save-format-assets");
    savecompat::WriteAssets(assets.path);
    if (argc == 3 && std::strcmp(argv[1], "--write-goldens") == 0)
        return WriteGoldens(assets.path, px::PathFromUtf8(argv[2])) ? 0 : 1;
    const fs::path root = px::PathFromUtf8(PRISMATIX_SAVE_COMPAT_DATA);
    px::test::Suite suite("SaveFormatCompatibility");
    TestGuard(suite, root, assets.path);
    TestReleasedFiles(suite, root, assets.path);
    return suite.Finish();
}
