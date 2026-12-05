#include "Engine/Diagnostics/FrameProfiler.h"

#include "Engine/Core/NumberParsing.h"
#include "Engine/Support/Logger.h"
#include "Engine/Support/Utf8Path.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <charconv>
#include <cstring>

namespace px::diag {

namespace {
constexpr std::array<std::string_view, 8> kPhaseNames{
    "events", "script", "logic", "stage", "uiUpdate", "uiRender", "present", "wait"};
static_assert(kPhaseNames.size() == static_cast<std::size_t>(FramePhase::Count));

// Buffered trace text is written out in chunks this large, so tracing a
// long session costs one small write a few times a second.
constexpr std::size_t kTraceFlushBytes = 256 * 1024;

double Ms(const std::uint64_t nanoseconds) {
    return static_cast<double>(nanoseconds) / 1'000'000.0;
}

// Trace timestamps are microseconds; three decimals keep nanoseconds.
std::string Micros(const std::uint64_t nanoseconds) {
    return fmt::format("{}.{:03}", nanoseconds / 1000u, nanoseconds % 1000u);
}

void AppendJsonString(std::string& out, const std::string_view value) {
    out += '"';
    for (const char c : value) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (static_cast<unsigned char>(c) < 0x20)
                out += fmt::format("\\u{:04x}", static_cast<unsigned>(c));
            else
                out += c;
        }
    }
    out += '"';
}
}  // namespace

FrameProfiler& FrameProfiler::Instance() {
    static FrameProfiler profiler;
    return profiler;
}

FrameProfiler::FrameProfiler() {
    if (const char* trace = SDL_getenv("PRISMATIX_PROFILE_TRACE"); trace && *trace)
        (void)StartTrace(trace);
    const char* value = SDL_getenv("PRISMATIX_PERF");
    m_logSummaries = value && *value && std::string_view(value) != "0";
    if (!m_logSummaries) return;
    m_enabled = true;
    const std::string_view text(value);
    double threshold = 0.0;
    if (ParseFiniteDouble(text, threshold) && threshold > 1.0) m_hitchMs = threshold;
    PX_LOG_INFO("Frame profiler enabled hitchMs={}", m_hitchMs);
}

FrameProfiler::~FrameProfiler() { FinishTrace(); }

bool FrameProfiler::StartTrace(const std::string& path) {
    FinishTrace();
#ifdef _WIN32
    std::FILE* file = nullptr;
    if (_wfopen_s(&file, PathFromUtf8(path).c_str(), L"wb") != 0) file = nullptr;
#else
    std::FILE* file = std::fopen(path.c_str(), "wb");
#endif
    if (!file) {
        PX_LOG_WARN("Cannot write the profile trace {}", path);
        return false;
    }
    m_trace = file;
    m_enabled = true;
    m_traceFirstEvent = true;
    m_traceBuffer = "[\n";
    // The JSON array form: a viewer still loads a trace whose closing
    // bracket is missing because the game was killed.
    TraceEvent(R"({"ph":"M","pid":1,"tid":1,"name":"process_name","args":{"name":"PrismatiX"}})");
    TraceEvent(R"({"ph":"M","pid":1,"tid":1,"name":"thread_name","args":{"name":"main loop"}})");
    PX_LOG_INFO("Writing profile trace {}", path);
    return true;
}

void FrameProfiler::FinishTrace() {
    if (!m_trace) return;
    m_traceBuffer += "\n]\n";
    FlushTrace();
    std::fclose(m_trace);
    m_trace = nullptr;
    m_enabled = m_logSummaries || Recording();
}

void FrameProfiler::TraceEvent(const std::string_view json) {
    if (!m_trace) return;
    if (!m_traceFirstEvent) m_traceBuffer += ",\n";
    m_traceFirstEvent = false;
    m_traceBuffer += json;
    if (m_traceBuffer.size() >= kTraceFlushBytes) FlushTrace();
}

void FrameProfiler::FlushTrace() {
    if (!m_trace || m_traceBuffer.empty()) return;
    if (std::fwrite(m_traceBuffer.data(), 1, m_traceBuffer.size(), m_trace) !=
        m_traceBuffer.size()) {
        PX_LOG_WARN("Profile trace write failed; tracing stops");
        m_traceBuffer.clear();
        std::fclose(m_trace);
        m_trace = nullptr;
        m_enabled = m_logSummaries || Recording();
        return;
    }
    m_traceBuffer.clear();
}

void FrameProfiler::BeginFrame() {
    if (!m_enabled) return;
    m_frameStart = SDL_GetTicksNS();
    if (m_windowStart == 0) m_windowStart = m_frameStart;
    m_frame.fill(0);
    m_notes.clear();
    m_frameTransition.clear();
    m_frameProgress = -1.0f;
}

void FrameProfiler::StartRecording(const std::size_t capacity) {
    m_recordCapacity = std::max<std::size_t>(capacity, 1);
    m_records.clear();
    m_enabled = true;
}

void FrameProfiler::StopRecording() {
    m_recordCapacity = 0;
    m_records.clear();
    m_enabled = m_logSummaries || m_trace != nullptr;
}

std::vector<FrameRecord> FrameProfiler::TakeRecording() {
    std::vector<FrameRecord> taken;
    taken.swap(m_records);
    return taken;
}

std::string_view FrameProfiler::PhaseName(const std::size_t phase) {
    return phase < kPhaseNames.size() ? kPhaseNames[phase] : std::string_view{};
}

void FrameProfiler::MarkTransition(const std::string_view name, const float progress) {
    if (!m_enabled) return;
    m_frameTransition = name;
    m_frameProgress = progress;
}

void FrameProfiler::EndFrame() {
    if (!m_enabled || m_frameStart == 0) return;
    const std::uint64_t now = SDL_GetTicksNS();
    const std::uint64_t total = now - m_frameStart;
    ++m_frameIndex;
    ++m_windowFrames;
    m_windowFrameTotal += total;
    m_windowFrameMax = std::max(m_windowFrameMax, total);
    for (std::size_t i = 0; i < kPhases; ++i) {
        m_windowTotal[i] += m_frame[i];
        m_windowMax[i] = std::max(m_windowMax[i], m_frame[i]);
    }
    // Present includes the vsync wait, so a hitch is judged on work only.
    // The limiter's or an idle wait comes before BeginFrame: not frame time.
    const std::uint64_t work =
        total - std::min(total, m_frame[static_cast<std::size_t>(FramePhase::Present)]);
    const bool hitch = Ms(work) >= m_hitchMs;
    if (m_trace) {
        std::string event = fmt::format(
            R"({{"ph":"X","pid":1,"tid":1,"name":"frame","ts":{},"dur":{},"args":{{"frame":{},"workMs":{:.3f})",
            Micros(m_frameStart), Micros(total), m_frameIndex, Ms(work));
        if (!m_notes.empty()) {
            event += ",\"notes\":";
            AppendJsonString(event, m_notes);
        }
        event += "}}";
        TraceEvent(event);
        for (auto& counter : m_counters) {
            if (counter.everTraced && counter.traced == counter.value) continue;
            counter.traced = counter.value;
            counter.everTraced = true;
            std::string sample = R"({"ph":"C","pid":1,"tid":1,"name":)";
            AppendJsonString(sample, counter.name);
            sample += fmt::format(R"(,"ts":{},"args":{{"value":{}}}}})", Micros(now), counter.value);
            TraceEvent(sample);
        }
    }
    if (Recording()) {
        if (m_records.size() >= m_recordCapacity) m_records.erase(m_records.begin());
        FrameRecord record;
        record.startNs = m_frameStart;
        record.totalNs = total;
        record.workNs = work;
        for (std::size_t i = 0; i < kPhases && i < record.phaseNs.size(); ++i) record.phaseNs[i] = m_frame[i];
        record.notes = m_notes;
        record.transition = m_frameTransition;
        record.progress = m_frameProgress;
        m_records.push_back(std::move(record));
    }
    if (hitch) ++m_windowHitches;
    if (hitch && m_logSummaries) {
        std::string phases;
        for (std::size_t i = 0; i < kPhases; ++i)
            phases += fmt::format(" {}={:.2f}", kPhaseNames[i], Ms(m_frame[i]));
        PX_LOG_WARN("Frame hitch work={:.2f}ms total={:.2f}ms{}{}{}", Ms(work),
                    Ms(total), phases, m_notes.empty() ? "" : " notes=",
                    m_notes);
    }
    if (now - m_windowStart >= 1'000'000'000ull) {
        if (m_logSummaries) {
            std::string phases;
            for (std::size_t i = 0; i < kPhases; ++i)
                phases += fmt::format(" {}={:.2f}/{:.2f}", kPhaseNames[i],
                                      Ms(m_windowTotal[i]) / static_cast<double>(m_windowFrames),
                                      Ms(m_windowMax[i]));
            std::string counters;
            for (const auto& counter : m_counters)
                counters += fmt::format(" {}={}", counter.name, counter.value);
            PX_LOG_INFO("Frame stats fps={} idleWakes={} avg={:.2f}ms max={:.2f}ms hitches={} avg/max:{}{}",
                        m_windowFrames, m_windowIdleWakes,
                        Ms(m_windowFrameTotal) / static_cast<double>(m_windowFrames),
                        Ms(m_windowFrameMax), m_windowHitches, phases, counters);
        }
        m_windowStart = now;
        m_windowFrames = 0;
        m_windowFrameTotal = 0;
        m_windowFrameMax = 0;
        m_windowHitches = 0;
        m_windowIdleWakes = 0;
        m_windowTotal.fill(0);
        m_windowMax.fill(0);
        // A trace read while the game still runs shows whole seconds.
        FlushTrace();
        if (m_trace) std::fflush(m_trace);
    }
    m_frameStart = 0;
}

void FrameProfiler::Add(const FramePhase phase, const std::uint64_t nanoseconds) {
    if (!m_enabled) return;
    m_frame[static_cast<std::size_t>(phase)] += nanoseconds;
}

void FrameProfiler::AddSpan(const FramePhase phase, const std::uint64_t start,
                            const std::uint64_t nanoseconds) {
    if (!m_enabled) return;
    m_frame[static_cast<std::size_t>(phase)] += nanoseconds;
    if (!m_trace) return;
    TraceEvent(fmt::format(R"({{"ph":"X","pid":1,"tid":1,"name":"{}","ts":{},"dur":{}}})",
                           kPhaseNames[static_cast<std::size_t>(phase)], Micros(start),
                           Micros(nanoseconds)));
}

void FrameProfiler::Note(const std::string_view note) {
    if (!m_enabled) return;
    if (!m_notes.empty()) m_notes += ',';
    m_notes += note;
    if (!m_trace) return;
    std::string event = R"({"ph":"i","s":"t","pid":1,"tid":1,"name":)";
    AppendJsonString(event, note);
    event += fmt::format(R"(,"ts":{}}})", Micros(SDL_GetTicksNS()));
    TraceEvent(event);
}

void FrameProfiler::Counter(const char* name, const double value) {
    if (!m_enabled || !name) return;
    for (auto& counter : m_counters)
        if (std::strcmp(counter.name, name) == 0) {
            counter.value = value;
            return;
        }
    m_counters.push_back({name, value});
}

ScopedFramePhase::ScopedFramePhase(const FramePhase phase) : m_phase(phase) {
    if (FrameProfiler::Instance().Enabled()) m_start = SDL_GetTicksNS();
}

ScopedFramePhase::~ScopedFramePhase() {
    if (m_start != 0)
        FrameProfiler::Instance().AddSpan(m_phase, m_start, SDL_GetTicksNS() - m_start);
}

}  // namespace px::diag
