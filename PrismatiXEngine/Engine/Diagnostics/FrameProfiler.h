#pragma once

#include <array>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace px::diag {

// Coarse per-frame phase timing for the Player loop. Disabled unless the
// PRISMATIX_PERF environment variable is set, in which case it logs one
// summary per second and every frame slower than the hitch threshold.
//
// A Chrome/Perfetto trace (JSON trace events) of every frame, phase, note
// and counter is written when PRISMATIX_PROFILE_TRACE names a file or the
// Player is started with `--profile-trace <file>`; it opens in
// ui.perfetto.dev or chrome://tracing.
enum class FramePhase : std::uint8_t {
    Events,
    Script,
    Logic,
    StageRender,
    UiUpdate,
    UiRender,
    Present,
    // Time the loop slept: the frame limiter, or idle frames skipped while
    // nothing on screen changes. Not work, so never part of a hitch.
    Wait,
    Count,
};

// One frame as the recorder keeps it (QA IPC `frames`): when it started,
// how long it took, its phases, its notes and the transition it drew.
struct FrameRecord {
    std::uint64_t startNs = 0;
    std::uint64_t totalNs = 0;
    std::uint64_t workNs = 0;
    std::array<std::uint64_t, 8> phaseNs{};
    std::string notes;
    // The whole-screen transition or Stage fade drawn this frame, if any,
    // and its progress (0..1) as drawn.
    std::string transition;
    float progress = -1.0f;
};

class FrameProfiler {
public:
    static FrameProfiler& Instance();
    ~FrameProfiler();
    FrameProfiler(const FrameProfiler&) = delete;
    FrameProfiler& operator=(const FrameProfiler&) = delete;

    [[nodiscard]] bool Enabled() const { return m_enabled; }
    [[nodiscard]] bool Tracing() const { return m_trace != nullptr; }
    // Starts writing a trace to `path` (UTF-8) and enables the profiler.
    // False when the file cannot be created.
    bool StartTrace(const std::string& path);
    // Completes the trace file; later frames are no longer traced.
    void FinishTrace();
    void BeginFrame();
    void EndFrame();
    void Add(FramePhase phase, std::uint64_t nanoseconds);
    // A phase that ran from `start` for `nanoseconds` (SDL_GetTicksNS); the
    // trace shows it on the frame's timeline.
    void AddSpan(FramePhase phase, std::uint64_t start, std::uint64_t nanoseconds);
    // Attaches a short note to the current frame, printed if it hitches.
    void Note(std::string_view note);
    // A named value sampled this frame (bytes, counts). `name` must be a
    // string literal: only the pointer is kept.
    void Counter(const char* name, double value);
    // Frames the loop skipped because nothing changed (logged per second).
    void CountIdleFrame() { if (m_enabled) ++m_windowIdleWakes; }
    // Keeps the last `capacity` frames (and enables the profiler) until
    // StopRecording; TakeRecording returns them and starts a new list.
    void StartRecording(std::size_t capacity);
    void StopRecording();
    [[nodiscard]] bool Recording() const { return m_recordCapacity > 0; }
    [[nodiscard]] std::vector<FrameRecord> TakeRecording();
    // What this frame drew as a transition (see FrameRecord).
    void MarkTransition(std::string_view name, float progress);
    [[nodiscard]] static std::string_view PhaseName(std::size_t phase);

private:
    FrameProfiler();
    void TraceEvent(std::string_view json);
    void FlushTrace();

    static constexpr std::size_t kPhases =
        static_cast<std::size_t>(FramePhase::Count);
    bool m_enabled = false;
    bool m_logSummaries = false;
    double m_hitchMs = 25.0;
    std::uint64_t m_frameStart = 0;
    std::uint64_t m_windowStart = 0;
    std::uint64_t m_frameIndex = 0;
    std::array<std::uint64_t, kPhases> m_frame{};
    std::array<std::uint64_t, kPhases> m_windowTotal{};
    std::array<std::uint64_t, kPhases> m_windowMax{};
    std::uint64_t m_windowFrames = 0;
    std::uint64_t m_windowFrameMax = 0;
    std::uint64_t m_windowFrameTotal = 0;
    std::uint64_t m_windowHitches = 0;
    std::uint64_t m_windowIdleWakes = 0;
    std::string m_notes;
    struct CounterValue {
        const char* name = nullptr;
        double value = 0.0;
        double traced = 0.0;
        bool everTraced = false;
    };
    std::vector<CounterValue> m_counters;
    std::vector<FrameRecord> m_records;
    std::size_t m_recordCapacity = 0;
    std::string m_frameTransition;
    float m_frameProgress = -1.0f;
    std::FILE* m_trace = nullptr;
    std::string m_traceBuffer;
    bool m_traceFirstEvent = true;
};

class ScopedFramePhase {
public:
    explicit ScopedFramePhase(FramePhase phase);
    ~ScopedFramePhase();
    ScopedFramePhase(const ScopedFramePhase&) = delete;
    ScopedFramePhase& operator=(const ScopedFramePhase&) = delete;

private:
    FramePhase m_phase;
    std::uint64_t m_start = 0;
};

}  // namespace px::diag
