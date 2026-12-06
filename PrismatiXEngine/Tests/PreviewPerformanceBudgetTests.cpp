#include "Engine/SDK/RuntimeIr.h"
#include "Engine/Session/RuntimeIrAdapter.h"
#include "Tests/TestSupport/TestHarness.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <string>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <ctime>
#endif

namespace {

using Clock = std::chrono::steady_clock;

// The budgets bound the work the code does, so they are checked against the
// CPU time this process used. Wall time also counts the time other processes
// held the CPU, which made the budgets fail on a loaded machine (a parallel
// ctest run) without the code getting slower; it is still printed.
std::chrono::nanoseconds ProcessCpuTime() {
#ifdef _WIN32
    FILETIME creation{}, exit{}, kernel{}, user{};
    if (!GetProcessTimes(GetCurrentProcess(), &creation, &exit, &kernel, &user))
        return std::chrono::nanoseconds{0};
    const auto ticks = [](const FILETIME& time) {
        return (static_cast<std::uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
    };
    return std::chrono::nanoseconds{(ticks(kernel) + ticks(user)) * 100};
#else
    timespec time{};
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &time) != 0) return std::chrono::nanoseconds{0};
    return std::chrono::seconds{time.tv_sec} + std::chrono::nanoseconds{time.tv_nsec};
#endif
}

struct Measured {
    std::chrono::nanoseconds cpu;
    Clock::duration wall;
};

template <typename Work>
Measured Measure(Work&& work) {
    const auto cpuStart = ProcessCpuTime();
    const auto wallStart = Clock::now();
    work();
    return {ProcessCpuTime() - cpuStart, Clock::now() - wallStart};
}

long long Milliseconds(const auto duration) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(duration).count();
}

#ifdef _DEBUG
constexpr auto kColdCompileBudget = std::chrono::milliseconds(8'000);
#else
constexpr auto kColdCompileBudget = std::chrono::milliseconds(2'000);
#endif

}  // namespace

int main() {
    px::test::Suite suite("PreviewPerformanceBudgets");

    suite.Run("TenThousandOperationColdCompile", [&] {
        constexpr std::size_t operationCount = 10'000;
        px::sdk::RuntimeIrDocument document;
        document.documentId = "large-story";
        document.committedRevision = 1;
        document.operations.reserve(operationCount);
        for (std::size_t index = 0; index < operationCount; ++index) {
            px::sdk::RuntimeIrOperation operation;
            operation.operationId = "operation-" + std::to_string(index);
            operation.sourceId = "block-" + std::to_string(index);
            operation.sourceLine = static_cast<std::uint32_t>(index + 1);
            operation.kind = "narration";
            operation.text = "Large Story line";
            operation.arguments.emplace("text", "Large Story line " +
                                                    std::to_string(index));
            document.operations.push_back(std::move(operation));
        }

        decltype(px::CompileRuntimeIr(document)) program;
        const auto elapsed = Measure([&] { program = px::CompileRuntimeIr(document); });
        suite.Expect(program.errors.empty(),
                     "large Runtime IR cold compile produces no diagnostics");
        suite.Expect(program.code.size() == operationCount,
                     "large Runtime IR preserves every operation",
                     std::to_string(program.code.size()));
        suite.Expect(elapsed.cpu < kColdCompileBudget,
                     "large Runtime IR cold compile stays inside its CI budget",
                     std::to_string(Milliseconds(elapsed.cpu)) + " ms CPU");
        std::cout << "10,000 operation cold compile: " << Milliseconds(elapsed.cpu)
                  << " ms CPU, " << Milliseconds(elapsed.wall) << " ms wall\n";
    });

    return suite.Finish();
}
