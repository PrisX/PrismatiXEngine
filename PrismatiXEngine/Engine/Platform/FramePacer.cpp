#include "Engine/Platform/FramePacer.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>

namespace px::platform {

int FramePacer::FrameCap(const WindowPresence presence, const int displayHz) const {
    int cap = m_settings.maxFps > 0 ? m_settings.maxFps : 0;
    if (cap == 0 && !m_settings.vsync) cap = displayHz > 0 ? displayHz : 60;
    const int background = presence == WindowPresence::Hidden ? m_settings.minimizedFps
                         : presence == WindowPresence::Unfocused ? m_settings.unfocusedFps
                         : 0;
    if (background > 0) cap = cap > 0 ? std::min(cap, background) : background;
    return cap;
}

FrameWait FramePacer::Next(const FrameReport& report) {
    const int cap = FrameCap(report.presence, report.displayHz);
    const std::uint64_t interval = cap > 0 ? 1'000'000'000ull / static_cast<std::uint64_t>(cap) : 0;
    const std::uint64_t paced = interval > 0 ? report.frameStartNs + interval : 0;

    const bool same = m_haveDigest && report.digest == m_lastDigest;
    m_haveDigest = true;
    m_lastDigest = report.digest;
    m_staticFrames = same && !report.events && !report.busy ? m_staticFrames + 1 : 0;
    m_idle = false;
    if (m_continuous || !m_settings.idleSleep || m_staticFrames < kStaticFramesBeforeIdle) {
        m_idleStreak = 0;
        return {paced > report.nowNs ? paced : 0, false};
    }

    std::uint64_t until =
        report.nowNs + (m_idleStreak >= kLongIdleAfter ? kLongIdleWaitNs : kMaxIdleWaitNs);
    if (report.wakeAtNs) until = std::min(until, *report.wakeAtNs);
    // Something due sooner than the cap allows waits for the cap.
    until = std::max(until, paced);
    if (until <= report.nowNs) return {0, false};
    m_idle = true;
    ++m_idleStreak;
    return {until, true};
}

void FramePacer::Reset() {
    m_haveDigest = false;
    m_staticFrames = 0;
    m_idleStreak = 0;
    m_idle = false;
}

namespace {
std::atomic<std::uint32_t> g_wakeEvent{0};
}

std::uint32_t FrameLoopWakeEvent() {
    std::uint32_t type = g_wakeEvent.load();
    if (type != 0) return type;
    const std::uint32_t registered = SDL_RegisterEvents(1);
    if (registered == 0) return 0;
    std::uint32_t expected = 0;
    // Another thread may have registered first; its type wins.
    return g_wakeEvent.compare_exchange_strong(expected, registered) ? registered : expected;
}

void WakeFrameLoop() {
    const std::uint32_t type = FrameLoopWakeEvent();
    if (type == 0) return;
    SDL_Event event{};
    event.type = type;
    (void)SDL_PushEvent(&event);
}

}  // namespace px::platform
