#include "Applications/Player/PlayerAppInternal.h"
#include "Engine/Platform/CrashHandler.h"

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>
EM_ASYNC_JS(void, WaitWebFrame, (), {
    await new Promise(resolve => {
        let frame;
        const finish = () => {
            if (frame) cancelAnimationFrame(frame);
            document.removeEventListener("visibilitychange", finish);
            resolve();
        };
        document.addEventListener("visibilitychange", finish, {once: true});
        if (document.hidden) setTimeout(finish, 16);
        else frame = requestAnimationFrame(finish);
    });
});
#if defined(PRISMATIX_WEB_PLAYER)
EM_JS(int, TakeWebPersistenceRequest, (), {
    if (!Module.prismatix.flushRequested) return 0;
    Module.prismatix.flushActive = Module.prismatix.flushRequested;
    Module.prismatix.flushRequested = null;
    return 1;
});
EM_JS(void, FinishWebPersistenceRequest, (int saved), {
    const request = Module.prismatix.flushActive;
    Module.prismatix.flushActive = null;
    request?.resolve(!!saved);
});
#endif
#endif

#include "Applications/Player/QaHooks.h"
#include "Applications/Player/QaIpc.h"
#include "Applications/Player/PlayerSupport.h"

#include "Engine/Graphics/Screenshot.h"
#include "Engine/Diagnostics/FrameProfiler.h"
#include "Engine/Support/Logger.h"
#include "Engine/UI/Widgets.h"

#include <SDL3/SDL.h>

#include <cstdlib>

namespace px::player {

void PlayerApp::WatchOwnerProcess() {
    const char* owner = SDL_getenv("PRISMATIX_EXIT_WITH_PROCESS");
    if (!owner || !*owner) return;
    char* end = nullptr;
    const unsigned long long pid = std::strtoull(owner, &end, 10);
    if (!end || *end != '\0' || pid == 0) {
        PX_LOG_WARN("PRISMATIX_EXIT_WITH_PROCESS is not a process id: {}", owner);
        return;
    }
    m_ownerProcessWatch = platform::ProcessExitWatch::Start(
        platform::ProcessAliveProbe(pid), [this] {
            m_ownerProcessExited = true;
            platform::WakeFrameLoop();
        });
    if (!m_ownerProcessWatch)
        PX_LOG_WARN("Cannot watch owner process {}; the game will not close with it", pid);
}

Runtime::FrameActivity PlayerApp::FrameActivity() {
    Runtime::FrameActivity activity;
    const auto& input = m_runtime.GetInput();
    bool busy = m_appState == AppState::BootSplash || m_gameStartTransitionActive ||
                m_routePreloadBatch != 0 || m_pendingSaveScreen ||
                (m_storyStartBoot && m_appState == AppState::BootSplash) ||
                !m_storyStartRequest.empty() || m_saveWrite.valid() || !m_pendingVideo.empty() ||
                m_scriptVideoHandle != 0 || m_previewStart != 0 ||
                (m_video && m_video->State() == video::PlaybackState::Playing) ||
                (m_scriptHost && (m_scriptHost->HasPendingAction() || m_scriptHost->HasPendingCommand()));
    if (m_session && m_appState == AppState::Game) {
        const auto state = m_session->VM().State();
        // Typing, timed waits, auto and skip run on the clock between
        // frames that may draw the same.
        busy = busy || m_autoMode || m_skipMode ||
               input.KeyDown(SDL_SCANCODE_LCTRL) || input.KeyDown(SDL_SCANCODE_RCTRL) ||
               state == vn::VMState::Running || state == vn::VMState::WaitingTimer ||
               state == vn::VMState::WaitingVideo || state == vn::VMState::WaitingExternal ||
               !m_session->Dialogue().Finished() ||
               // A timed choice counts down on the frames, drawn or not.
               (state == vn::VMState::WaitingChoice && m_session->VM().ChoiceTimer().has_value() &&
                m_session->VM().ChoiceTimeoutsEnabled());
    }
#if PRISMATIX_QA_HOOKS
    busy = busy || (m_qa && (m_qa->pending || !m_qa->queue.empty()));
#endif
    activity.busy = busy;
    // The pointer hides after a quiet spell (player.cursorHideDelayMs).
    if (m_cursorHideDelayMs > 0 && !m_cursorHidden) {
        const std::uint64_t due = m_cursorActiveAt + static_cast<std::uint64_t>(m_cursorHideDelayMs);
        const std::uint64_t now = m_runtime.GetClock().NowMs();
        activity.wakeAtNs = SDL_GetTicksNS() + (due > now ? due - now : 0) * 1'000'000ull;
    }
    return activity;
}

void PlayerApp::MainLoop() {
    m_runtime.SetFramePacing(m_framePacing);
    m_runtime.SetFrameActivityProvider([this] { return FrameActivity(); });
    while (!m_quitRequested) {
        if (m_ownerProcessExited) {
            PX_LOG_INFO("The process that started this game exited; closing");
            m_quitRequested = true;
            break;
        }
        // Before the frame begins, so a reload leaves the last frame on
        // screen until the next game draws its first.
        PumpDevSession();
        if (m_reloadRequested || m_quitRequested) break;
        if (m_devHidden) {
            HiddenFrame();
            continue;
        }
#if defined(__EMSCRIPTEN__)
        // Yield between complete frames. Asyncify also lets remote PDX reads
        // await fetch without freezing input or the browser's loading screen.
        WaitWebFrame();
#endif
        FinishBootTimeline();
        platform::SetCrashActivity(m_appState == AppState::Game    ? "playing the Story"
                                   : m_appState == AppState::Title ? "on the title screen"
                                                                   : "showing the boot splash");
        platform::SetCrashDetail(m_appState == AppState::Game ? std::string_view(m_session->VM().CurrentScript())
                                                              : std::string_view());
        if (!m_runtime.BeginFrame()) break;
        if (m_profileNoticePending && m_appState == AppState::Game &&
            m_ui.CurrentScreen() == ui::GalgameUI::Screen::HUD) {
            m_profileNoticePending = false;
            ShowPreviousGenerationNotice(false);
        }
        m_uiTransitionStartedThisFrame = false;
        UpdateRouteVisualPreload();
        px::Input& input = m_runtime.GetInput();
        if (const auto touch = input.TakeTouchActiveChange())
            (void)m_ui.UpdateUiData("platform.touch", Variant(*touch));
        const float dt = m_runtime.GetClock().DeltaSeconds();
        const std::uint64_t now = m_runtime.GetClock().NowMs();
        UpdateCursorVisibility(now);
        UpdateSettingsPreview(now);
        const std::string_view inputRoute = m_session->Routes().CurrentRoute();
        const bool gameInputContext = m_appState == AppState::Game &&
            !m_gameStartTransitionActive && m_viewingCG.empty() &&
            !BlockingModalOpen() &&
            (inputRoute == "hud" || inputRoute == "game");
        (void)input.SetBaseContext(gameInputContext ? "game" : "ui");
        PumpQaIpc();

        if (input.KeyPressed(SDL_SCANCODE_RETURN) &&
            (input.KeyDown(SDL_SCANCODE_LALT) || input.KeyDown(SDL_SCANCODE_RALT))) {
            (void)ApplyFullscreenSetting(!m_settings.fullscreen);
        }

        // Script jobs and accepted save/load requests have one application
        // clock and safe point, independent of the currently presented route.
        UpdateScriptScheduler(dt);
        FlushProfileIfDue();
        HarvestBackgroundSave(false);
#if defined(PRISMATIX_WEB_PLAYER)
        if (TakeWebPersistenceRequest()) {
            // Run this in the existing Asyncify frame, never from a DOM/SDL
            // callback while another WASM stack is suspended.
            bool slotSaved = true;
            if (m_appState == AppState::Game && !m_gameStartTransitionActive &&
                m_ui.CurrentScreen() != ui::GalgameUI::Screen::Video) {
                SDL_Surface* frame = graphics::CaptureFrameSurface(m_runtime.Renderer().Handle());
                slotSaved = SaveSlot(kAutoSaveSlot, graphics::EncodeThumbnailPng(frame, 256, 144));
            }
            HarvestBackgroundSave(true);
            const bool settingsSaved = SaveSettingsIfWritable();
            const bool profileSaved = SaveProfileIfWritable();
            FinishWebPersistenceRequest(slotSaved && settingsSaved && profileSaved);
        }
#endif

        if(m_appState==AppState::BootSplash){
            if(m_storyStartBoot)FinishBootPresentation();
            else SplashFrame(dt);
            m_runtime.EndFrame();
            continue;
        }

        if(m_gameStartTransitionActive){
            GameStartTransitionFrame(dt,now);
            m_runtime.EndFrame();
            continue;
        }

        if (m_routePreloadBatch) {
            ScreensFrame(0.0f);
            m_runtime.EndFrame();
            continue;
        }

        // Fullscreen CG viewer sits above everything; any click closes it.
        if (!m_viewingCG.empty()) {
            if (input.LeftClick() || input.RightClick() ||
                input.KeyPressed(SDL_SCANCODE_ESCAPE)) {
                m_viewingCG.clear();
            } else {
                int w = 0, h = 0;
                m_runtime.Renderer().GetLogicalSize(w, h);
                m_runtime.Renderer().DrawRect(
                    Rect{ 0, 0, static_cast<float>(w), static_cast<float>(h) },
                    Color{ 0, 0, 0, 255 });
                m_runtime.Renderer().DrawImageAuto(m_viewingCG, graphics::DisplayMode::Fit, 255);
                m_runtime.EndFrame();
                continue;
            }
        }

        // Declared UI shortcuts use the same command sink as authored buttons.
        // Input contexts suppress game-only bindings while a modal is open.
        bool handledUiShortcut = false;
        if (m_ui.CurrentScreen() != ui::GalgameUI::Screen::Video) {
            for (const auto& [action, command] : m_uiActionTriggers)
                if (input.ActionPressed(action)) {
                    for (const auto& event : input.FrameEvents())
                        if (event.type == InputEventType::Action &&
                            event.action == action)
                            (void)input.SuppressDefault(event.id);
                    HandleUIAction(command);
                    PX_LOG_INFO("Player UI shortcut dispatched action={} command={}",
                                action, command.command);
                    handledUiShortcut = true;
                    break;
                }
        }
        if (m_gameStartTransitionActive) {
            GameStartTransitionFrame(dt, now);
            m_runtime.EndFrame();
            continue;
        }

        // chapter.title follows the Story on every screen, not only the HUD.
        if (m_appState == AppState::Game) m_ui.PublishChapterTitle(m_session->VM().Chapter());
        // A story overlay (ctx.ui.defineOverlay) is not one: the game goes on.
        bool modalOpen = BlockingModalOpen();
        const std::string_view currentRoute =
            m_session->Routes().CurrentRoute();
        const bool gameplayRoute =
            currentRoute == "hud" || currentRoute == "game";

        bool openedByShortcut = false;
        if (!handledUiShortcut && m_appState == AppState::Game &&
            !modalOpen && gameplayRoute) {
            // Keys and gamepad buttons open these screens; a mouse button's
            // default action (a right click is also `menu`) does not:
            // player.navigation.gameRightClick decides what a right click does.
            for (const auto& [action, route] : m_screenTriggers)
                if (input.ActionPressedWithoutPointer(action)) {
                    OpenScreen(route);
                    openedByShortcut = true;
                    break;
                }
            // An input binding may have opened a modal during this frame. Do
            // not let the gameplay HUD refresh replace its authored scene.
            modalOpen = BlockingModalOpen();
        }

        if (modalOpen &&
            m_ui.CurrentScreen() != ui::GalgameUI::Screen::Video) {
            // The key that opened a menu this frame (Escape bound to `menu`
            // with a route) does not also close it.
            if (!handledUiShortcut && !openedByShortcut &&
                (input.RightClick() || input.KeyPressed(SDL_SCANCODE_ESCAPE))) {
                HandleUIAction({"overlay.close", {}});
            }
            ScreensFrame(dt);
            m_runtime.EndFrame();
            continue;
        }

        // A non-modal custom route (phone, replay selector, custom menu, ...)
        // owns presentation while the story domain remains paused. The shared
        // script scheduler above intentionally continues to run.
        if (m_appState == AppState::Game && !gameplayRoute) {
            // A screen the Story pushed (a chapter card) closes as a menu
            // does: Escape or a right click goes back to the HUD.
            if (!handledUiShortcut && m_session->Routes().CaptureState().stack.size() > 1 &&
                (input.RightClick() || input.KeyPressed(SDL_SCANCODE_ESCAPE)))
                HandleUIAction({"overlay.close", {}});
            ScreensFrame(dt);
            m_runtime.EndFrame();
            continue;
        }

        if (m_appState == AppState::Title) {
            TitleFrame(dt);
            // A title action may replace the UI root. End the frame here so
            // the click that activated Start cannot also advance the VN HUD.
            m_runtime.EndFrame();
            continue;
        }

        if (VideoFrame(dt)) {
            m_runtime.EndFrame();
            continue;
        }

        // One physical key can be bound to a UI command and a legacy game
        // action. The UI command owns this frame; do not also advance or save.
        if (handledUiShortcut) {
            ScreensFrame(dt);
            m_runtime.EndFrame();
            continue;
        }

        GameFrame(dt, now);
        SyncTextInput();
        m_runtime.EndFrame();
    }
}

}  // namespace px::player
