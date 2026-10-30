#include "Engine/Runtime.h"

#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>

#include <algorithm>
#include <limits>
#include <string_view>
#include <utility>

#if !defined(PRISMATIX_PREVIEW_WASM)
#include "Engine/IO/Crypto.h"
#endif
#include "Engine/Diagnostics/FrameProfiler.h"
#if !defined(PRISMATIX_PREVIEW_WASM)
#include "Engine/Video/VideoPlayer.h"
#endif
#include "Engine/Support/Logger.h"
#if defined(PRISMATIX_WEB_PLAYER)
#include <emscripten/emscripten.h>
EM_JS(bool, PrismatiXWebHidden, (), { return document.hidden; });
#endif

namespace px {

Runtime::~Runtime() { Shutdown(); }

void Runtime::RecordInitFailure(std::string reason) {
    PX_LOG_ERROR("Runtime initialization failed: {}", reason);
    m_initFailure = std::move(reason);
}

bool Runtime::Init(const RuntimeConfig& config) {
    m_config = config;
    m_initFailure.clear();

    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_EVENTS)) {
        RecordInitFailure(std::string("SDL could not start: ") + SDL_GetError());
        return false;
    }
    // Android and iOS deliver lifecycle events synchronously from inside
    // event pumping (on the thread that pumps), before the OS suspends the
    // app; a polled copy could arrive only after resuming. Desktop platforms
    // never send them.
#if !defined(PRISMATIX_WEB_PLAYER)
    m_lifecycleWatch = SDL_AddEventWatch(&Runtime::LifecycleEventWatch, this);
#endif
    // Browser beforeunload callbacks cannot await IndexedDB and may run while
    // the main Asyncify frame is suspended. Web lifecycle persistence instead
    // runs at the normal frame boundary when document visibility changes.
    if (!TTF_Init()) {
        RecordInitFailure(std::string("the font engine could not start: ") + SDL_GetError());
        SDL_Quit();
        return false;
    }

    const graphics::GraphicsTier graphicsTier =
        m_config.graphicsTier == "gpu-effects"
            ? graphics::GraphicsTier::GpuEffects
            : graphics::GraphicsTier::Basic;
    if (!m_window.Create(m_config.title, m_config.width, m_config.height,
                         m_config.resizable, graphicsTier)) {
        RecordInitFailure(std::string("the game window could not be created: ") + SDL_GetError());
        TTF_Quit();
        SDL_Quit();
        return false;
    }

    InstallTouchMapper();
    if (!StartContent()) return false;

    m_wakeEvent = platform::FrameLoopWakeEvent();
    m_initialized = true;
    m_running = true;
    PX_LOG_INFO("Runtime initialized.");
    return true;
}

void Runtime::InstallTouchMapper() {
    // Fingers use the same logical coordinates as the mouse.
    m_input.SetTouchCoordinateMapper(
        [this](const float normalizedX, const float normalizedY, float& x,
               float& y) {
            SDL_Window* window = m_window.Handle();
            SDL_Renderer* renderer = m_window.Renderer();
            int width = 0, height = 0;
            return window && renderer &&
                   SDL_GetWindowSize(window, &width, &height) &&
                   SDL_RenderCoordinatesFromWindow(
                       renderer, normalizedX * static_cast<float>(width),
                       normalizedY * static_cast<float>(height), &x, &y);
        });
}

bool Runtime::StartContent(MIX_Mixer* const audioDevice) {
    const graphics::GraphicsTier graphicsTier =
        m_config.graphicsTier == "gpu-effects"
            ? graphics::GraphicsTier::GpuEffects
            : graphics::GraphicsTier::Basic;
    for (const std::string& dir : m_config.mountDirs) {
        m_vfs.MountDirectory(dir);
    }
    for (const std::string& archive : m_config.mountArchives) {
#if defined(PRISMATIX_PREVIEW_WASM)
        (void)archive;
        RecordInitFailure("WASM preview does not mount archives");
        Shutdown();
        return false;
#else
        bool mounted = false;
        if (m_config.archiveKey.empty()) {
            mounted = m_vfs.MountArchive(archive);
        }
        else {
            const crypto::Key key = crypto::DeriveKey(m_config.archiveKey);
            mounted = m_vfs.MountArchive(archive, &key);
        }
        if (!mounted) {
            RecordInitFailure("game content '" + archive + "' could not be opened; it is missing, damaged or not for this version");
            Shutdown();
            return false;
        }
#endif
    }
#if !defined(PRISMATIX_PREVIEW_WASM)
    for (const auto& overlay : m_config.overlays) {
        if (!m_vfs.MountArchive(overlay.archive, nullptr,
                                io::ArchiveMountPriority::Overlay,
                                overlay.tombstones)) {
            RecordInitFailure("verified update '" + overlay.archive + "' could not be opened");
            Shutdown();
            return false;
        }
    }
#else
    if (!m_config.overlays.empty()) {
        RecordInitFailure("WASM preview does not mount updates");
        Shutdown();
        return false;
    }
#endif
    // Development folders stay put while the game runs: list each directory
    // once instead of asking the file system for every resource reference.
    const auto fallbackSource = io::ListedFileSource();
    for (const std::string& dir : m_config.fallbackDirs) {
        m_vfs.MountFallbackDirectory(dir, fallbackSource);
    }
    m_assets = std::make_unique<graphics::AssetCache>(m_window.Renderer(), m_vfs);
    m_assets->SetAsyncPreloadEnabled(m_config.asyncAssetPreload);
    m_renderer = std::make_unique<graphics::Renderer2D>(
        m_window.Renderer(), *m_assets,
        graphicsTier == graphics::GraphicsTier::GpuEffects);
    if (!m_renderer->Ready()) {
        RecordInitFailure("the GPU compositor shader is unavailable on this device");
        Shutdown();
        return false;
    }
    if (!m_renderer->LoadCustomEffects(m_config.customEffects, m_vfs)) {
        RecordInitFailure("the packaged custom effects are invalid or unsupported on this device");
        Shutdown();
        return false;
    }
    m_renderer->SetLogicalSize(m_config.logicalWidth, m_config.logicalHeight);

    if (m_config.logicalHeight > 0) {
        m_window.SetAspectRatio(static_cast<float>(m_config.logicalWidth) / static_cast<float>(m_config.logicalHeight));
    }
    m_audio = std::make_unique<audio::AudioEngine>(m_vfs);
    m_audio->Init(audioDevice, m_config.audioFollowsFrames
                                   ? audio::AudioEngine::Output::FrameClock
                                   : audio::AudioEngine::Output::Device);
    m_lifecycle.SetActions({
        .suspendMedia = [this] {
            if (m_audio) m_audio->SetSuspended(true);
#if !defined(PRISMATIX_PREVIEW_WASM)
            video::VideoPlayer::SetAllSuspended(true);
#endif
        },
        .resumeMedia = [this] {
            if (m_audio) m_audio->SetSuspended(false);
#if !defined(PRISMATIX_PREVIEW_WASM)
            video::VideoPlayer::SetAllSuspended(false);
#endif
        },
        .trimCaches = [this] {
            if (m_assets) (void)m_assets->TrimReclaimable();
            if (m_audio) (void)m_audio->TrimReclaimable();
        },
    });

    return true;
}

bool Runtime::ReloadContent(const RuntimeConfig& config) {
    if (!m_initialized) {
        RecordInitFailure("the runtime is not running");
        return false;
    }
    if (config.graphicsTier != m_config.graphicsTier) {
        RecordInitFailure("the graphics tier changed; the game must start again");
        return false;
    }
    m_initFailure.clear();
    // Nothing of the previous game may be called back or drawn again.
    m_lifecycle.SetActions({});
    m_lifecycle.SetPersistHandler({});
    m_frameActivity = {};
    m_composedFrame = {};
    // The audio device stays open; the engine around it starts afresh.
    MIX_Mixer* const audioDevice = m_audio ? m_audio->DetachDevice() : nullptr;
    m_audio.reset();
    m_renderer.reset();
    m_assets.reset();
    m_vfs.Clear();
    m_input = Input{};
    InstallTouchMapper();
    const std::string previousTitle = m_config.title;
    m_config = config;
    if (m_config.title != previousTitle && m_window.Handle())
        SDL_SetWindowTitle(m_window.Handle(), m_config.title.c_str());
    if (!StartContent(audioDevice)) return false;
    m_lastScreenEffect = 0;
    m_nextFrame = {};
    m_clock.Restart();
    m_pacer.Reset();
    m_running = true;
    PX_LOG_INFO("Runtime content reloaded.");
    return true;
}

void Runtime::Shutdown() {
    if (!m_initialized && !m_audio && !m_renderer && !m_assets &&
        !m_window.Valid() && SDL_WasInit(0) == 0) {
        return;
    }
    if (m_lifecycleWatch) {
        SDL_RemoveEventWatch(&Runtime::LifecycleEventWatch, this);
        m_lifecycleWatch = false;
    }
    m_lifecycle.SetActions({});
    m_audio.reset();
    m_renderer.reset();
    m_assets.reset();
    m_vfs.Clear();
    m_window.Destroy();
    if (TTF_WasInit()) TTF_Quit();
    if (SDL_WasInit(0) != 0) SDL_Quit();
    m_initialized = false;
    m_running = false;
    PX_LOG_INFO("Runtime shut down.");
}

void Runtime::SetFramePacing(const platform::FramePacingSettings& settings) {
    m_pacer.Configure(settings);
    m_window.SetVSync(settings.vsync);
    const char* continuous = SDL_getenv("PRISMATIX_CONTINUOUS_RENDER");
    m_pacer.SetContinuous(continuous && *continuous && std::string_view(continuous) != "0");
    m_pacer.Reset();
    m_nextFrame = {};
#if defined(PRISMATIX_WEB_PLAYER) || defined(__EMSCRIPTEN__)
    // The Web Player yields to requestAnimationFrame each frame, and the
    // browser throttles hidden tabs; blocking here would hold up the page.
    m_pacing = false;
#else
    m_pacing = true;
#endif
    PX_LOG_INFO("Frame pacing vsync={} maxFps={} unfocusedFps={} minimizedFps={} idleSleep={} continuous={}",
                settings.vsync, settings.maxFps, settings.unfocusedFps, settings.minimizedFps,
                settings.idleSleep, m_pacer.Continuous());
}

void Runtime::WaitForNextFrame() {
    const platform::FrameWait wait = std::exchange(m_nextFrame, {});
    if (!m_pacing || wait.untilNs == 0) return;
    const std::uint64_t start = SDL_GetTicksNS();
    if (wait.untilNs <= start) return;
    if (wait.idle) {
        // Nothing on screen changes: block until input or until something
        // is due. An event already queued ends the wait at once.
        for (;;) {
            const std::uint64_t now = SDL_GetTicksNS();
            if (now >= wait.untilNs) break;
            const std::uint64_t ms = (wait.untilNs - now + 999'999) / 1'000'000;
            if (SDL_WaitEventTimeout(nullptr, static_cast<Sint32>(std::min<std::uint64_t>(
                                                  ms, std::numeric_limits<Sint32>::max()))))
                break;
        }
        diag::FrameProfiler::Instance().CountIdleFrame();
    } else {
        // The frame cap sleeps through events: they are handled next frame,
        // as they would be after a vsync wait.
        SDL_DelayPrecise(wait.untilNs - start);
    }
    m_waitStartNs = start;
    m_waitNs = SDL_GetTicksNS() - start;
}

void Runtime::PlanNextFrame() {
    if (!m_pacing || !m_renderer) return;
    const std::uint64_t now = SDL_GetTicksNS();
    const FrameActivity activity = m_frameActivity ? m_frameActivity() : FrameActivity{};
    platform::FrameReport report;
    report.frameStartNs = m_frameStartNs;
    report.nowNs = now;
    report.digest = m_renderer->FrameDigest();
    report.events = m_frameEvents;
    // Loading admits uploads each BeginFrame, and a screen effect or a
    // held presentation is composited outside the hashed draws.
    report.busy = activity.busy || (m_assets && m_assets->HasPendingWork()) ||
                  m_renderer->ActiveScreenEffect().has_value() ||
                  m_renderer->PresentationHoldActive() || m_lifecycle.Suspended();
    report.wakeAtNs = activity.wakeAtNs;
    if (m_audio)
        if (const auto delay = m_audio->NextEventDelayMs()) {
            const std::uint64_t at = now + *delay * 1'000'000ull;
            report.wakeAtNs = report.wakeAtNs ? std::min(*report.wakeAtNs, at) : at;
        }
    report.presence = m_window.Presence();
    const auto& settings = m_pacer.Settings();
    if (!settings.vsync && settings.maxFps <= 0) report.displayHz = m_window.RefreshRate();
    m_nextFrame = m_pacer.Next(report);
}

bool Runtime::BeginFrame() {
    if (!m_running) {
        return false;
    }
    m_waitNs = 0;
    WaitForNextFrame();
    m_frameStartNs = SDL_GetTicksNS();
    diag::FrameProfiler::Instance().BeginFrame();
    if (m_waitNs > 0) diag::FrameProfiler::Instance().AddSpan(diag::FramePhase::Wait, m_waitStartNs, m_waitNs);
    const diag::ScopedFramePhase profiled(diag::FramePhase::Events);
    m_input.NewFrame();
#if defined(PRISMATIX_WEB_PLAYER)
    m_lifecycle.Handle(PrismatiXWebHidden() ? platform::LifecycleEvent::DidEnterBackground
                                         : platform::LifecycleEvent::DidEnterForeground);
#endif
    SDL_Event event;
    bool resized = false;
    m_frameEvents = false;
    while (SDL_PollEvent(&event)) {
        m_frameEvents = true;
        HandleEvent(event, resized);
    }
    // Nothing may be drawn while the app is in the background: the surface
    // can be gone. Android's SDL glue already blocks inside the pump while
    // paused; this also covers platforms that keep pumping.
    while (m_lifecycle.Suspended() && !m_input.QuitRequested() &&
           !m_lifecycle.TerminateRequested()) {
#if defined(PRISMATIX_WEB_PLAYER)
        emscripten_sleep(16);
        m_lifecycle.Handle(PrismatiXWebHidden() ? platform::LifecycleEvent::DidEnterBackground
                                             : platform::LifecycleEvent::DidEnterForeground);
        while (SDL_PollEvent(&event)) HandleEvent(event, resized);
#else
        if (SDL_WaitEventTimeout(&event, 250)) HandleEvent(event, resized);
#endif
    }
    m_input.UpdateTouch(SDL_GetTicksNS());
    if (m_lifecycle.ConsumeResumed()) {
        // The swapchain may have been recreated at a new size, and the time
        // spent suspended is not frame time.
        resized = true;
        m_clock.Restart();
        m_pacer.Reset();
    }
    if (resized && m_renderer) m_renderer->UpdateTextDensity();
    if (m_input.QuitRequested() || m_lifecycle.TerminateRequested()) {
        m_running = false;
        return false;
    }
    m_clock.Tick();
    if (m_assets) {
        m_assets->BeginFrame();
    }
    if (m_audio) {
        m_audio->AdvanceFrameClock(m_clock.DeltaSeconds());
        m_audio->Update();
    }
    {
        // An effect started during the previous frame: that frame also built
        // the incoming screen and loaded its images, so its time is not effect
        // time (counting it skipped a third of a 0.3 s screen fade). Later
        // stalls are capped so a fade slows for a frame instead of jumping.
        constexpr float kMaxEffectStep = 1.0f / 30.0f;
        const auto active = m_renderer->ActiveScreenEffect();
        const std::uint64_t handle = active ? active->handle : 0;
        const float step = handle != m_lastScreenEffect
            ? 0.0f : std::min(m_clock.DeltaSeconds(), kMaxEffectStep);
        m_lastScreenEffect = handle;
        m_renderer->UpdateScreenEffects(step);
    }
    if (!m_renderer->BeginFrame(m_config.clearColor))
        m_window.Clear(m_config.clearColor);
    return true;
}

bool Runtime::LifecycleEventWatch(void* userdata, SDL_Event* event) {
    auto* runtime = static_cast<Runtime*>(userdata);
    if (!runtime || !event) return true;
    if (const auto lifecycle =
            platform::AppLifecycle::FromSdlEventType(event->type))
        runtime->m_lifecycle.Handle(*lifecycle);
    return true;
}

void Runtime::HandleEvent(SDL_Event& event, bool& resized) {
    // Only ends an idle sleep (platform::WakeFrameLoop).
    if (m_wakeEvent != 0 && event.type == m_wakeEvent) return;
    switch (event.type) {
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        resized = true;
        break;
    case SDL_EVENT_RENDER_TARGETS_RESET:
        if (m_renderer) m_renderer->ResetRenderTargets();
        break;
    case SDL_EVENT_RENDER_DEVICE_RESET:
        if (m_assets) m_assets->ReleaseDeviceTextures();
        if (m_renderer) m_renderer->ResetRenderTargets();
        break;
    case SDL_EVENT_FINGER_DOWN:
    case SDL_EVENT_FINGER_MOTION:
    case SDL_EVENT_FINGER_UP:
    case SDL_EVENT_FINGER_CANCELED:
        // Input maps the window-normalized finger position itself (see the
        // touch mapper in Init); converting here as well scaled it twice.
        m_input.Process(event);
        return;
    default:
        break;
    }
    SDL_ConvertEventToRenderCoordinates(m_window.Renderer(), &event);
    m_input.Process(event);
}

void Runtime::EndFrame() {
    {
        const diag::ScopedFramePhase profiled(diag::FramePhase::Present);
        if (m_renderer) m_renderer->EndFrame();
        if (m_composedFrame) std::exchange(m_composedFrame, nullptr)();
        m_window.Present();
    }
    diag::FrameProfiler::Instance().EndFrame();
    PlanNextFrame();
}

}  // namespace px
