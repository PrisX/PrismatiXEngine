#include "Engine/Script/JavaScriptHostInternal.h"

// Line filters (Engine.FilterLines, ctx.text.filterLines): each Story line
// goes through them before the message shows it and the backlog keeps it.
// A filter runs synchronously with no engine access, so the same line and
// extension state give the same text again after a load, a rollback or a
// language switch.

namespace px::script {

namespace {

// A filter's answer is at most this long (UTF-8 bytes).
constexpr std::size_t kMaxFilteredLine = 16 * 1024;

}  // namespace

JSValue ScriptHost::Impl::FilterLines(JSContext* context, JSValueConst, const int count,
                                      JSValueConst* values) {
    auto* self = From(context);
    if (self->insidePersistentCallback)
        return JS_ThrowTypeError(context, "registrations are forbidden inside a persistent callback");
    if (!self->HasCapability("runtime")) return self->PermissionDenied("runtime", "Engine.FilterLines");
    if (count != 1 || !(JS_IsFunction(context, values[0]) || JS_IsNull(values[0])))
        return JS_ThrowTypeError(context, "Engine.FilterLines requires a function (or null to remove it)");
    JS_FreeValue(context, self->lineFilter);
    self->lineFilter = JS_IsNull(values[0]) ? JS_UNDEFINED : JS_DupValue(context, values[0]);
    self->lineFilterReported = false;
    return JS_UNDEFINED;
}

std::string ScriptHost::Impl::ApplyLineFilter(std::string text, const vn::LineFilterInput& line) {
    if (!JS_IsFunction(context, lineFilter)) return text;
    const auto report = [this](const std::string& why) {
        if (lineFilterReported) return;
        lineFilterReported = true;
        Console(ConsoleLevel::Error,
                "PXJS7120 the line filter of '" + (extensionId.empty() ? std::string("<script>") : extensionId) +
                    "' " + why + "; lines are shown unfiltered where it fails",
                {});
    };
    const auto string = [this](const std::string_view value) {
        return JS_NewStringLen(context, value.data(), value.size());
    };
    JSValue argument = JS_NewObject(context);
    JS_SetPropertyStr(context, argument, "text", string(text));
    JS_SetPropertyStr(context, argument, "character", string(line.character));
    JS_SetPropertyStr(context, argument, "textId", string(line.textId));
    JS_SetPropertyStr(context, argument, "locale", string(line.locale));
    JS_SetPropertyStr(context, argument, "kind", string(line.kind.empty() ? std::string_view("line") : line.kind));
    JSValue result = JS_UNDEFINED;
    {
        EntryScope entry(*this);
        StateCallbackScope scope(*this);
        BeginExecution();
        result = JS_Call(context, lineFilter, JS_UNDEFINED, 1, &argument);
        EndExecution();
    }
    JS_FreeValue(context, argument);
    if (JS_IsException(result)) {
        report("threw: " + Exception());
        return text;
    }
    std::optional<std::string> filtered;
    if (JS_IsString(result)) filtered = String(result);
    const bool unchanged = JS_IsUndefined(result);
    const bool promise = JS_IsPromise(result);
    JS_FreeValue(context, result);
    if (unchanged) return text;
    if (promise) {
        report("returned a promise; a line filter must answer at once");
        return text;
    }
    if (!filtered) {
        report("returned something other than a string");
        return text;
    }
    if (filtered->size() > kMaxFilteredLine) {
        report("returned a line longer than 16 KiB");
        return text;
    }
    return std::move(*filtered);
}

std::string ScriptHost::FilterLine(const vn::LineFilterInput& line) {
    std::string text(line.text);
    text = m_impl->ApplyLineFilter(std::move(text), line);
    for (const auto& realm : m_impl->extensionRealms) {
        vn::LineFilterInput next = line;
        next.text = text;
        text = realm->m_impl->ApplyLineFilter(std::string(text), next);
    }
    return text;
}

bool ScriptHost::HasLineFilter() const {
    if (JS_IsFunction(m_impl->context, m_impl->lineFilter)) return true;
    for (const auto& realm : m_impl->extensionRealms)
        if (realm->HasLineFilter()) return true;
    return false;
}

}  // namespace px::script
