// The Player's side of the development session (DevSession.h): `prismatix
// run --dev` reloads the running game with what it rebuilt and opens it at a
// Story position, and the close button can hide the game instead of ending it.

#include "Applications/Player/PlayerAppInternal.h"

#include "Engine/Support/Logger.h"

#include <SDL3/SDL.h>

#include <filesystem>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace px::player {

namespace {
std::uint64_t CurrentProcessId() {
#if defined(_WIN32)
    return GetCurrentProcessId();
#else
    return static_cast<std::uint64_t>(getpid());
#endif
}

bool SameEffects(const std::vector<graphics::CustomEffectDescriptor>& left,
                 const std::vector<graphics::CustomEffectDescriptor>& right) {
    if (left.size() != right.size()) return false;
    for (std::size_t index = 0; index < left.size(); ++index) {
        if (left[index].id != right[index].id ||
            left[index].artifacts.size() != right[index].artifacts.size())
            return false;
        for (std::size_t artifact = 0; artifact < left[index].artifacts.size(); ++artifact)
            if (left[index].artifacts[artifact].fingerprint !=
                right[index].artifacts[artifact].fingerprint)
                return false;
    }
    return true;
}
}  // namespace

void PlayerApp::PumpDevSession() {
    if (!m_dev) return;
    // A reload that came with `show` shows the window as the new game is
    // about to draw its first frame.
    if (m_dev->showAfterReload && m_appState != AppState::BootSplash) {
        m_dev->showAfterReload = false;
        SetDevWindowVisible(true);
    }
    if (m_dev->KeepWarm() && m_dev->TakeCloseRequest() && !m_devHidden) SetDevWindowVisible(false);
    for (auto& request : m_dev->TakeRequests()) HandleDevRequest(std::move(request));
    m_dev->ServeDebugWait(SDL_GetTicks());
}

void PlayerApp::HandleDevRequest(DevSession::Request request) {
    const std::string& op = request.op;
    if (op == "hello") {
        const char* state = m_appState == AppState::BootSplash ? "boot"
                            : m_appState == AppState::Title    ? "title"
                                                               : "game";
        m_dev->Reply(request, {{"protocol", 1},
                               {"pid", CurrentProcessId()},
                               {"gameId", m_boot.gameId},
                               {"visible", !m_devHidden},
                               {"keepWarm", m_dev->KeepWarm()},
                               {"state", state}});
        return;
    }
    if (op == "show" || op == "hide") {
        SetDevWindowVisible(op == "show");
        m_dev->Reply(request, {{"visible", !m_devHidden}});
        return;
    }
    if (op == "quit") {
        m_dev->Reply(request, nlohmann::json::object());
        m_quitRequested = true;
        return;
    }
    if (op == "debug") {
        // The Story debugger (docs/studio-preview.md#story-debugger): the
        // reply is its response and the events not yet delivered. It belongs
        // to the session: breakpoints set before the story loads wait for it,
        // and a reload keeps them.
        auto& debugger = m_dev->StoryDebugger();
        if (!debugger.Attached() && m_session) debugger.Attach(m_session.get());
        nlohmann::json response = debugger.Handle(request.body.value("request", nlohmann::json()));
        debugger.Poll();
        nlohmann::json events = nlohmann::json::array();
        for (auto& event : debugger.TakeEvents()) events.push_back(std::move(event));
        m_dev->Reply(request, {{"response", std::move(response)}, {"events", std::move(events)}});
        return;
    }
    if (op == "debugEvents") {
        // Waits for the debugger's next events (DevSession.h), so an editor
        // need not ask again and again.
        m_dev->WaitForDebugEvents(std::move(request), SDL_GetTicks());
        return;
    }
    if (op != "reload") {
        m_dev->Fail(request, "PXPLAYER5042", "unknown op " + op);
        return;
    }
    if (m_reloadRequested || m_dev->reload) {
        m_dev->Fail(request, "PXPLAYER5045", "a reload is already under way");
        return;
    }
    const auto start = request.body.find("start");
    if (start != request.body.end() && !start->is_null() && !ParseStoryStart(*start)) {
        m_dev->Fail(request, "PXPLAYER5042", "start is not a Story start request ({operation, attempts})");
        return;
    }
    const auto debugRequests = request.body.find("debug");
    if (debugRequests != request.body.end() && !debugRequests->is_null() &&
        (!debugRequests->is_array() || debugRequests->size() > 64)) {
        m_dev->Fail(request, "PXPLAYER5042", "debug is an array of Story debug requests (setBreakpoints, setWatches)");
        return;
    }
    // The package as the CLI left it: what cannot change in this window
    // needs a new Player.
    const Boot next = LoadBootConfig();
    if (const auto blocker = DevReloadBlocker(next)) {
        PX_LOG_INFO("Development session reload needs a new Player: {}", *blocker);
        m_dev->Fail(request, "PXPLAYER5043", *blocker);
        return;
    }
    PX_LOG_INFO("Development session: reloading the game");
    // Breakpoints sent with the reload: set now, bound when the new story loads.
    m_dev->reloadDebugResponses = debugRequests != request.body.end() && debugRequests->is_array()
                                      ? m_dev->ApplyDebugRequests(*debugRequests)
                                      : nlohmann::json();
    m_dev->showAfterReload = request.body.value("show", true);
    m_dev->reloadRequestedMs = MillisecondsSinceProcessStart();
    m_dev->reload = std::move(request);
    m_reloadRequested = true;
}

std::optional<std::string> PlayerApp::DevReloadBlocker(const Boot& next) const {
    if (!next.valid) return "the package cannot be read";
    if (!next.development) return "the package is no longer a development Play package";
    if (next.gameId != m_boot.gameId) return "the game id changed";
    if (next.graphicsTier != m_boot.graphicsTier) return "the graphics tier changed";
    if (next.config.logicalWidth != m_boot.config.logicalWidth ||
        next.config.logicalHeight != m_boot.config.logicalHeight)
        return "the resolution changed";
    if (!SameEffects(next.config.customEffects, m_boot.config.customEffects))
        return "the custom effects changed";
    // Native extension libraries stay loaded in the process.
    std::error_code error;
    if (std::filesystem::is_directory("Plugins", error)) return "the game has native extensions";
    return std::nullopt;
}

void PlayerApp::SetDevWindowVisible(const bool visible) {
    SDL_Window* window = m_runtime.GetWindow().Handle();
    if (!window) return;
    if (visible) {
        const bool wasHidden = m_devHidden;
        m_devHidden = false;
        SDL_ShowWindow(window);
        SDL_RaiseWindow(window);
        // Time spent hidden is not frame time.
        if (wasHidden) m_runtime.GetClock().Restart();
        if (wasHidden) PX_LOG_INFO("Development session: window shown");
        return;
    }
    if (m_devHidden) return;
    m_devHidden = true;
    SDL_HideWindow(window);
    m_runtime.Audio().StopBGM(0);
    m_runtime.Audio().StopVoice();
    m_runtime.Audio().StopSE(0);
    m_runtime.Audio().StopAmbience(0);
    if (m_video) m_video->Stop();
    // `prismatix run` reports this line as the game being closed.
    PX_LOG_INFO("Development session: window hidden");
}

void PlayerApp::HiddenFrame() {
    // Nothing is drawn or advanced; the session, the owner process (both
    // wake the loop) and a system quit are all that is waited for.
    SDL_Event event;
    if (!SDL_WaitEventTimeout(&event, 500)) return;
    do {
        if (event.type == SDL_EVENT_QUIT) m_quitRequested = true;
    } while (SDL_PollEvent(&event));
}

}  // namespace px::player
