#include "Engine/Script/JavaScriptHostInternal.h"

// Script debugging: breakpoints, pausing, stepping and watches.

namespace px::script {

std::string JavaScriptHost::Impl::DebugValue(JSValueConst value) const {
    if (JS_IsUndefined(value)) return "undefined";
    if (JS_IsNull(value)) return "null";
    if (JS_IsBool(value)) return JS_ToBool(context, value) ? "true" : "false";
    if (JS_IsNumber(value) || JS_IsString(value)) {
        auto text = String(value).value_or(std::string{});
        constexpr std::size_t limit = 160;
        const bool truncated = text.size() > limit;
        if (text.size() > limit) text.resize(limit);
        return text + (truncated ? "…" : "");
    }
    if (JS_IsFunction(context, value)) return "<function>";
    if (JS_IsArray(value)) return "<array>";
    if (JS_IsObject(value)) return "<object>";
    return "<value>";
}

bool JavaScriptHost::Impl::BreakpointMatches(const std::string& source,
                                             const int line) const {
    return std::ranges::any_of(
        debugBreakpoints, [&](const auto& configured) {
            const auto& [configuredSource, lines] = configured;
            const bool sourceMatches =
                configuredSource.empty() || source == configuredSource ||
                (source.size() > configuredSource.size() &&
                 source.ends_with(configuredSource));
            return sourceMatches && lines.contains(line);
        });
}

bool JavaScriptHost::Impl::ShouldPauseAt(const std::string& source,
                                         const int line, std::string& reason) {
    const bool breakpoint = BreakpointMatches(source, line);
    if (!breakpoint && !debugPauseRequested && !debugStepRequested)
        return false;
    reason = breakpoint ? "breakpoint"
                        : debugStepRequested ? "step" : "pause";
    debugPauseRequested = false;
    debugStepRequested = false;
    return true;
}

void JavaScriptHost::Impl::CaptureDebugPoint(const std::string& source,
                                             const int line,
                                             JSValueConst locals,
                                             std::string function,
                                             std::string reason) {
    debug = {};
    debug.paused = true;
    debug.reason = std::move(reason);
    JS_FreeValue(context, debugLocals);
    debugLocals = JS_IsObject(locals) ? JS_DupValue(context, locals)
                                      : JS_NewObject(context);

    DebugFrame frame;
    frame.source = source;
    frame.function = function.empty() ? "<anonymous>" : std::move(function);
    frame.line = line;
    JSPropertyEnum* properties = nullptr;
    std::uint32_t count = 0;
    if (JS_GetOwnPropertyNames(context, &properties, &count, debugLocals,
                               JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) >= 0) {
        count = std::min<std::uint32_t>(count, 128);
        for (std::uint32_t index = 0; index < count; ++index) {
            const char* name =
                JS_AtomToCString(context, properties[index].atom);
            if (!name) continue;
            JSValue value =
                JS_GetProperty(context, debugLocals, properties[index].atom);
            frame.locals.push_back({name, DebugValue(value)});
            JS_FreeValue(context, value);
            JS_FreeCString(context, name);
        }
        js_free(context, properties);
    }
    debug.frames.push_back(std::move(frame));
}

std::vector<DebugBreakpoint> JavaScriptHost::SetDebugBreakpoints(
    std::vector<DebugBreakpoint> breakpoints) {
    m_impl->debugBreakpoints.clear();
    std::vector<DebugBreakpoint> accepted;
    for (auto& breakpoint : breakpoints) {
        breakpoint.source = NormalizeDebugSource(std::move(breakpoint.source));
        if (breakpoint.line <= 0) continue;
        if (m_impl->debugBreakpoints[breakpoint.source]
                .insert(breakpoint.line)
                .second)
            accepted.push_back(std::move(breakpoint));
    }
    for (const auto& realm : m_impl->extensionRealms)
        (void)realm->SetDebugBreakpoints(accepted);
    return accepted;
}

bool JavaScriptHost::DebugPause() {
    bool armed = false;
    if (!m_impl->debug.paused) {
        m_impl->debugPauseRequested = true;
        armed = true;
    }
    for (const auto& realm : m_impl->extensionRealms)
        armed = realm->DebugPause() || armed;
    return armed;
}

bool JavaScriptHost::DebugContinue() {
    if (!m_impl->debug.paused) {
        for (const auto& realm : m_impl->extensionRealms)
            if (realm->CaptureDebugState().paused)
                return realm->DebugContinue();
        return false;
    }
    m_impl->debugPauseRequested = false;
    m_impl->debugStepRequested = false;
    m_impl->debug = {};
    JS_FreeValue(m_impl->context, m_impl->debugLocals);
    m_impl->debugLocals = JS_UNDEFINED;
    for (auto& pending : m_impl->pendingCommands)
        if (pending.wait.kind == "debug") pending.wait.kind = "debug-resume";
    for (auto& pending : m_impl->pendingActions)
        if (pending.wait.kind == "debug") pending.wait.kind = "debug-resume";
    return true;
}

bool JavaScriptHost::DebugStep() {
    if (!m_impl->debug.paused) {
        for (const auto& realm : m_impl->extensionRealms)
            if (realm->CaptureDebugState().paused)
                return realm->DebugStep();
        return false;
    }
    m_impl->debugPauseRequested = false;
    m_impl->debugStepRequested = true;
    m_impl->debug = {};
    JS_FreeValue(m_impl->context, m_impl->debugLocals);
    m_impl->debugLocals = JS_UNDEFINED;
    for (auto& pending : m_impl->pendingCommands)
        if (pending.wait.kind == "debug") pending.wait.kind = "debug-resume";
    for (auto& pending : m_impl->pendingActions)
        if (pending.wait.kind == "debug") pending.wait.kind = "debug-resume";
    return true;
}

std::optional<DebugVariable> JavaScriptHost::EvaluateDebugWatch(
    const std::string_view expression) const {
    if (!m_impl->debug.paused || JS_IsUndefined(m_impl->debugLocals)) {
        for (const auto& realm : m_impl->extensionRealms)
            if (auto result = realm->EvaluateDebugWatch(expression)) return result;
        return std::nullopt;
    }
    if (expression.empty()) return std::nullopt;

    std::vector<std::string> path;
    std::size_t start = 0;
    while (start < expression.size()) {
        const std::size_t end = expression.find('.', start);
        const std::string part(expression.substr(
            start, end == std::string_view::npos ? expression.size() - start
                                                  : end - start));
        if (part.empty() ||
            !(std::isalpha(static_cast<unsigned char>(part.front())) ||
              part.front() == '_') ||
            !std::ranges::all_of(
                part.substr(1), [](const unsigned char character) {
                    return std::isalnum(character) || character == '_';
                }))
            return std::nullopt;
        path.push_back(part);
        if (end == std::string_view::npos) break;
        start = end + 1;
    }

    JSValue current = JS_DupValue(m_impl->context, m_impl->debugLocals);
    for (const auto& part : path) {
        if (!JS_IsObject(current)) {
            JS_FreeValue(m_impl->context, current);
            return std::nullopt;
        }
        const JSAtom atom = JS_NewAtomLen(m_impl->context, part.data(), part.size());
        JSPropertyDescriptor descriptor{};
        const int present = JS_GetOwnProperty(
            m_impl->context, &descriptor, current, atom);
        JS_FreeAtom(m_impl->context, atom);
        if (present <= 0) {
            if (present < 0) {
                JSValue exception = JS_GetException(m_impl->context);
                JS_FreeValue(m_impl->context, exception);
            }
            JS_FreeValue(m_impl->context, current);
            return std::nullopt;
        }
        const bool accessor = !JS_IsUndefined(descriptor.getter) ||
                              !JS_IsUndefined(descriptor.setter);
        JSValue next = descriptor.value;
        JS_FreeValue(m_impl->context, descriptor.getter);
        JS_FreeValue(m_impl->context, descriptor.setter);
        JS_FreeValue(m_impl->context, current);
        if (accessor || JS_IsException(next)) {
            JS_FreeValue(m_impl->context, next);
            return std::nullopt;
        }
        current = next;
    }
    DebugVariable value{std::string(expression), m_impl->DebugValue(current)};
    JS_FreeValue(m_impl->context, current);
    return value;
}

const DebugSnapshot& JavaScriptHost::CaptureDebugState() const {
    for (const auto& realm : m_impl->extensionRealms)
        if (realm->CaptureDebugState().paused) return realm->CaptureDebugState();
    return m_impl->debug;
}

}  // namespace px::script
