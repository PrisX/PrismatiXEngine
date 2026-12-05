#pragma once

#include <cstdint>

namespace px {

class Clock {
public:
    void Tick();
    // The next Tick() reports a zero delta, e.g. after the app was suspended.
    void Restart() { m_lastNs = 0; }

    [[nodiscard]] float DeltaSeconds() const { return m_delta; }
    // The real time since the previous Tick, not capped: what a transition
    // that must end on time advances by.
    [[nodiscard]] float RealDeltaSeconds() const { return m_realDelta; }
    [[nodiscard]] std::uint64_t NowMs() const { return m_nowMs; }
    [[nodiscard]] std::uint64_t FrameCount() const { return m_frames; }

private:
    std::uint64_t m_lastNs = 0;
    std::uint64_t m_nowMs = 0;
    std::uint64_t m_frames = 0;
    float m_delta = 0.0f;
    float m_realDelta = 0.0f;
};

}
