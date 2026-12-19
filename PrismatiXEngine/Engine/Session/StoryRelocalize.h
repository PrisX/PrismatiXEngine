#pragma once

// Story text in another locale's program: what a language switch (or a save
// loaded in another language) shows for the lines and choices already on
// screen and in the backlog.

#include "Engine/Session/RuntimeSession.h"
#include "Engine/VN/Commands/Command.h"
#include "Engine/VN/Runtime/VM.h"
#include "Engine/VN/Runtime/VariableStore.h"

#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>

namespace px {

// A command's text in the locale, shown as the VM shows it: its translation
// by text id, else the command's own `field`; then its inline [if]s
// (`conditions`) and {name}/{=N} (`interpolations`), StoryText.h.
[[nodiscard]] std::string LocalizedCommandText(
    const vn::Command& command, std::string_view field,
    const std::unordered_map<std::string, std::string>& translations,
    const vn::VariableStore& variables, const vn::ExpressionFunctions* functions = nullptr);

// An offered option shown from `command` (the same option in the locale's
// program): its text, and a greyed-out option's reason, through `filter`
// (the extensions' line filters) as the VM shows them.
void RelocalizeChoice(vn::Choice& choice, const vn::Command& command,
                      const std::unordered_map<std::string, std::string>& translations,
                      const vn::VariableStore& variables,
                      const vn::ExpressionFunctions* functions = nullptr, const vn::LineFilter& filter = {},
                      std::string_view locale = {});

// Re-points a saved or running game state at the same Story in another
// locale's compiled program (`candidate`, shown in `locale`): the backlog,
// the pending choice and the line on screen are rebuilt from it, an
// [extend]ed message from all of its parts. False when the two programs do
// not line up. `history` is the backlog to read an [extend]ed message's
// earlier parts from when `state` carries none (a rollback checkpoint).
// A {=N} that draws a random number draws from a copy of the saved
// generator, which stays as it was. A line goes through `filter` (the
// extensions' line filters) as the VM shows it.
[[nodiscard]] bool RelocalizeRuntimeState(
    RuntimeSession::GameState& state, std::shared_ptr<const vn::Program> candidate,
    const std::string& candidatePath,
    const std::unordered_map<std::string, std::string>& translations,
    const vn::VariableStore& currentVariables, std::string_view locale,
    const std::vector<vn::BacklogEntry>* history = nullptr, const vn::LineFilter& filter = {});

}  // namespace px
