#pragma once

#include "Engine/Audio/AudioEngine.h"
#include "Engine/Core/Types.h"
#include "Engine/Graphics/AssetCache.h"
#include "Engine/Graphics/Renderer2D.h"
#include "Engine/Graphics/CustomEffect.h"
#include "Engine/IO/VFS.h"
#include "Engine/Core/Clock.h"
#include "Engine/Platform/AppLifecycle.h"
#include "Engine/Platform/FramePacer.h"
#include "Engine/Platform/Input.h"
#include "Engine/Platform/Window.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

union SDL_Event;

namespace px {

struct RuntimeOverlayMount {
    std::string archive;
    std::vector<std::string> tombstones;
};

struct RuntimeConfig {
    std::string title = "PrismatiX";
    int width = 1280;
    int height = 720;
    int logicalWidth = 1280;
    int logicalHeight = 720;
    bool resizable = true;
    Color clearColor = Color{ 12, 14, 20, 255 };
    // Platform composition capability. Single-thread targets use deterministic
    // main-thread texture preload instead of the worker pool.
    bool asyncAssetPreload = true;
    std::string graphicsTier = "basic";
    std::vector<graphics::CustomEffectDescriptor> customEffects;

    std::vector<std::string> mountDirs = { "." };
    std::vector<std::string> mountArchives;
    // Searched after the archives (VFS::MountFallbackDirectory).
    std::vector<std::string> fallbackDirs;
    std::string archiveKey;
    std::vector<RuntimeOverlayMount> overlays;
    // Audio plays on no device and advances with the frames instead
    // (AudioEngine::Output::FrameClock): for a surface without audio output,
    // so no driver timer runs while frames do not.
    bool audioFollowsFrames = false;
};

class Runtime {
public:
    Runtime() = default;
    ~Runtime();

    Runtime(const Runtime&) = delete;
    Runtime& operator=(const Runtime&) = delete;

    bool Init(const RuntimeConfig& config);
    void Shutdown();
    // Starts another game in the running window: the content folders and
    // archives are mounted again and the asset cache, renderer, audio engine
    // and input are made anew, while SDL, the window and its graphics device
    // stay (a development session's reload). False when the new config
    // needs a new window (another graphics tier), with InitFailure set; the
    // runtime is then shut down or left without content.
    bool ReloadContent(const RuntimeConfig& config);

    bool BeginFrame();
    void EndFrame();
    // Runs once, after the frame (including screen transitions) is composited
    // and before it is presented; used to capture exactly what players see.
    void OnNextComposedFrame(std::function<void()> callback) {
        m_composedFrame = std::move(callback);
    }

    // Frame pacing (docs/shipping.md, Frame rate and power): a frame cap,
    // background caps, and sleeping while the screen does not change. Off
    // until a host turns it on; then BeginFrame waits as EndFrame decided.
    // PRISMATIX_CONTINUOUS_RENDER=1 keeps drawing every frame (the caps
    // still apply), for checking that something is not left frozen.
    void SetFramePacing(const platform::FramePacingSettings& settings);
    [[nodiscard]] const platform::FramePacer& Pacer() const { return m_pacer; }
    // What the game knows advances with time; asked after every frame.
    struct FrameActivity {
        bool busy = false;
        std::optional<std::uint64_t> wakeAtNs;  // SDL_GetTicksNS time
    };
    void SetFrameActivityProvider(std::function<FrameActivity()> provider) {
        m_frameActivity = std::move(provider);
    }

    [[nodiscard]] Window& GetWindow() { return m_window; }
    [[nodiscard]] Input& GetInput() { return m_input; }
    [[nodiscard]] Clock& GetClock() { return m_clock; }
    [[nodiscard]] io::VFS& VFS() { return m_vfs; }
    [[nodiscard]] graphics::AssetCache& Assets() { return *m_assets; }
    [[nodiscard]] graphics::Renderer2D& Renderer() { return *m_renderer; }
    [[nodiscard]] audio::AudioEngine& Audio() { return *m_audio; }
    [[nodiscard]] const RuntimeConfig& Config() const { return m_config; }
    // Android/iOS lifecycle. The Runtime pauses audio and video, trims caches
    // and stops rendering while suspended; the game only supplies its save
    // path, which runs on this thread before media is paused.
    void SetLifecyclePersistHandler(platform::AppLifecycle::PersistHandler handler) {
        m_lifecycle.SetPersistHandler(std::move(handler));
    }
    [[nodiscard]] platform::AppLifecycle& Lifecycle() { return m_lifecycle; }
    // Why the last Init returned false, in one sentence; empty after a
    // successful Init.
    [[nodiscard]] const std::string& InitFailure() const { return m_initFailure; }

private:
    static bool LifecycleEventWatch(void* userdata, SDL_Event* event);
    void HandleEvent(SDL_Event& event, bool& resized);
    // Sleeps until the time the last EndFrame chose; an idle sleep ends at
    // the first event.
    void WaitForNextFrame();
    void PlanNextFrame();
    // Logs and records why Init stopped.
    void RecordInitFailure(std::string reason);
    // Init's steps after the window: touch mapping, then the content
    // (mounts, assets, renderer, audio) ReloadContent makes again.
    void InstallTouchMapper();
    // `audioDevice`: the open device a reload keeps (AudioEngine::DetachDevice).
    bool StartContent(MIX_Mixer* audioDevice = nullptr);

    RuntimeConfig m_config;
    Window m_window;
    Input m_input;
    Clock m_clock;
    // The screen effect seen at the last BeginFrame; see BeginFrame.
    std::uint64_t m_lastScreenEffect = 0;
    io::VFS m_vfs;
    std::unique_ptr<graphics::AssetCache> m_assets;
    std::unique_ptr<graphics::Renderer2D> m_renderer;
    std::unique_ptr<audio::AudioEngine> m_audio;
    std::function<void()> m_composedFrame;
    platform::FramePacer m_pacer;
    bool m_pacing = false;
    std::function<FrameActivity()> m_frameActivity;
    platform::FrameWait m_nextFrame;
    std::uint64_t m_frameStartNs = 0;
    std::uint64_t m_waitStartNs = 0;
    std::uint64_t m_waitNs = 0;
    bool m_frameEvents = false;
    std::uint32_t m_wakeEvent = 0;
    platform::AppLifecycle m_lifecycle;
    bool m_lifecycleWatch = false;
    std::string m_initFailure;
    bool m_initialized = false;
    bool m_running = false;
};

}
