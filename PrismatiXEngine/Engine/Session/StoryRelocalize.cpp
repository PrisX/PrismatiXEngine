#include "Engine/Session/StoryRelocalize.h"

#include "Engine/VN/Runtime/Backlog.h"
#include "Engine/VN/Runtime/Dialogue.h"
#include "Engine/VN/Runtime/StoryText.h"

#include <algorithm>
#include <optional>
#include <vector>

namespace px {
namespace {

const vn::Command* FindOperation(const vn::Program& program, const std::string_view operationId) {
    const auto found = std::ranges::find_if(program.code, [operationId](const vn::Command& command) {
        return command.operationId == operationId;
    });
    return found == program.code.end() ? nullptr : &*found;
}

bool LocaleProgramsAlign(const vn::Program& current, const vn::Program& candidate) {
    if (current.documentId != candidate.documentId || current.code.size() != candidate.code.size())
        return false;
    for (std::size_t index = 0; index < current.code.size(); ++index) {
        const auto& before = current.code[index];
        const auto& after = candidate.code[index];
        if (before.operationId != after.operationId || before.sourceId != after.sourceId ||
            before.type != after.type)
            return false;
    }
    return true;
}

// The text before its reveal tags are read: what a translation or the
// command holds.
std::string SourceText(const vn::Command& command, const std::string_view field,
                       const std::unordered_map<std::string, std::string>& translations) {
    const std::string textId = command.Get("textId", command.sourceId);
    const auto translated = translations.find(textId);
    return translated == translations.end() ? command.Get(field) : translated->second;
}

}  // namespace

std::string LocalizedCommandText(const vn::Command& command, const std::string_view field,
                                 const std::unordered_map<std::string, std::string>& translations,
                                 const vn::VariableStore& variables,
                                 const vn::ExpressionFunctions* functions) {
    return vn::ShowStoryText(SourceText(command, field, translations), command, variables, functions);
}

void RelocalizeChoice(vn::Choice& choice, const vn::Command& command,
                      const std::unordered_map<std::string, std::string>& translations,
                      const vn::VariableStore& variables, const vn::ExpressionFunctions* functions,
                      const vn::LineFilter& filter, const std::string_view locale) {
    // Through the extensions' line filters as the VM shows them.
    const auto filtered = [&](std::string text, const std::string_view kind, const std::string_view textId) {
        return filter && !text.empty() ? filter({text, {}, textId, locale, kind}) : text;
    };
    choice.text = filtered(LocalizedCommandText(command, "text", translations, variables, functions), "choice",
                           command.Get("textId"));
    if (choice.disabled) {
        // Its translation is keyed `<option id>.reason`, as the VM shows it.
        const std::string textId = command.Get("textId");
        const auto translated = textId.empty() ? translations.end() : translations.find(textId + ".reason");
        choice.reason = filtered(variables.Substitute(translated == translations.end() ? command.Get("reason")
                                                                                       : translated->second),
                                 "reason", {});
    }
}

bool RelocalizeRuntimeState(RuntimeSession::GameState& state, std::shared_ptr<const vn::Program> candidate,
                            const std::string& candidatePath,
                            const std::unordered_map<std::string, std::string>& translations,
                            const vn::VariableStore& currentVariables, const std::string_view locale,
                            const std::vector<vn::BacklogEntry>* history, const vn::LineFilter& filter) {
    if (!state.runtimeProgram || !candidate || !LocaleProgramsAlign(*state.runtimeProgram, *candidate))
        return false;

    // The variables as they are in this state, the running call's locals
    // too, in the new language (a list's separator).
    vn::VariableStore variables;
    variables.SetTextLocale(std::string(locale));
    for (const auto& [name, entry] : currentVariables.Values())
        if (entry.scope == vn::VariableScope::Profile) variables.SetValue(name, entry.value.Clone(), entry.scope);
    for (const auto& [name, value] : state.typedVariables)
        variables.SetValue(name, value.Clone(), vn::VariableScope::Session);
    std::vector<VariantObject> frames;
    for (const auto& frame : state.vm.callStack) {
        VariantObject locals;
        for (const auto& [name, value] : frame.locals) locals.emplace(name, value.Clone());
        frames.push_back(std::move(locals));
    }
    variables.SetLocalFrames(std::move(frames));
    // A {=N} that draws: from a copy of the saved generator, which stays.
    std::uint64_t random = state.vm.randomState.value_or(0);
    const vn::ExpressionFunctions functions{[&random] {
        std::uint64_t value = (random += 0x9e3779b97f4a7c15ULL);
        value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ULL;
        value = (value ^ (value >> 27)) * 0x94d049bb133111ebULL;
        return value ^ (value >> 31);
    }};
    // Shown as the VM shows it. Text that names a value which no longer
    // exists (a subroutine's local after it returned) is not rebuilt: the
    // backlog keeps what the player read.
    const auto show = [&](const vn::Command& command, const std::string_view field) -> std::optional<std::string> {
        bool missing = false;
        std::string text = vn::ShowStoryText(SourceText(command, field, translations), command, variables,
                                             &functions, {}, {}, &missing);
        if (missing) return std::nullopt;
        if (filter && command.type == "say" && field == "value")
            text = filter({text, command.Get("char", command.Get("character")), command.Get("textId"), locale, "line"});
        else if (filter && command.type == "caption" && !text.empty())
            text = filter({text, {}, command.Get("textId"), locale, "caption"});
        return text;
    };

    const auto replacePath = [](std::string& value, const std::string_view before, const std::string_view after) {
        if (!before.empty() && value == before) value = after;
    };
    for (std::size_t index = 0; index < state.runtimeProgram->code.size(); ++index) {
        const auto& before = state.runtimeProgram->code[index];
        const auto& after = candidate->code[index];
        if (before.type == "bg") {
            const std::string oldPath = before.Get("file");
            const std::string newPath = after.Get("file", oldPath);
            replacePath(state.stage.background, oldPath, newPath);
            replacePath(state.stage.previousBackground, oldPath, newPath);
        } else if (before.type == "char") {
            const std::string oldPath = before.Get("file");
            const std::string newPath = after.Get("file", oldPath);
            for (auto& actor : state.stage.actors) {
                replacePath(actor.imagePath, oldPath, newPath);
                replacePath(actor.previousImagePath, oldPath, newPath);
            }
            for (auto& layer : state.stage.layers) replacePath(layer.imagePath, oldPath, newPath);
        } else if (before.type == "bgm") {
            const std::string oldPath = before.Get("file");
            const std::string newPath = after.Get("file", oldPath);
            replacePath(state.audio.music.path, oldPath, newPath);
            for (auto& cue : state.audio.musicQueue) replacePath(cue.path, oldPath, newPath);
        } else if (before.type == "se") {
            const std::string oldPath = before.Get("file");
            const std::string newPath = after.Get("file", oldPath);
            for (auto& channel : state.audio.seChannels) replacePath(channel.track.path, oldPath, newPath);
        } else if (before.type == "voice") {
            const std::string oldPath = before.Get("file");
            const std::string newPath = after.Get("file", oldPath);
            replacePath(state.audio.voice.path, oldPath, newPath);
            for (auto& entry : state.backlog) replacePath(entry.voice, oldPath, newPath);
        }
    }

    // An option a game update removed is dropped: the menu is asked again
    // from today's Story when the state is restored (VM::RefreshPendingChoice).
    std::vector<vn::Choice> kept;
    int timedChoice = -1;
    for (std::size_t index = 0; index < state.vm.choices.size(); ++index) {
        auto& choice = state.vm.choices[index];
        const vn::Command* command = FindOperation(*candidate, choice.operationId);
        if (!command || command->type != "choice") continue;
        // The text, and a greyed-out option's reason, in the new language.
        RelocalizeChoice(choice, *command, translations, variables, &functions, filter, locale);
        if (state.vm.choiceTimeout && state.vm.choiceTimeout->choice == static_cast<int>(index))
            timedChoice = static_cast<int>(kept.size());
        kept.push_back(std::move(choice));
    }
    state.vm.choices = std::move(kept);
    if (state.vm.choiceTimeout) state.vm.choiceTimeout->choice = timedChoice;

    // The line on screen, read before the backlog changes: an [extend]ed
    // message is rebuilt from its parts, the backlog entries since the last
    // one that does not go on in the message before it.
    const std::vector<vn::BacklogEntry>& entries = state.backlog.empty() && history ? *history : state.backlog;
    int current = state.vm.pc;
    if ((state.vm.state == vn::VMState::WaitingClick || state.vm.state == vn::VMState::WaitingTimer ||
         state.vm.state == vn::VMState::WaitingVideo || state.vm.state == vn::VMState::WaitingExternal) &&
        current > 0)
        --current;
    std::optional<vn::DialogueSnapshot> dialogue;
    std::string dialogueSpeaker;
    // While a choice waits the program counter is at the options; the line on
    // screen above them is the last one the backlog records.
    const vn::Command* shownLine = nullptr;
    if (current >= 0 && current < static_cast<int>(candidate->code.size()))
        shownLine = &candidate->code[static_cast<std::size_t>(current)];
    if ((!shownLine || shownLine->type != "say") && state.vm.state == vn::VMState::WaitingChoice) {
        const auto said = std::find_if(entries.rbegin(), entries.rend(),
                                       [](const vn::BacklogEntry& entry) { return !entry.isChoice; });
        if (said != entries.rend()) shownLine = FindOperation(*candidate, said->operationId);
    }
    if (shownLine && !state.dialogue.state.fullText.empty()) {
        const auto& command = *shownLine;
        if (command.type == "say") {
            std::vector<const vn::Command*> parts{&command};
            if (state.dialogue.state.extendedFrom > 0) {
                const auto last = std::find_if(entries.rbegin(), entries.rend(), [&command](const vn::BacklogEntry& entry) {
                    return !entry.isChoice && entry.operationId == command.operationId;
                });
                if (last != entries.rend() && last->continues) {
                    std::vector<const vn::Command*> chain;
                    bool complete = true;
                    for (auto entry = last; entry != entries.rend() && complete; ++entry) {
                        const vn::Command* part = entry->isChoice ? nullptr : FindOperation(*candidate, entry->operationId);
                        complete = part && part->type == "say";
                        if (complete) chain.insert(chain.begin(), part);
                        if (!entry->continues) break;
                    }
                    if (complete && chain.size() > 1) parts = std::move(chain);
                }
            }
            std::vector<std::string> texts;
            for (const vn::Command* part : parts) {
                auto text = show(*part, "value");
                if (!text) break;
                texts.push_back(std::move(*text));
            }
            if (texts.size() == parts.size()) {
                vn::Dialogue localized;
                localized.RestoreState(state.dialogue);
                dialogueSpeaker = parts.front()->Get("speaker", state.dialogue.state.speaker);
                localized.Relocalize(dialogueSpeaker, texts);
                dialogue = localized.CaptureState();
            }
        }
    }

    // A line a game update removed (or turned into another kind of command)
    // keeps the text the save recorded: the backlog is a record of what the
    // player read. Each entry is its own part of a message ([extend]).
    for (auto& entry : state.backlog) {
        if (entry.operationId.empty()) continue;  // pre-release development save
        const vn::Command* command = FindOperation(*candidate, entry.operationId);
        if (!command) continue;
        if (entry.isChoice && command->type == "choice") {
            if (auto text = show(*command, "text")) entry.text = std::move(*text);
        } else if (!entry.isChoice && command->type == "say") {
            auto text = show(*command, "value");
            if (!text) continue;
            // An [extend] part keeps the speaker of the message it goes on in.
            if (!entry.continues) entry.speaker = command->Get("speaker");
            entry.text = vn::Dialogue::WithoutRevealTags(*text);
        }
    }

    if (dialogue) {
        state.dialogue = std::move(*dialogue);
        state.vm.speaker = dialogueSpeaker;
    }
    // A caption on screen ([caption]), in the new language.
    auto& dressing = state.stage.dressing;
    if (!dressing.caption.empty() && !dressing.captionOperationId.empty())
        if (const vn::Command* command = FindOperation(*candidate, dressing.captionOperationId);
            command && command->type == "caption")
            if (auto text = show(*command, "text"); text && !text->empty()) dressing.caption = std::move(*text);

    state.runtimeProgram = std::move(candidate);
    // Every call frame of the old language's program returns into the new
    // one's: a [return] after the switch must not load the old program.
    for (auto& frame : state.vm.callStack)
        if (frame.script == state.vm.scriptPath) frame.script = candidatePath;
    state.vm.scriptPath = candidatePath;
    return true;
}

}  // namespace px
