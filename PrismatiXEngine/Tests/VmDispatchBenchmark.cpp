// Scheduled VM benchmark (PRISMATIX_PERFORMANCE_TESTS): how fast the VM
// executes instructions in a tight loop, how long a 100k-line story takes to
// load and how much memory loading it needs, and how long a seek to the end
// of a 10k-line scene replays. It prints numbers for before/after comparisons
// and only fails when the story cannot be loaded or executed at all; budgets
// on a shared CI machine would be noise.
#include "Engine/Audio/AudioEngine.h"
#include "Engine/Graphics/AssetCache.h"
#include "Engine/Graphics/Renderer2D.h"
#include "Engine/IO/VFS.h"
#include "Engine/SDK/RuntimeIr.h"
#include "Engine/Session/RuntimeIrAdapter.h"
#include "Engine/Session/RuntimeSession.h"
#include "Engine/VN/Runtime/Backlog.h"
#include "Engine/VN/Runtime/Dialogue.h"
#include "Engine/VN/Runtime/Stage.h"
#include "Engine/VN/Runtime/VariableStore.h"
#include "Engine/VN/Runtime/VM.h"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <malloc.h>
#include <memory>
#include <new>
#include <string>
#include <utility>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#endif

// Live and peak heap bytes, counted by replacing the global allocation
// functions: process memory counters also include heap the allocator keeps
// after a free, which hides what a data structure actually holds.
namespace {
std::atomic<std::int64_t> gLiveHeap{0};
std::atomic<std::int64_t> gPeakHeap{0};

std::size_t BlockSize(void* block) {
#ifdef _WIN32
    return _msize(block);
#else
    return malloc_usable_size(block);
#endif
}

void* CountedAllocate(const std::size_t size) {
    void* block = std::malloc(size == 0 ? 1 : size);
    if (!block) throw std::bad_alloc();
    const std::int64_t live = gLiveHeap += static_cast<std::int64_t>(BlockSize(block));
    std::int64_t peak = gPeakHeap.load(std::memory_order_relaxed);
    while (live > peak && !gPeakHeap.compare_exchange_weak(peak, live)) {}
    return block;
}

void CountedFree(void* block) noexcept {
    if (!block) return;
    gLiveHeap -= static_cast<std::int64_t>(BlockSize(block));
    std::free(block);
}
}  // namespace

void* operator new(std::size_t size) { return CountedAllocate(size); }
void* operator new[](std::size_t size) { return CountedAllocate(size); }
void* operator new(std::size_t size, const std::nothrow_t&) noexcept {
    try { return CountedAllocate(size); } catch (...) { return nullptr; }
}
void* operator new[](std::size_t size, const std::nothrow_t&) noexcept {
    try { return CountedAllocate(size); } catch (...) { return nullptr; }
}
void operator delete(void* block) noexcept { CountedFree(block); }
void operator delete[](void* block) noexcept { CountedFree(block); }
void operator delete(void* block, std::size_t) noexcept { CountedFree(block); }
void operator delete[](void* block, std::size_t) noexcept { CountedFree(block); }
void operator delete(void* block, const std::nothrow_t&) noexcept { CountedFree(block); }
void operator delete[](void* block, const std::nothrow_t&) noexcept { CountedFree(block); }

namespace {

using Clock = std::chrono::steady_clock;

double Seconds(const Clock::duration duration) {
    return std::chrono::duration<double>(duration).count();
}

struct MemorySample {
    std::uint64_t privateBytes = 0;
    std::uint64_t peakPrivateBytes = 0;
};

MemorySample SampleMemory() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS_EX counters{};
    counters.cb = sizeof(counters);
    if (GetProcessMemoryInfo(GetCurrentProcess(),
                             reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                             sizeof(counters)))
        return {counters.PrivateUsage, counters.PeakPagefileUsage};
#endif
    return {};
}

double Mebibytes(const std::uint64_t bytes) {
    return static_cast<double>(bytes) / (1024.0 * 1024.0);
}

// JSON string literal for generated ASCII text.
void AppendQuoted(std::string& out, const std::string_view text) {
    out += '"';
    out += text;
    out += '"';
}

class IrWriter {
public:
    explicit IrWriter(const std::size_t reserve) {
        m_text.reserve(reserve);
        m_text += R"({"format":"PrismatiXRuntimeIR","schemaRevision":1,)"
                  R"("documentId":"vm-benchmark","committedRevision":1,"operations":[)";
    }

    void Add(const std::string_view kind,
             std::initializer_list<std::pair<std::string_view, std::string>> arguments) {
        if (m_count++ != 0) m_text += ',';
        const std::string id = std::to_string(m_count);
        m_text += R"({"operationId":"op-)";
        m_text += id;
        m_text += R"(","sourceId":"src-)";
        m_text += id;
        m_text += R"(","kind":)";
        AppendQuoted(m_text, kind);
        m_text += R"(,"text":"","arguments":{)";
        bool first = true;
        for (const auto& [name, value] : arguments) {
            if (!first) m_text += ',';
            first = false;
            AppendQuoted(m_text, name);
            m_text += ':';
            AppendQuoted(m_text, value);
        }
        m_text += "}}";
    }

    std::string Finish() {
        m_text += "]}";
        return std::move(m_text);
    }

    [[nodiscard]] std::size_t Count() const { return m_count; }

private:
    std::string m_text;
    std::size_t m_count = 0;
};

// A commercial-shaped story: mostly dialogue with voices, regular character,
// sound, variable and background changes, and a choice every 500 lines.
std::string LargeStory(const std::size_t lines, std::size_t& operations) {
    IrWriter ir(lines * 260);
    ir.Add("scene", {{"title", "Benchmark"}});
    for (std::size_t line = 0; line < lines; ++line) {
        if (line % 1'000 == 0)
            ir.Add("background", {{"asset", "Assets/Images/bg-" + std::to_string(line % 64) + ".webp"},
                                  {"duration", "500ms"}, {"zoom", "1.1"}, {"x", "12"}});
        if (line % 50 == 0)
            ir.Add("showCharacter", {{"character", "c" + std::to_string(line % 8)},
                                     {"expression", "smile"}, {"position", "2"},
                                     {"x", "-40"}, {"scale", "1.05"}});
        if (line % 100 == 0)
            ir.Add("soundEffect", {{"asset", "Assets/SFX/se-" + std::to_string(line % 32) + ".ogg"},
                                   {"volume", "80"}});
        if (line % 200 == 0)
            ir.Add("setVariable", {{"name", "affection"}, {"add", "1"}});
        std::string text = "Line " + std::to_string(line) +
                           ": the quick brown fox jumps over the lazy dog.";
        if (line % 10 == 0)
            ir.Add("dialogue", {{"speaker", "Speaker " + std::to_string(line % 16)},
                                {"character", "c" + std::to_string(line % 8)},
                                {"text", std::move(text)},
                                {"voice", "Assets/Voice/v-" + std::to_string(line) + ".ogg"}});
        else
            ir.Add("dialogue", {{"speaker", "Speaker " + std::to_string(line % 16)},
                                {"text", std::move(text)}});
        if (line % 500 == 499) {
            const std::string label = "resume-" + std::to_string(line);
            ir.Add("choiceOption", {{"text", "Choice A"}, {"target", label}});
            ir.Add("choiceOption", {{"text", "Choice B"}, {"target", label}});
            ir.Add("label", {{"target", label}});
        }
    }
    ir.Add("endStory", {});
    operations = ir.Count();
    return ir.Finish();
}

// Instructions that never wait: the cost measured is dispatch and operand
// handling, not presentation.
std::string ControlLoop(const std::size_t blocks) {
    IrWriter ir(blocks * 900);
    for (std::size_t block = 0; block < blocks; ++block) {
        const std::string next = "b" + std::to_string(block);
        ir.Add("scene", {{"title", "Block " + std::to_string(block)}});
        ir.Add("setVariable", {{"name", "counter"}, {"add", "1"}});
        ir.Add("setVariable", {{"name", "flag"}, {"value", "true"}, {"type", "boolean"}});
        ir.Add("stopSoundEffect", {{"fade", "0ms"}, {"channel", "3"}});
        ir.Add("hideCharacters", {{"transition", "false"}});
        ir.Add("shake", {{"duration", "0ms"}, {"amplitude", "4"}});
        ir.Add("jump", {{"target", next}});
        ir.Add("label", {{"target", next}});
    }
    return ir.Finish();
}

struct Headless {
    px::io::VFS vfs;
    px::audio::AudioEngine audio{vfs};
    px::graphics::AssetCache assets{nullptr, vfs};
    px::graphics::Renderer2D renderer{nullptr, assets};
};

int BenchmarkLoad(const std::size_t lines) {
    std::size_t operations = 0;
    const std::string story = LargeStory(lines, operations);
    std::cout << "story: " << lines << " dialogue lines, " << operations
              << " Runtime IR operations, " << Mebibytes(story.size()) << " MiB JSON\n";

    Headless headless;
    // Parse and compile separately first, to attribute the time.
    {
        auto start = Clock::now();
        auto parsed = px::sdk::ParseRuntimeIr(story);
        const double parseSeconds = Seconds(Clock::now() - start);
        if (!parsed.Valid()) {
            std::cerr << "FAIL: benchmark story does not parse\n";
            return 1;
        }
        start = Clock::now();
        auto program = px::CompileRuntimeIr(parsed.document);
        const double compileSeconds = Seconds(Clock::now() - start);
        if (!program.errors.empty()) {
            std::cerr << "FAIL: benchmark story does not compile: " << program.errors.front() << '\n';
            return 1;
        }
        std::cout << "load.parse_ms " << parseSeconds * 1000.0 << '\n'
                  << "load.compile_ms " << compileSeconds * 1000.0 << '\n'
                  << "load.instructions " << program.code.size() << '\n';
    }

    // The whole Player path: Runtime IR text to a started session.
    const MemorySample before = SampleMemory();
    const std::int64_t heapBefore = gLiveHeap.load();
    gPeakHeap.store(heapBefore);
    double sessionSeconds = 0.0;
    MemorySample loaded;
    std::int64_t heapLoaded = 0;
    {
        px::RuntimeSession session({headless.vfs, headless.audio, headless.renderer,
                                    headless.assets});
        const auto start = Clock::now();
        if (!session.StartRuntimeIrText(story, "Runtime/benchmark.pxir")) {
            std::cerr << "FAIL: benchmark story does not start\n";
            return 1;
        }
        sessionSeconds = Seconds(Clock::now() - start);
        loaded = SampleMemory();
        heapLoaded = gLiveHeap.load();
    }
    std::cout << "load.session_ms " << sessionSeconds * 1000.0 << '\n'
              << "load.heap_retained_mib "
              << Mebibytes(static_cast<std::uint64_t>(heapLoaded - heapBefore)) << '\n'
              << "load.heap_peak_mib "
              << Mebibytes(static_cast<std::uint64_t>(gPeakHeap.load() - heapBefore)) << '\n';
#ifdef _WIN32
    std::cout << "load.private_retained_mib " << Mebibytes(loaded.privateBytes - before.privateBytes) << '\n'
              << "load.private_peak_mib " << Mebibytes(loaded.peakPrivateBytes - before.privateBytes) << '\n';
#endif
    return 0;
}

int BenchmarkDispatch() {
    Headless headless;
    px::vn::Stage stage(headless.renderer, headless.assets);
    px::vn::Dialogue dialogue;
    px::vn::VariableStore variables;
    px::vn::Backlog backlog;
    px::vn::VM vm(headless.vfs, headless.audio, stage, dialogue, variables, backlog);
    px::vn::VMConfig config;
    config.maxInstructionsWithoutYield = ~std::uint64_t{0};
    vm.SetConfig(config);
    vm.SetCommandHook([](const px::vn::Command&) { return true; });

    auto parsed = px::sdk::ParseRuntimeIr(ControlLoop(5'000));
    auto program = px::CompileRuntimeIr(parsed.document);
    if (!parsed.Valid() || !program.errors.empty()) {
        std::cerr << "FAIL: dispatch loop does not compile\n";
        return 1;
    }
    const std::size_t length = program.code.size();
    if (!vm.LoadCompiledProgram(std::move(program), "Runtime/dispatch.pxir")) {
        std::cerr << "FAIL: dispatch loop does not load\n";
        return 1;
    }
    std::size_t executed = 0;
    const auto start = Clock::now();
    const auto deadline = start + std::chrono::seconds(2);
    while (Clock::now() < deadline) {
        if (vm.State() == px::vn::VMState::Finished && !vm.RestartAt(0, false)) {
            std::cerr << "FAIL: dispatch loop does not restart\n";
            return 1;
        }
        executed += vm.RunSlice(100'000).instructions;
    }
    const double seconds = Seconds(Clock::now() - start);
    std::cout << "dispatch.program_instructions " << length << '\n'
              << "dispatch.instructions_per_second "
              << static_cast<double>(executed) / seconds << '\n';
    return 0;
}

int BenchmarkSeek(const std::size_t lines) {
    std::size_t operations = 0;
    auto parsed = px::sdk::ParseRuntimeIr(LargeStory(lines, operations));
    const auto program = px::CompileRuntimeIr(parsed.document);
    if (!parsed.Valid() || !program.errors.empty()) {
        std::cerr << "FAIL: seek story does not compile\n";
        return 1;
    }
    // The last dialogue of the scene, reached without a choice path: the
    // choices every 500 lines jump to the label right after them.
    int target = -1;
    for (int index = static_cast<int>(program.code.size()) - 1; index >= 0; --index)
        if (program.code[static_cast<std::size_t>(index)].type == "say") {
            target = index;
            break;
        }
    Headless headless;
    px::vn::Stage stage(headless.renderer, headless.assets);
    px::vn::Dialogue dialogue;
    px::vn::VariableStore variables;
    px::vn::Backlog backlog;
    px::vn::VM vm(headless.vfs, headless.audio, stage, dialogue, variables, backlog);
    vm.SetCommandHook([](const px::vn::Command&) { return true; });
    std::vector<int> choices(lines / 500 + 1, 0);
    double best = 1e9;
    for (int attempt = 0; attempt < 3; ++attempt) {
        auto copy = program;
        if (!vm.LoadCompiledProgram(std::move(copy), "Runtime/seek.pxir")) return 1;
        const auto start = Clock::now();
        const auto status = vm.ReplayCompiledProgramAt(target, choices);
        best = std::min(best, Seconds(Clock::now() - start));
        if (status != px::vn::ProgramSeekStatus::Applied) {
            std::cerr << "FAIL: seek to the end of the scene was not applied ("
                      << static_cast<int>(status) << ")\n";
            return 1;
        }
    }
    std::cout << "seek.lines " << lines << '\n'
              << "seek.to_end_ms " << best * 1000.0 << '\n';
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    std::size_t lines = 100'000;
    for (int index = 1; index < argc; ++index)
        if (std::strcmp(argv[index], "--lines") == 0 && index + 1 < argc)
            lines = static_cast<std::size_t>(std::strtoull(argv[++index], nullptr, 10));
    // Load first: its peak memory is measured against a process that has
    // not yet allocated anything else.
    if (const int failed = BenchmarkLoad(lines)) return failed;
    if (const int failed = BenchmarkDispatch()) return failed;
    if (const int failed = BenchmarkSeek(10'000)) return failed;
    return 0;
}
