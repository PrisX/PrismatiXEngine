// Runtime IR load benchmark: how long a compiled game's Runtime IR and source
// map take to load, and how much heap the load needs, without a window.
//
//   PrismatiXRuntimeIrLoadBenchmark <artifact dir> [--runs 5]
//
// <artifact dir> is a `prismatix build --artifact-only` output. It times the
// steps the Player takes to its first story frame (Runtime/main.pxir read
// through the VFS, parsed, compiled, asset references resolved, VM loaded:
// RuntimeSession::StartRuntimeIr) and each step alone, then the source map
// the Player loads lazily on its first diagnostic. Memory is the live and
// peak heap of the load, counted by replacing the global allocator. It
// prints numbers for before/after comparisons; it never fails on a budget.
#include "Engine/Audio/AudioEngine.h"
#include "Engine/Graphics/AssetCache.h"
#include "Engine/Graphics/Renderer2D.h"
#include "Engine/IO/VFS.h"
#include "Engine/SDK/RuntimeIr.h"
#include "Engine/SDK/RuntimeIrView.h"
#include "Engine/SDK/SourceMap.h"
#include "Engine/Session/RuntimeAssetResolver.h"
#include "Engine/Session/RuntimeIrAdapter.h"
#include "Engine/Session/RuntimeSession.h"
#include "Engine/Support/Utf8Path.h"
#include "Engine/VN/Commands/CommandRegistry.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <malloc.h>
#include <new>
#include <string>
#include <vector>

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

double Milliseconds(const Clock::duration duration) {
    return std::chrono::duration<double, std::milli>(duration).count();
}

double Mebibytes(const std::int64_t bytes) {
    return static_cast<double>(bytes) / (1024.0 * 1024.0);
}

struct Headless {
    px::io::VFS vfs;
    px::audio::AudioEngine audio{vfs};
    px::graphics::AssetCache assets{nullptr, vfs};
    px::graphics::Renderer2D renderer{nullptr, assets};
};

// Heap of one step: what it keeps and the most it held at once.
struct HeapScope {
    std::int64_t before = gLiveHeap.load();
    HeapScope() { gPeakHeap.store(before); }
    [[nodiscard]] double Retained() const { return Mebibytes(gLiveHeap.load() - before); }
    [[nodiscard]] double Peak() const { return Mebibytes(gPeakHeap.load() - before); }
};

double Median(std::vector<double> values) {
    std::sort(values.begin(), values.end());
    return values[values.size() / 2];
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: PrismatiXRuntimeIrLoadBenchmark <artifact dir> [--runs 5]\n";
        return 2;
    }
    const std::filesystem::path root = px::PathFromUtf8(argv[1]);
    int runs = 5;
    for (int index = 2; index < argc; ++index)
        if (std::strcmp(argv[index], "--runs") == 0 && index + 1 < argc)
            runs = std::max(1, std::atoi(argv[++index]));
    constexpr const char* irPath = "Runtime/main.pxir";
    constexpr const char* mapPath = "Runtime/main.pxmap";

    Headless headless;
    headless.vfs.MountDirectory(argv[1]);
    const auto irBytes = std::filesystem::file_size(root / irPath);
    const auto mapBytes = std::filesystem::file_size(root / mapPath);
    std::cout << "ir.bytes " << irBytes << " (" << Mebibytes(static_cast<std::int64_t>(irBytes)) << " MiB)\n"
              << "map.bytes " << mapBytes << " (" << Mebibytes(static_cast<std::int64_t>(mapBytes)) << " MiB)\n";

    // Each step alone, median of `runs`.
    std::vector<double> readMs, parseMs, compileMs, mapMs;
    std::size_t operations = 0, instructions = 0;
    double documentMib = 0.0, programMib = 0.0, linkedMib = 0.0;
    std::vector<double> resolveMs, linkMs, viewParseMs, viewCompileMs;
    for (int run = 0; run < runs; ++run) {
        auto start = Clock::now();
        const auto bytes = headless.vfs.Read(irPath);
        readMs.push_back(Milliseconds(Clock::now() - start));
        if (!bytes) {
            std::cerr << "FAIL: " << irPath << " could not be read\n";
            return 1;
        }
        const std::string_view text(reinterpret_cast<const char*>(bytes->data()), bytes->size());
        const std::int64_t heapBefore = gLiveHeap.load();
        start = Clock::now();
        auto parsed = px::sdk::ParseRuntimeIr(text);
        parseMs.push_back(Milliseconds(Clock::now() - start));
        if (!parsed.Valid()) {
            std::cerr << "FAIL: Runtime IR does not parse: " << parsed.diagnostics.front().code
                      << ' ' << parsed.diagnostics.front().message << '\n';
            return 1;
        }
        operations = parsed.document.operations.size();
        documentMib = Mebibytes(gLiveHeap.load() - heapBefore);
        start = Clock::now();
        auto program = px::CompileRuntimeIr(std::move(parsed.document), px::vn::CommandRegistry::Global());
        compileMs.push_back(Milliseconds(Clock::now() - start));
        if (!program.errors.empty()) {
            std::cerr << "FAIL: Runtime IR does not compile: " << program.errors.front() << '\n';
            return 1;
        }
        instructions = program.code.size();
        programMib = Mebibytes(gLiveHeap.load() - heapBefore);
        start = Clock::now();
        if (px::UsesRuntimeAssetReferences(program)) {
            const auto manifest = headless.vfs.ReadText("project.pxproject");
            auto resolved = px::ResolveRuntimeAssetReferences(
                std::move(program), manifest.value_or(std::string{}),
                [&headless](const std::string_view path) { return headless.vfs.Exists(path); },
                irPath);
            if (!resolved) {
                std::cerr << "FAIL: asset references do not resolve\n";
                return 1;
            }
            program = resolved.TakeValue();
        }
        resolveMs.push_back(Milliseconds(Clock::now() - start));
        start = Clock::now();
        px::vn::LinkProgram(program);
        linkMs.push_back(Milliseconds(Clock::now() - start));
        linkedMib = Mebibytes(gLiveHeap.load() - heapBefore);
        // A binary file as the Player reads it: views of the bytes, compiled
        // straight into a program.
        if (px::sdk::IsBinaryRuntimeIr(text)) {
            start = Clock::now();
            const auto view = px::sdk::ParseRuntimeIrView(text);
            viewParseMs.push_back(Milliseconds(Clock::now() - start));
            start = Clock::now();
            const auto viewed = px::CompileRuntimeIr(view.document, px::vn::CommandRegistry::Global());
            viewCompileMs.push_back(Milliseconds(Clock::now() - start));
            if (!view.Valid() || viewed.code.size() != instructions) {
                std::cerr << "FAIL: the binary view compiles differently\n";
                return 1;
            }
        }
        const auto map = headless.vfs.Read(mapPath);
        if (!map) {
            std::cerr << "FAIL: " << mapPath << " could not be read\n";
            return 1;
        }
        start = Clock::now();
        const auto parsedMap = px::sdk::ParseSourceMap(
            std::string_view(reinterpret_cast<const char*>(map->data()), map->size()));
        mapMs.push_back(Milliseconds(Clock::now() - start));
        if (!parsedMap.Valid()) {
            std::cerr << "FAIL: source map does not parse: " << parsedMap.diagnostics.front().code << '\n';
            return 1;
        }
    }
    std::cout << "ir.operations " << operations << '\n'
              << "ir.instructions " << instructions << '\n'
              << "load.read_ms " << Median(readMs) << '\n'
              << "load.parse_ms " << Median(parseMs) << '\n'
              << "load.compile_ms " << Median(compileMs) << '\n'
              << "load.document_heap_mib " << documentMib << '\n'
              << "load.program_heap_mib " << programMib << " (compiled, not yet linked)\n"
              << "load.resolve_assets_ms " << Median(resolveMs) << '\n'
              << "load.link_ms " << Median(linkMs) << '\n'
              << "load.linked_program_heap_mib " << linkedMib << '\n'
              << "map.parse_ms " << Median(mapMs) << '\n';
    if (!viewParseMs.empty())
        std::cout << "load.view_parse_ms " << Median(viewParseMs) << " (binary, as the Player reads it)\n"
                  << "load.view_compile_ms " << Median(viewCompileMs) << '\n';

    // The Player's path, through the VFS, to a started session.
    std::vector<double> sessionMs;
    double retained = 0.0, peak = 0.0;
    for (int run = 0; run < runs; ++run) {
        px::RuntimeSession session({headless.vfs, headless.audio, headless.renderer, headless.assets});
        const HeapScope heap;
        const auto start = Clock::now();
        if (!session.StartRuntimeIr(irPath)) {
            std::cerr << "FAIL: the story does not start\n";
            return 1;
        }
        sessionMs.push_back(Milliseconds(Clock::now() - start));
        retained = heap.Retained();
        peak = std::max(peak, heap.Peak());
    }
    std::cout << "session.start_ms " << Median(sessionMs) << '\n'
              << "session.heap_retained_mib " << retained << '\n'
              << "session.heap_peak_mib " << peak << '\n';

    // The source map, as the Player loads it on its first diagnostic.
    {
        const HeapScope heap;
        auto map = headless.vfs.Read(mapPath);
        auto parsedMap = px::sdk::ParseSourceMap(
            std::string_view(reinterpret_cast<const char*>(map->data()), map->size()));
        map.reset();
        const auto keep = std::move(parsedMap.document);
        parsedMap = {};
        std::cout << "map.heap_peak_mib " << heap.Peak() << '\n'
                  << "map.heap_retained_mib " << heap.Retained() << '\n';
    }
    return 0;
}
