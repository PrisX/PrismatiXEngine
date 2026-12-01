#pragma once

// Story text in another locale's program: what a language switch shows for
// the lines and choices already on screen.

#include "Engine/VN/Commands/Command.h"
#include "Engine/VN/Runtime/VM.h"
#include "Engine/VN/Runtime/VariableStore.h"

#include <string>
#include <string_view>
#include <unordered_map>

namespace px::player {

// A command's text in the locale: its translation by text id, else the
// command's own field, with {variables} filled in.
inline std::string LocalizedCommandText(
    const vn::Command& command, const std::string_view field,
    const std::unordered_map<std::string, std::string>& translations,
    const vn::VariableStore& variables) {
    const std::string textId = command.Get("textId", command.sourceId);
    const auto translated = translations.find(textId);
    return variables.Substitute(translated == translations.end()
                                    ? command.Get(field)
                                    : translated->second);
}

// An offered option shown from `command` (the same option in the locale's
// program): its text, and a greyed-out option's reason.
inline void RelocalizeChoice(vn::Choice& choice, const vn::Command& command,
                             const std::unordered_map<std::string, std::string>& translations,
                             const vn::VariableStore& variables) {
    choice.text = LocalizedCommandText(command, "text", translations, variables);
    if (choice.disabled) choice.reason = variables.Substitute(command.Get("reason"));
}

}  // namespace px::player
