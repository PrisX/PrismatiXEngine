#include "Engine/Progression/SaveResume.h"

#include "Engine/Diagnostics/Diagnostic.h"

#include <algorithm>
#include <map>
#include <memory>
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

// A choice block starts at its first option: a save at a choice is anchored
// there, but an update may have put options before it. The VM asks the
// block again from its start (VM::RefreshPendingChoice).
int ChoiceBlockStart(const vn::Program& program, int index) {
    const auto& code = program.code;
    const auto isChoice = [&code](const int at) {
        return at >= 0 && code[static_cast<std::size_t>(at)].opcode == CommandOpcode::Choice;
    };
    while (index > 0) {
        if (isChoice(index - 1)) { --index; continue; }
        // A Scenario statement label before an option shares its source.
        const auto& label = code[static_cast<std::size_t>(index - 1)];
        if (label.opcode == CommandOpcode::Label && label.sourceId == code[static_cast<std::size_t>(index)].sourceId &&
            isChoice(index - 2)) {
            index -= 2;
            continue;
        }
        break;
    }
    return index;
}

// A call frame's return address is the instruction after its [call]. A
// frame that names its [call] by stable identity is placed after that [call]
// in this program, wherever lines added or removed above it moved it; one
// from an older save must still be right after a [call]. A frame in another
// script file is placed the same way in that script's program. Returns the
// first (outermost) frame that cannot be placed, or none when all are.
std::optional<std::size_t> RelocateCallStack(const vn::Program& program, SaveSnapshot& snapshot,
                                             const ScriptProgramLookup& scriptProgram) {
    auto& frames = snapshot.vm.callStack;
    std::map<std::string, std::shared_ptr<const vn::Program>> otherScripts;
    for (std::size_t index = 0; index < frames.size(); ++index) {
        auto& frame = frames[index];
        const vn::Program* in = &program;
        if (frame.script != snapshot.vm.scriptPath) {
            auto [other, added] = otherScripts.try_emplace(frame.script);
            if (added && scriptProgram) other->second = scriptProgram(frame.script);
            if (!other->second) return index;
            in = other->second.get();
        }
        const auto& code = in->code;
        if (!frame.callSourceId.empty()) {
            const auto call = std::ranges::find_if(code, [&frame](const vn::Command& command) {
                return command.opcode == CommandOpcode::Call && command.sourceId == frame.callSourceId &&
                       command.operationId == frame.callOperationId;
            });
            if (call == code.end()) return index;
            frame.pc = static_cast<int>(call - code.begin()) + 1;
            continue;
        }
        if (frame.pc <= 0 || frame.pc > static_cast<int>(code.size()) ||
            code[static_cast<std::size_t>(frame.pc - 1)].opcode != CommandOpcode::Call)
            return index;
    }
    return std::nullopt;
}

// The labels a [call] goes to: a subroutine's lines run only with its frame.
std::set<std::string> SubroutineLabels(const vn::Program& program) {
    std::set<std::string> labels;
    for (const auto& command : program.code)
        if (command.opcode == CommandOpcode::Call) labels.insert(command.Get("target"));
    return labels;
}

// Whether `index` lies in a subroutine's lines: the nearest authored label at
// or before it is one a [call] goes to.
bool InSubroutine(const vn::Program& program, const std::set<std::string>& subroutines, const int index) {
    for (int at = index; at >= 0; --at) {
        const auto& command = program.code[static_cast<std::size_t>(at)];
        if (IsAuthoredLabel(command)) return subroutines.contains(command.Get("name"));
    }
    return false;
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
    vm.optionBody.reset();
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

bool SameProgramLines(const vn::Program& left, const vn::Program& right) {
    if (left.documentId != right.documentId || left.code.size() != right.code.size()) return false;
    for (std::size_t index = 0; index < left.code.size(); ++index)
        if (left.code[index].sourceId != right.code[index].sourceId ||
            left.code[index].operationId != right.code[index].operationId ||
            left.code[index].opcode != right.code[index].opcode)
            return false;
    return true;
}

std::string SceneTitleAt(const vn::Program& program, const int pc) {
    const int end = std::min(pc, static_cast<int>(program.code.size()));
    for (int index = end - 1; index >= 0; --index) {
        const auto& command = program.code[static_cast<std::size_t>(index)];
        if (command.opcode == CommandOpcode::Chapter) return command.Get("title");
    }
    return {};
}

SaveResume PlaceSaveInProgram(const vn::Program& program, SaveSnapshot& snapshot,
                              const ScriptProgramLookup& scriptProgram) {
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
            // Inside a subroutine whose frames cannot all be placed: it starts
            // again from its outermost [call] (below), never without its frame.
            if (RelocateCallStack(program, snapshot, scriptProgram)) break;
            auto& vm = snapshot.vm;
            int anchorPc = static_cast<int>(index);
            // A pending choice is asked again from today's Story when the
            // save is restored (VM::RefreshPendingChoice): every option's
            // text, condition, reason, target and [set] lines by its stable
            // ID; an option the update removed is no longer offered, one it
            // added is. The countdown keeps its time.
            if (vm.state == vn::VMState::WaitingChoice) {
                if (code[index].opcode != CommandOpcode::Choice) {
                    vm.choices.clear();
                    vm.choiceTimeout.reset();
                    vm.choiceRandomState.reset();
                    vm.state = vn::VMState::Running;
                } else {
                    anchorPc = ChoiceBlockStart(program, anchorPc);
                }
            }
            const bool resumesAfterAnchor = vm.state == vn::VMState::WaitingClick ||
                                            vm.state == vn::VMState::WaitingTimer ||
                                            vm.state == vn::VMState::WaitingVideo ||
                                            vm.state == vn::VMState::WaitingExternal;
            vm.pc = anchorPc + (resumesAfterAnchor ? 1 : 0);
            snapshot.pc = vm.pc;
            return {SaveResumeKind::Exact, vm.pc};
        }
    }

    const int mainEnd = FragmentRegionStart(program);
    // Saved inside a subroutine and the saved line or a frame is gone: the
    // subroutine runs again from the outermost [call], with fresh parameters
    // and locals (its frames' saved state is discarded). An outermost [call] in
    // another script file is not in this program: the backlog decides (below).
    if (!snapshot.vm.callStack.empty()) {
        const auto& outermost = snapshot.vm.callStack.front();
        const bool here = outermost.script == snapshot.vm.scriptPath;
        const auto call = std::ranges::find_if(program.code, [&outermost, here](const vn::Command& command) {
            return here && command.opcode == CommandOpcode::Call && !outermost.callSourceId.empty() &&
                   command.sourceId == outermost.callSourceId && command.operationId == outermost.callOperationId;
        });
        if (call != program.code.end()) {
            const int at = static_cast<int>(call - program.code.begin());
            ResumeRunningAt(snapshot, program, at);
            return {SaveResumeKind::CallStart, at};
        }
    }
    // Saved inside an option's lines and the saved line is gone: on without
    // running again what already ran (docs/story-reference.md, "A save inside
    // an option's lines").
    else if (const auto body = snapshot.vm.optionBody) {
        // The nearest following line of the option's lines that is still there...
        for (const auto& line : body->following)
            if (const auto found = FindLine(program, static_cast<int>(code.size()), line.sourceId, line.operationId)) {
                ResumeRunningAt(snapshot, program, *found);
                return {SaveResumeKind::NextLine, *found};
            }
        // ...or the menu itself, when nothing in the option's lines before the
        // save changed a variable (the variables as saved are the menu's)...
        if (!body->effectsBefore) {
            const auto option = std::ranges::find_if(program.code, [&body](const vn::Command& command) {
                return command.opcode == CommandOpcode::Choice && command.sourceId == body->optionSourceId;
            });
            if (option != program.code.end()) {
                const int at = ChoiceBlockStart(program, static_cast<int>(option - program.code.begin()));
                ResumeRunningAt(snapshot, program, at);
                return {SaveResumeKind::Menu, at};
            }
        }
        // ...or where the option's lines go on: after the choice.
        if (const int after = body->after.empty() ? -1 : program.LabelIndex(body->after); after >= 0) {
            ResumeRunningAt(snapshot, program, after);
            return {SaveResumeKind::AfterChoice, after};
        }
    }

    // The saved line is gone. The backlog lists the lines the player read, in
    // order, by the same stable IDs: the newest one that still exists marks
    // how far the save got in this version of the story. A point in a
    // subroutine's lines is never one: they run only with their frame.
    const auto subroutines = SubroutineLabels(program);
    std::optional<int> lastRead;
    for (auto entry = snapshot.backlog.rbegin(); entry != snapshot.backlog.rend() && !lastRead;
         ++entry) {
        lastRead = FindLine(program, mainEnd, entry->sourceId, entry->operationId);
        if (lastRead && !snapshot.vm.callStack.empty() && InSubroutine(program, subroutines, *lastRead))
            lastRead.reset();
    }
    if (lastRead) {
        const auto& read = code[static_cast<std::size_t>(*lastRead)];
        // The last thing read was a choice: the player went to its target.
        if (read.opcode == CommandOpcode::Choice) {
            const int target = program.LabelIndex(read.Get("target"));
            if (target >= 0 && target < mainEnd && !subroutines.contains(read.Get("target"))) {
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
            if (IsAuthoredLabel(code[static_cast<std::size_t>(index)]) &&
                !subroutines.contains(code[static_cast<std::size_t>(index)].Get("name")))
                passed = index;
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
