#pragma once

#include <cstdint>
#include <optional>

namespace px::platform {

// How often the Player draws. A visual novel shows a still screen most of
// the time; drawing it 60-240 times a second only spends a core and the
// battery, and with vsync off nothing limited the loop at all.
struct FramePacingSettings {
    bool vsync = true;
    // Frames per second at most. 0: vsync paces the loop, or without vsync
    // the display's refresh rate (60 when it is unknown).
    int maxFps = 0;
    // Caps while the window has no keyboard focus, and while it is
    // minimized, hidden or covered; 0 leaves the foreground cap.
    int unfocusedFps = 30;
    int minimizedFps = 10;
    // Sleep while nothing on screen changes, until input arrives or
    // something is due.
    bool idleSleep = true;
};

enum class WindowPresence : std::uint8_t { Focused, Unfocused, Hidden };

// What one finished frame did, for deciding when the next one starts.
struct FrameReport {
    std::uint64_t frameStartNs = 0;  // when the frame's work began
    std::uint64_t nowNs = 0;         // after it was presented
    // Renderer2D::FrameDigest: equal for frames that drew the same.
    std::uint64_t digest = 0;
    // Any event (input, window, device) arrived for this frame.
    bool events = false;
    // Something advances with time without necessarily changing this
    // frame's drawing: typing, a timed wait, auto mode, a transition, a
    // video, loading, scripts awaiting.
    bool busy = false;
    // The earliest time something is scheduled (a timer, the end of a
    // sound); the idle sleep ends there.
    std::optional<std::uint64_t> wakeAtNs;
    WindowPresence presence = WindowPresence::Focused;
    int displayHz = 0;
};

struct FrameWait {
    // When the next frame may start; 0 or a past time: at once.
    std::uint64_t untilNs = 0;
    // An idle wait ends early on any event. A frame limiter wait does not:
    // a stream of mouse motion would otherwise lift the cap.
    bool idle = false;
};

// The pacing decision, free of SDL so it can be tested.
class FramePacer {
public:
    // Frames that must draw the same before the loop sleeps, so a change
    // that lands between two frames is always drawn and confirmed.
    static constexpr int kStaticFramesBeforeIdle = 2;
    // The longest idle sleep. Anything not reported as due (an extension's
    // own timer counted in frame.update) is noticed within this time; once
    // the screen has been still for a while (kLongIdleAfter sleeps, about a
    // second) within kLongIdleWaitNs.
    static constexpr std::uint64_t kMaxIdleWaitNs = 100'000'000;
    static constexpr int kLongIdleAfter = 10;
    static constexpr std::uint64_t kLongIdleWaitNs = 250'000'000;

    void Configure(const FramePacingSettings& settings) { m_settings = settings; }
    [[nodiscard]] const FramePacingSettings& Settings() const { return m_settings; }
    // Debug override: draw every frame (the cap still applies).
    void SetContinuous(const bool continuous) { m_continuous = continuous; }
    [[nodiscard]] bool Continuous() const { return m_continuous; }

    // Frames per second the loop is held to; 0 when vsync alone paces it.
    [[nodiscard]] int FrameCap(WindowPresence presence, int displayHz) const;
    [[nodiscard]] FrameWait Next(const FrameReport& report);
    // Forget the last frame (after a resume or a long stall).
    void Reset();
    [[nodiscard]] bool Idle() const { return m_idle; }
    [[nodiscard]] int StaticFrames() const { return m_staticFrames; }

private:
    FramePacingSettings m_settings;
    bool m_continuous = false;
    bool m_haveDigest = false;
    std::uint64_t m_lastDigest = 0;
    int m_staticFrames = 0;
    int m_idleStreak = 0;
    bool m_idle = false;
};

// Ends an idle sleep from any thread (a QA request, a finished download).
void WakeFrameLoop();
// The SDL event type WakeFrameLoop posts; 0 until first used.
[[nodiscard]] std::uint32_t FrameLoopWakeEvent();

}  // namespace px::platform
