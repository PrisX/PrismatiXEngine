#pragma once

// The HUD's passing states for a screen preview (uiScreen): the [input]
// panel, a confirmation, auto and skip, and the HUD hidden by the player.
// Each is the HUD with the sample's line, as the Player shows it in that
// state, so a Screens editor can show every look of a HUD without playing
// the game up to it. Shared by the WASM Preview and its native tests.

#include "Engine/Diagnostics/Diagnostic.h"
#include "Engine/Preview/UiSampleData.h"
#include "Engine/UI/GalgameUI.h"

#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace px::preview {

// input, confirm, auto, skip, hidden.
[[nodiscard]] bool IsHudState(std::string_view screen);
[[nodiscard]] const std::vector<std::string_view>& HudStates();

// The project's player.confirmations: operation (exit, returnToTitle, ...)
// to the dialog kind it shows (the operation's own name when left out).
using ConfirmKinds = std::map<std::string, std::string, std::less<>>;
[[nodiscard]] ConfirmKinds ReadConfirmKinds(std::string_view projectSettingsJson);

// The font controls without their own draw in, chosen as the Player chooses
// it: the project's player.uiFont, else the locale's first font, else the
// stock UI font. `exists` says whether the project has a file.
[[nodiscard]] std::string ProjectUiFont(std::string_view projectSettingsJson,
                                        const std::vector<std::string>& localeFonts,
                                        const std::function<bool(const std::string&)>& exists);

// Defines what the Player defines for its dialogs (dialog.visible,
// dialog.skipNext, dialog.kind.<kind>), so a HUD with a ConfirmDialog binds
// in a preview, and clears every HUD state: no input panel, no dialog, no
// system confirmation.
void ResetHudStates(ui::GalgameUI& hud, const ConfirmKinds& kinds);

struct HudStatePresentation {
    // The Player draws the Stage alone (the HUD is hidden).
    bool hidden = false;
    // What the preview should tell the author (the HUD has no panel for this
    // state, so the Player would not show one).
    std::vector<diag::Diagnostic> notes;
};

// Shows the HUD in `state` with `view` (the sample line). Resets the other
// states first.
[[nodiscard]] Result<HudStatePresentation> PresentHudState(ui::GalgameUI& hud, std::string_view state,
                                                            const UiSampleData& sample, ui::DialoguePresentation view,
                                                            const ConfirmKinds& kinds);

}  // namespace px::preview
