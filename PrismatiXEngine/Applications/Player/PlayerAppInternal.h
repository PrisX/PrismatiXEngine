#pragma once

// Helpers shared by the translation units that implement PlayerApp (see
// PlayerApp.h for the class). Nothing here is part of the Player's public
// surface.

#include "Applications/Player/PlayerApp.h"

#include <SDL3/SDL_video.h>

#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>

namespace px::player {

// A window of the requested size, shrunk (keeping its shape) to fit the
// monitor's usable area with room for the title bar, and centred. A window
// as large as the monitor would read as borderless fullscreen.
bool ShowWindowed(SDL_Window* window, int width, int height);

// Milliseconds since this process was created (on Windows, from the
// kernel's creation time, so loading the executable and its libraries
// counts; elsewhere since the first call, early in Init).
double MillisecondsSinceProcessStart();

// One line of the NVL page: the speaker in brackets, then the text.
inline std::string NvlLineText(const std::string& speaker, const std::string& text) {
    return speaker.empty() ? text : "【" + speaker + "】" + text;
}

inline std::string LocaleRuntimeIrPath(const std::string_view locale) {
    return "Runtime/Locales/" + std::string(locale) + "/main.pxir";
}

inline std::string LocaleSourceMapPath(const std::string_view locale) {
    return "Runtime/Locales/" + std::string(locale) + "/main.pxmap";
}

inline std::string ProductText(
    const std::unordered_map<std::string, std::string>& translations,
    const std::string_view id, const std::string_view fallback) {
    const auto found = translations.find(std::string(id));
    return found == translations.end() ? std::string(fallback)
                                       : found->second;
}

// Re-points a saved or running game state at the same Story in another
// locale's compiled program; false when the two programs do not line up.
bool RelocalizeRuntimeState(
    RuntimeSession::GameState& state,
    std::shared_ptr<const vn::Program> candidate,
    const std::string& candidatePath,
    const std::unordered_map<std::string, std::string>& translations,
    const vn::VariableStore& currentVariables);

}  // namespace px::player
