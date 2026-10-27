#include "Engine/Platform/FramePacer.h"
#include "Tests/TestSupport/TestHarness.h"

#include <cstdint>
#include <string>

namespace {

using px::platform::FramePacer;
using px::platform::FramePacingSettings;
using px::platform::FrameReport;
using px::platform::FrameWait;
using px::platform::WindowPresence;

constexpr std::uint64_t kMs = 1'000'000;

// Frames that each take 2 ms of work, `period` apart.
struct Loop {
    FramePacer pacer;
    std::uint64_t now = 1000 * kMs;

    FrameWait Frame(const std::uint64_t digest, const bool events = false, const bool busy = false,
                    std::optional<std::uint64_t> wakeAt = std::nullopt,
                    const WindowPresence presence = WindowPresence::Focused, const int hz = 0) {
        FrameReport report;
        report.frameStartNs = now;
        report.nowNs = now + 2 * kMs;
        report.digest = digest;
        report.events = events;
        report.busy = busy;
        report.wakeAtNs = wakeAt;
        report.presence = presence;
        report.displayHz = hz;
        const FrameWait wait = pacer.Next(report);
        now = wait.untilNs > report.nowNs ? wait.untilNs : report.nowNs;
        return wait;
    }
};

}  // namespace

int main() {
    px::test::Suite suite("FramePacer");

    suite.Run("frame cap: vsync alone, refresh rate without vsync, background caps", [&] {
        FramePacer pacer;
        suite.Expect(pacer.FrameCap(WindowPresence::Focused, 144) == 0, "vsync paces the loop by default");
        pacer.Configure({.vsync = false});
        suite.Expect(pacer.FrameCap(WindowPresence::Focused, 144) == 144,
                     "without vsync the display's refresh rate caps it");
        suite.Expect(pacer.FrameCap(WindowPresence::Focused, 0) == 60, "60 when the rate is unknown");
        pacer.Configure({.vsync = true, .maxFps = 30});
        suite.Expect(pacer.FrameCap(WindowPresence::Focused, 240) == 30, "maxFps caps a fast display");
        pacer.Configure({});
        suite.Expect(pacer.FrameCap(WindowPresence::Unfocused, 240) == 30, "an unfocused window draws at 30");
        suite.Expect(pacer.FrameCap(WindowPresence::Hidden, 240) == 10, "a minimized window draws at 10");
        pacer.Configure({.maxFps = 20, .unfocusedFps = 30});
        suite.Expect(pacer.FrameCap(WindowPresence::Unfocused, 60) == 20,
                     "a background cap never raises the foreground one");
        pacer.Configure({.unfocusedFps = 0, .minimizedFps = 0});
        suite.Expect(pacer.FrameCap(WindowPresence::Hidden, 60) == 0, "0 turns a background cap off");
    });

    suite.Run("the cap spaces frame starts, not frame ends", [&] {
        Loop loop;
        loop.pacer.Configure({.vsync = false, .maxFps = 100, .idleSleep = false});
        const std::uint64_t start = loop.now;
        const FrameWait wait = loop.Frame(1);
        suite.Expect(!wait.idle && wait.untilNs == start + 10 * kMs,
                     "the next frame starts one interval after this one started");
        Loop vsync;
        suite.Expect(vsync.Frame(1).untilNs == 0, "with vsync and no cap the next frame starts at once");
    });

    suite.Run("sleeps only after the screen drew the same twice with nothing going on", [&] {
        Loop loop;
        suite.Expect(!loop.Frame(7).idle, "the first frame has nothing to compare with");
        suite.Expect(!loop.Frame(7).idle, "one unchanged frame is not enough");
        const std::uint64_t before = loop.now;
        const FrameWait wait = loop.Frame(7);
        suite.Expect(wait.idle && wait.untilNs == before + 2 * kMs + FramePacer::kMaxIdleWaitNs,
                     "a still screen sleeps up to the idle limit");
        suite.Expect(!loop.Frame(8).idle, "a changed frame wakes the loop");
        suite.Expect(!loop.Frame(8).idle && loop.Frame(8).idle, "and it sleeps again once still");
    });

    suite.Run("input, busy work and the continuous override keep frames coming", [&] {
        Loop loop;
        for (int frame = 0; frame < 4; ++frame) (void)loop.Frame(3);
        suite.Expect(!loop.Frame(3, true).idle, "an event keeps the next frame coming");
        suite.Expect(!loop.Frame(3).idle && loop.Frame(3).idle, "and the loop sleeps two quiet frames later");
        for (int frame = 0; frame < 5; ++frame)
            suite.Expect(!loop.Frame(3, false, true).idle, "typing or a timed wait never sleeps");
        Loop continuous;
        continuous.pacer.SetContinuous(true);
        bool slept = false;
        for (int frame = 0; frame < 5; ++frame) slept = slept || continuous.Frame(3).idle;
        suite.Expect(!slept, "PRISMATIX_CONTINUOUS_RENDER draws every frame");
        Loop disabled;
        disabled.pacer.Configure({.idleSleep = false});
        slept = false;
        for (int frame = 0; frame < 5; ++frame) slept = slept || disabled.Frame(3).idle;
        suite.Expect(!slept, "idleSleep false draws every frame");
    });

    suite.Run("an idle sleep ends when something is due, but not before the cap", [&] {
        Loop loop;
        (void)loop.Frame(5);
        (void)loop.Frame(5);
        const std::uint64_t due = loop.now + 40 * kMs;
        const FrameWait wait = loop.Frame(5, false, false, due);
        suite.Expect(wait.idle && wait.untilNs == due, "the sleep ends at the next due time");
        const FrameWait now = loop.Frame(5, false, false, loop.now);
        suite.Expect(!now.idle && now.untilNs == 0, "something due now starts the next frame at once");
        Loop capped;
        capped.pacer.Configure({.vsync = false, .maxFps = 10});
        (void)capped.Frame(5);
        (void)capped.Frame(5);
        const std::uint64_t start = capped.now;
        const FrameWait early = capped.Frame(5, false, false, start + kMs);
        suite.Expect(early.untilNs == start + 100 * kMs, "a due time inside the frame interval waits for it");
    });

    suite.Run("a long still spell sleeps longer, any change resets it", [&] {
        Loop loop;
        (void)loop.Frame(4);
        (void)loop.Frame(4);
        std::uint64_t last = 0;
        for (int sleep = 0; sleep <= FramePacer::kLongIdleAfter; ++sleep) {
            const std::uint64_t end = loop.now + 2 * kMs;
            last = loop.Frame(4).untilNs - end;
            if (sleep < FramePacer::kLongIdleAfter)
                suite.Expect(last == FramePacer::kMaxIdleWaitNs, "the first second sleeps 100 ms at a time");
        }
        suite.Expect(last == FramePacer::kLongIdleWaitNs, "then up to 250 ms");
        (void)loop.Frame(5);
        (void)loop.Frame(5);
        const std::uint64_t end = loop.now + 2 * kMs;
        suite.Expect(loop.Frame(5).untilNs - end == FramePacer::kMaxIdleWaitNs,
                     "a change starts the short sleeps again");
    });

    suite.Run("reset forgets the last frame", [&] {
        Loop loop;
        for (int frame = 0; frame < 3; ++frame) (void)loop.Frame(9);
        loop.pacer.Reset();
        suite.Expect(!loop.Frame(9).idle && !loop.Frame(9).idle && loop.Frame(9).idle,
                     "after a resume the screen must be still twice again");
    });

    return suite.Finish();
}
