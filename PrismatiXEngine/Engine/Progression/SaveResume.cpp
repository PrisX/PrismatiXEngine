#include "Engine/Progression/SaveResume.h"

#include "Engine/Diagnostics/Diagnostic.h"

#include <algorithm>
#include <optional>
#include <set>
#include <string_view>

namespace px::progress {
namespace {

using vn::CommandOpcode;

constexpr std::string_view kDocumentEnd = "@document-end";

bool IsDocumentEndJump(const vn::Command& command) {
    return command.opcode == CommandOpcode::Jump && command.Get("target") == kDocumentEnd;
}

// Story fragments ([fragment] ... [return]) follow the main flow, after a jump
// to the document end that the Runtime IR adapter inserts with the first
// fragment's IDs, and before the document-end label. Entering one without its
// caller would fall through into the next fragment, so a fallback never
// resumes there.
int FragmentRegionStart(const vn::Program& program) {
    const auto& code = program.code;
    for (std::size_t index = 0; index + 1 < code.size(); ++index) {
        const auto& jump = code[index];
        const auto& next = code[index + 1];
        if (IsDocumentEndJump(jump) && next.opcode == CommandOpcode::Label &&
            !jump.sourceId.empty() && jump.sourceId == next.sourceId &&
            jump.operationId == next.operationId)
            return static_cast<int>(index + 1);
    }
    return static_cast<int>(code.size());
}

// A label the Story author wrote, not one the adapter generates for a
// condition's branches or the document end.
bool IsAuthoredLabel(const vn::Command& command) {
    if (command.opcode != CommandOpcode::Label) return false;
    const std::string name = command.Get("name");
    for (const std::string_view generated : {"@if-true-", "@if-else-", "@if-end-"})
        if (name.starts_with(generated)) return false;
    return name != kDocumentEnd;
}

// Commands that set up the Stage, audio or variables and pass straight on: a
// player who read the line before them also passed every label among them.
bool PassesStraightOn(const CommandOpcode opcode) {
    switch (opcode) {
        case CommandOpcode::Label: case CommandOpcode::Var: case CommandOpcode::Speed:
        case CommandOpcode::Name: case CommandOpcode::Speaker: case CommandOpcode::Nvl:
        case CommandOpcode::Adv: case CommandOpcode::NvlClear: case CommandOpcode::Bg:
        case CommandOpcode::Layer: case CommandOpcode::LayerClear: case CommandOpcode::Char:
        case CommandOpcode::CharFace: case CommandOpcode::CharClear:
        case CommandOpcode::CharClearAll: case CommandOpcode::Cg: case CommandOpcode::Bgm:
        case CommandOpcode::Ambience: case CommandOpcode::Se: case CommandOpcode::Voice:
        case CommandOpcode::StopBgm: case CommandOpcode::StopAmbience:
        case CommandOpcode::StopSe: case CommandOpcode::StopVoice: case CommandOpcode::Unlock:
        case CommandOpcode::AutoMode: case CommandOpcode::SkipControl:
        case CommandOpcode::HudVisibility:
            return true;
        default:
            return false;
    }
}

std::optional<int> FindLine(const vn::Program& program, const int end,
                            const std::string& sourceId, const std::string& operationId) {
    if (sourceId.empty()) return std::nullopt;
    for (int index = 0; index < end; ++index) {
        const auto& command = program.code[static_cast<std::size_t>(index)];
        if (command.sourceId == sourceId &&
            (operationId.empty() || command.operationId == operationId))
            return index;
    }
    return std::nullopt;
}

// A pending choice keeps its options' targets. An update can rename the label
// an option jumps to, so each option takes its target from the option command
// that still has its stable ID. False when an option is gone or leads nowhere.
bool RefreshChoices(const vn::Program& program, std::vector<vn::Choice>& choices) {
    for (auto& choice : choices) {
        if (!choice.sourceId.empty()) {
            const auto line = FindLine(program, static_cast<int>(program.code.size()),
                                       choice.sourceId, choice.operationId);
            if (!line ||
                program.code[static_cast<std::size_t>(*line)].opcode != CommandOpcode::Choice)
                return false;
            choice.target = program.code[static_cast<std::size_t>(*line)].Get("target");
        }
        // "@label" targets this program; anything else names another script.
        if (choice.target.starts_with('@') && program.LabelIndex(choice.target) < 0)
            return false;
    }
    return true;
}

// A saved countdown after an update: its default label is read again from
// the choice; without one (or with a label that is gone) the countdown is
// dropped and the choice stays open. default=<n> finds its option again.
void RefreshChoiceTimeout(const vn::Program& program, const int anchorPc, vn::VMRuntimeState& vm) {
    auto& timeout = *vm.choiceTimeout;
    const auto& code = program.code;
    const auto first = static_cast<std::size_t>(anchorPc);
    if (first >= code.size() || code[first].opcode != CommandOpcode::Choice ||
        code[first].Get("timeoutTarget").empty() ||
        program.LabelIndex(code[first].Get("timeoutTarget")) < 0) {
        vm.choiceTimeout.reset();
        return;
    }
    timeout.target = code[first].Get("timeoutTarget");
    const std::string option = code[first].Get("timeoutOption");
    timeout.option = !option.empty();
    timeout.choice = -1;
    if (!timeout.option) return;
    // The n-th option of the block, among the options the save offered.
    int written = 0;
    for (std::size_t index = first; index < code.size() && code[index].opcode == CommandOpcode::Choice; ++index) {
        if (std::to_string(++written) != option) continue;
        for (std::size_t offered = 0; offered < vm.choices.size(); ++offered)
            if (vm.choices[offered].operationId == code[index].operationId && !vm.choices[offered].disabled)
                timeout.choice = static_cast<int>(offered);
        break;
    }
}

// A fragment's return address is the instruction after its [call]. After an
// update it must still be one, in this program.
bool CallStackFits(const vn::Program& program, const SaveSnapshot& snapshot) {
    for (const auto& frame : snapshot.vm.callStack) {
        if (frame.script != snapshot.vm.scriptPath || frame.pc <= 0 ||
            frame.pc > static_cast<int>(program.code.size()) ||
            program.code[static_cast<std::size_t>(frame.pc - 1)].opcode != CommandOpcode::Call)
            return false;
    }
    return true;
}

void ResumeRunningAt(SaveSnapshot& snapshot, const vn::Program& program, const int pc) {
    auto& vm = snapshot.vm;
    vm.pc = pc;
    vm.state = vn::VMState::Running;
    vm.choices.clear();
    vm.choiceTimeout.reset();
    vm.callStack.clear();
    vm.pendingVoice.clear();
    vm.timerRemainingMs = 0;
    vm.currentLineSeen = true;
    if (const std::string title = SceneTitleAt(program, pc + 1); !title.empty())
        vm.chapter = title;
    snapshot.pc = pc;
    snapshot.chapter = vm.chapter;
    // The line on screen belonged to the old position.
    snapshot.dialogue = {};
    // Nothing waits any more: an extension command, UI action, timeline or
    // stage motion the old position awaited would never resume it.
    snapshot.scriptPending.clear();
    snapshot.scriptActions.clear();
    for (auto& playback : snapshot.timelines) playback.awaiting = false;
    if (snapshot.stage.motion) snapshot.stage.motion->awaiting = false;
}

}  // namespace

Result<SaveSnapshot> AdmitSave(SaveSnapshot save, const SaveMigrationTarget& game,
                               const std::vector<SaveMigrationDescriptor>& migrations,
                               const SaveMigrationReadText& readText) {
    if (save.gameId != game.gameId)
        return Result<SaveSnapshot>::Failure(diag::Diagnostic{
            .severity = diag::Severity::Error,
            .code = "PXSAVE6115",
            .category = "Persistence.Save",
            .message = "Save belongs to a different game"});
    const bool sameVersion =
        save.contentVersion == game.contentVersion && save.saveVersion == game.saveVersion;
    const bool migrationDeclared =
        std::ranges::any_of(migrations, [&save](const SaveMigrationDescriptor& migration) {
            return migration.fromContentVersion == save.contentVersion &&
                   migration.fromSaveVersion == save.saveVersion;
        });
    if (sameVersion || !migrationDeclared) return Result<SaveSnapshot>::Success(std::move(save));
    return MigrateSaveSnapshot(save, game, migrations, readText);
}

std::size_t ForgetMissingMedia(SaveSnapshot& snapshot,
                               const std::function<bool(std::string_view)>& exists) {
    std::size_t dropped = 0;
    const auto missing = [&](const std::string& path) {
        return !path.empty() && !exists(path);
    };
    auto& stage = snapshot.stage;
    for (auto* path : {&stage.background, &stage.previousBackground}) {
        if (!missing(*path)) continue;
        path->clear();
        ++dropped;
    }
    if (missing(stage.ruleOldBackground) || missing(stage.ruleNewBackground) ||
        missing(stage.ruleMask)) {
        stage.ruleOldBackground.clear();
        stage.ruleNewBackground.clear();
        stage.ruleMask.clear();
        ++dropped;
    }
    // A character or layer is also a node of the Stage graph, and tweens may
    // move it: all of it goes.
    std::set<std::string> removed;
    std::erase_if(stage.actors, [&](const auto& actor) {
        if (!missing(actor.imagePath) && !missing(actor.previousImagePath)) return false;
        removed.insert(actor.name);
        return true;
    });
    std::erase_if(stage.layers, [&](const auto& layer) {
        if (!missing(layer.imagePath)) return false;
        removed.insert(layer.name);
        return true;
    });
    if (!removed.empty()) {
        dropped += removed.size();
        std::erase_if(stage.nodes, [&](const auto& node) {
            return node.kind != vn::Stage::NodeKind::Group && removed.contains(node.name);
        });
        for (auto& node : stage.nodes)
            std::erase_if(node.children,
                          [&](const std::string& child) { return removed.contains(child); });
        std::erase_if(stage.tweens,
                      [&](const auto& tween) { return removed.contains(tween.target); });
    }
    auto& audio = snapshot.audio;
    for (auto* track : {&audio.music, &audio.voice, &audio.ambience}) {
        if (!missing(track->path)) continue;
        if (track == &audio.music) snapshot.vm.currentBgm.clear();
        *track = {};
        ++dropped;
    }
    if (missing(audio.pendingMusicLoop)) {
        audio.pendingMusicLoop.clear();
        ++dropped;
    }
    dropped += std::erase_if(audio.seChannels,
                             [&](const auto& channel) { return missing(channel.track.path); });
    return dropped;
}

std::string SceneTitleAt(const vn::Program& program, const int pc) {
    const int end = std::min(pc, static_cast<int>(program.code.size()));
    for (int index = end - 1; index >= 0; --index) {
        const auto& command = program.code[static_cast<std::size_t>(index)];
        if (command.opcode == CommandOpcode::Chapter) return command.Get("title");
    }
    return {};
}

SaveResume PlaceSaveInProgram(const vn::Program& program, SaveSnapshot& snapshot) {
    const auto& anchor = snapshot.anchor;
    const auto& code = program.code;
    if (program.documentId == anchor.runtimeDocumentId) {
        // Same lookup as before stable-ID fallback: an anchor with empty IDs
        // (a save at the end of the story) finds the document-end label.
        for (std::size_t index = 0; index < code.size(); ++index) {
            const auto& command = code[index];
            if (command.sourceId != anchor.sourceId ||
                command.operationId != anchor.operationId)
                continue;
            if (!CallStackFits(program, snapshot)) break;
            auto& vm = snapshot.vm;
            const int anchorPc = static_cast<int>(index);
            if (vm.state == vn::VMState::WaitingChoice && !RefreshChoices(program, vm.choices)) {
                // The choice is still here; ask it again with today's options.
                vm.choices.clear();
                vm.choiceTimeout.reset();
                vm.state = vn::VMState::Running;
            }
            if (vm.state == vn::VMState::WaitingChoice && vm.choiceTimeout)
                RefreshChoiceTimeout(program, anchorPc, vm);
            const bool resumesAfterAnchor = vm.state == vn::VMState::WaitingClick ||
                                            vm.state == vn::VMState::WaitingTimer ||
                                            vm.state == vn::VMState::WaitingVideo ||
                                            vm.state == vn::VMState::WaitingExternal;
            vm.pc = anchorPc + (resumesAfterAnchor ? 1 : 0);
            snapshot.pc = vm.pc;
            return {SaveResumeKind::Exact, vm.pc};
        }
    }

    // The saved line is gone. The backlog lists the lines the player read, in
    // order, by the same stable IDs: the newest one that still exists marks
    // how far the save got in this version of the story.
    const int mainEnd = FragmentRegionStart(program);
    std::optional<int> lastRead;
    for (auto entry = snapshot.backlog.rbegin(); entry != snapshot.backlog.rend() && !lastRead;
         ++entry)
        lastRead = FindLine(program, mainEnd, entry->sourceId, entry->operationId);
    if (lastRead) {
        const auto& read = code[static_cast<std::size_t>(*lastRead)];
        // The last thing read was a choice: the player went to its target.
        if (read.opcode == CommandOpcode::Choice) {
            const int target = program.LabelIndex(read.Get("target"));
            if (target >= 0 && target < mainEnd) {
                ResumeRunningAt(snapshot, program, target);
                return {SaveResumeKind::Label, target};
            }
        }
        // A label right after the last line read (with nothing but Stage,
        // audio or variable set-up between) was passed on the way to the
        // saved line: the nearest one before it.
        std::optional<int> passed;
        for (int index = *lastRead + 1;
             index < mainEnd && PassesStraightOn(code[static_cast<std::size_t>(index)].opcode);
             ++index)
            if (IsAuthoredLabel(code[static_cast<std::size_t>(index)])) passed = index;
        if (passed) {
            ResumeRunningAt(snapshot, program, *passed);
            return {SaveResumeKind::Label, *passed};
        }
        for (int index = *lastRead; index >= 0; --index) {
            const auto& command = code[static_cast<std::size_t>(index)];
            if (IsAuthoredLabel(command)) {
                ResumeRunningAt(snapshot, program, index);
                return {SaveResumeKind::Label, index};
            }
            if (command.opcode == CommandOpcode::Chapter) {
                ResumeRunningAt(snapshot, program, index);
                return {SaveResumeKind::SceneStart, index};
            }
        }
    }
    ResumeRunningAt(snapshot, program, 0);
    return {SaveResumeKind::StoryStart, 0};
}

}  // namespace px::progress
