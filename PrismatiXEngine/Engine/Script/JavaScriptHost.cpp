#include "Engine/Script/JavaScriptHost.h"
#include "Engine/Script/JavaScriptHostInternal.h"

// The QuickJS runtime and context of a JavaScriptHost, module loading, value
// conversion and running scripts.

namespace px::script {

namespace {

constexpr std::size_t kJavaScriptMemoryLimit = 64U * 1024U * 1024U;
constexpr std::size_t kJavaScriptStackLimit = 1024U * 1024U;

std::vector<std::string> PathSegments(const std::string_view path) {
    std::vector<std::string> result;
    std::size_t start = 0;
    while (start < path.size()) {
        const auto separator = path.find('/', start);
        const auto end = separator == std::string_view::npos ? path.size() : separator;
        result.emplace_back(path.substr(start, end - start));
        if (separator == std::string_view::npos) break;
        start = separator + 1;
    }
    return result;
}

std::optional<std::string> ResolveExtensionImport(
    const std::string_view packageRoot, const std::string_view baseModule,
    const std::string_view specifier) {
    if (!(specifier.starts_with("./") || specifier.starts_with("../")) ||
        specifier.find('\0') != std::string_view::npos ||
        specifier.find('\\') != std::string_view::npos ||
        specifier.find(':') != std::string_view::npos ||
        specifier.ends_with('/')) {
        return std::nullopt;
    }

    auto segments = PathSegments(baseModule);
    if (segments.empty()) return std::nullopt;
    segments.pop_back();
    const std::size_t rootDepth = packageRoot.empty()
                                      ? 0
                                      : PathSegments(packageRoot).size();
    if (segments.size() < rootDepth) return std::nullopt;

    for (const auto& segment : PathSegments(specifier)) {
        if (segment.empty() || segment == ".") continue;
        if (segment == "..") {
            if (segments.size() <= rootDepth) return std::nullopt;
            segments.pop_back();
            continue;
        }
        segments.push_back(segment);
    }
    if (segments.empty()) return std::nullopt;
    std::string resolved;
    for (const auto& segment : segments) {
        if (!resolved.empty()) resolved.push_back('/');
        resolved.append(segment);
    }
    const auto normalized = io::VFS::NormalizeVirtualPath(resolved);
    if (!normalized || !normalized->ends_with(".js")) return std::nullopt;
    if (!packageRoot.empty() && *normalized != packageRoot &&
        !normalized->starts_with(std::string(packageRoot) + "/")) {
        return std::nullopt;
    }
    return normalized;
}

}  // namespace

JavaScriptHost::Impl::Impl(JavaScriptHost& owner, ScriptServices services)
    : host(owner), services(std::move(services)) {
    runtime = JS_NewRuntime();
    if (!runtime) return;
    JS_SetMemoryLimit(runtime, kJavaScriptMemoryLimit);
    JS_SetMaxStackSize(runtime, kJavaScriptStackLimit);
    JS_SetInterruptHandler(runtime, &Interrupt, this);
    JS_SetModuleLoaderFunc(runtime, &NormalizeModule, &LoadModule, this);
    context = JS_NewContext(runtime);
    if (!context) return;
    JS_SetContextOpaque(context, this);
    BindEngine();
}

JavaScriptHost::Impl::~Impl() {
    if (context) {
        for (auto& pending : pendingCommands) FreeContinuation(pending);
        for (auto& pending : pendingActions) FreeContinuation(pending);
        DiscardCreatedPromiseWait();
        JS_FreeValue(context, debugLocals);
        for (auto& [_, callback] : commands) JS_FreeValue(context, callback);
        for (auto& [_, callback] : actions) JS_FreeValue(context, callback);
        for (auto& [_, listeners] : events)
            for (auto& listener : listeners)
                JS_FreeValue(context, listener.callback);
        for (auto& [pending, _] : retiredCommands) FreeContinuation(pending);
        for (auto& [pending, _] : retiredActions) FreeContinuation(pending);
        JS_FreeValue(context, cancellationError);
        JS_FreeValue(context, createCancellation);
        JS_FreeValue(context, makeAbortError);
        for (auto& [_, provider] : stateProviders) {
            JS_FreeValue(context, provider.capture);
            JS_FreeValue(context, provider.restore);
            JS_FreeValue(context, provider.migrate);
        }
        if (ownsRegistrations) {
            for (const auto& source : loadedActionSources)
                (void)ui::ActionCatalog::Global().RemoveSource(
                    ui::ActionOrigin::ScriptExtension, source);
            for (const auto& source : loadedCommandSources)
                (void)Commands().RemoveSource(source);
        }
        JS_FreeContext(context);
    }
    if (runtime) JS_FreeRuntime(runtime);
}

char* JavaScriptHost::Impl::NormalizeModule(JSContext* context,
                                            const char* baseName,
                                            const char* moduleName,
                                            void* opaque) {
    auto* self = static_cast<Impl*>(opaque);
    if (!self || !self->isExtensionRealm || !baseName || !moduleName) {
        JS_ThrowReferenceError(context,
                               "module imports are only available to isolated extensions");
        return nullptr;
    }
    const auto resolved = ResolveExtensionImport(
        self->moduleRoot, baseName, moduleName);
    if (!resolved || !self->moduleSources.contains(*resolved)) {
        JS_ThrowReferenceError(
            context,
            "extension import '%s' is outside its package or not declared in modules",
            moduleName);
        return nullptr;
    }
    return js_strdup(context, resolved->c_str());
}

JSModuleDef* JavaScriptHost::Impl::LoadModule(JSContext* context,
                                              const char* moduleName,
                                              void* opaque) {
    auto* self = static_cast<Impl*>(opaque);
    if (!self || !moduleName) {
        JS_ThrowReferenceError(context, "invalid extension module request");
        return nullptr;
    }
    const auto source = self->moduleSources.find(moduleName);
    if (source == self->moduleSources.end()) {
        JS_ThrowReferenceError(context,
                               "extension module '%s' is not declared",
                               moduleName);
        return nullptr;
    }
    JSValue compiled = JS_Eval(
        context, source->second.data(), source->second.size(), moduleName,
        JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    if (JS_IsException(compiled)) return nullptr;
    auto* module = static_cast<JSModuleDef*>(JS_VALUE_GET_PTR(compiled));
    JS_FreeValue(context, compiled);
    return module;
}

std::optional<std::string> JavaScriptHost::Impl::String(
    JSValueConst value) const {
    std::size_t size = 0;
    const char* text = JS_ToCStringLen(context, &size, value);
    if (!text) return std::nullopt;
    std::string result(text, size);
    JS_FreeCString(context, text);
    return result;
}

std::string JavaScriptHost::Impl::Exception() {
    JSValue exception = JS_GetException(context);
    std::string message = String(exception).value_or("JavaScript exception");
    JSValue stack = JS_GetPropertyStr(context, exception, "stack");
    if (!JS_IsUndefined(stack)) {
        if (const auto trace = String(stack); trace && *trace != message)
            message.append("\n").append(*trace);
    }
    JS_FreeValue(context, stack);
    JS_FreeValue(context, exception);
    return message;
}

void JavaScriptHost::Impl::Console(const ConsoleLevel level,
                                   std::string message, std::string source,
                                   const int line) const {
    if (message.size() > 4096) {
        message.resize(4096);
        message.append("…");
    }
    ConsoleMessage output{level, std::move(message), std::move(source), line};
    if (services.console) services.console(output);
    if (level == ConsoleLevel::Warning) PX_LOG_WARN("[javascript] {}", output.text);
    else if (level == ConsoleLevel::Error) PX_LOG_ERROR("[javascript] {}", output.text);
    else PX_LOG_INFO("[javascript] {}", output.text);
}

std::pair<std::string, int> JavaScriptHost::Impl::CurrentLocation() {
    JSValue error = JS_NewError(context);
    JSValue stackValue = JS_GetPropertyStr(context, error, "stack");
    const auto stack = String(stackValue);
    JS_FreeValue(context, stackValue);
    JS_FreeValue(context, error);
    if (!stack) return {};

    std::size_t offset = 0;
    while (offset < stack->size()) {
        const std::size_t end = stack->find('\n', offset);
        const std::string_view frame(
            stack->data() + offset,
            (end == std::string::npos ? stack->size() : end) - offset);
        offset = end == std::string::npos ? stack->size() : end + 1;
        if (frame.find("native") != std::string_view::npos ||
            frame.find("<prismatix-sandbox>") != std::string_view::npos)
            continue;

        std::size_t locationStart = frame.rfind('(');
        std::size_t locationEnd = frame.rfind(')');
        if (locationStart == std::string_view::npos ||
            locationEnd == std::string_view::npos ||
            locationStart >= locationEnd) {
            locationStart = frame.find("at ");
            if (locationStart == std::string_view::npos) continue;
            locationStart += 2;
            locationEnd = frame.size();
        } else {
            ++locationStart;
        }
        const auto location =
            frame.substr(locationStart, locationEnd - locationStart);
        const std::size_t columnSeparator = location.rfind(':');
        if (columnSeparator == std::string_view::npos) continue;
        const std::size_t lineSeparator =
            location.rfind(':', columnSeparator - 1);
        if (lineSeparator == std::string_view::npos) continue;
        int line = 0;
        const auto encodedLine = location.substr(
            lineSeparator + 1, columnSeparator - lineSeparator - 1);
        const auto parsed = std::from_chars(
            encodedLine.data(), encodedLine.data() + encodedLine.size(), line);
        if (parsed.ec != std::errc{} || line <= 0) continue;
        std::string source(location.substr(0, lineSeparator));
        if (source.empty() || source.front() == '<') continue;
        return {NormalizeDebugSource(std::move(source)), line};
    }
    return {};
}

JSValue JavaScriptHost::Impl::PermissionDenied(
    const std::string_view capability, const std::string_view operation) const {
    JSValue error = JS_NewError(context);
    JS_SetPropertyStr(context, error, "name",
                      JS_NewString(context, "PermissionError"));
    JS_SetPropertyStr(context, error, "code",
                      JS_NewString(context, "PXJS7101"));
    JS_SetPropertyStr(context, error, "capability",
                      JS_NewStringLen(context, capability.data(), capability.size()));
    JS_SetPropertyStr(context, error, "operation",
                      JS_NewStringLen(context, operation.data(), operation.size()));
    JS_SetPropertyStr(context, error, "extensionId",
                      JS_NewString(context, extensionId.c_str()));
    JS_SetPropertyStr(
        context, error, "message",
        JS_NewString(context,
            ("Extension '" + extensionId + "' lacks capability '" +
             std::string(capability) + "' for " + std::string(operation)).c_str()));
    return JS_Throw(context, error);
}

JSValue JavaScriptHost::Impl::SettledPromise(const bool rejected,
                                             JSValueConst value) {
    JSValue resolving[2] = {JS_UNDEFINED, JS_UNDEFINED};
    JSValue promise = JS_NewPromiseCapability(context, resolving);
    if (JS_IsException(promise)) return promise;
    JSValue argument = JS_DupValue(context, value);
    JSValue result = JS_Call(context, resolving[rejected ? 1 : 0],
                             JS_UNDEFINED, 1, &argument);
    JS_FreeValue(context, argument);
    JS_FreeValue(context, result);
    JS_FreeValue(context, resolving[0]);
    JS_FreeValue(context, resolving[1]);
    return promise;
}

JSValue JavaScriptHost::Impl::Log(JSContext* context, JSValueConst,
                                  const int count, JSValueConst* values) {
    auto* self = From(context);
    std::string text;
    for (int index = 0; index < count; ++index) {
        if (index) text.push_back(' ');
        text.append(self->String(values[index]).value_or("<unprintable>"));
    }
    auto [source, line] = self->CurrentLocation();
    self->Console(ConsoleLevel::Info, std::move(text), std::move(source), line);
    return JS_UNDEFINED;
}

JSValue JavaScriptHost::Impl::Warn(JSContext* context, JSValueConst,
                                   const int count, JSValueConst* values) {
    auto* self = From(context);
    std::string text;
    for (int index = 0; index < count; ++index) {
        if (index) text.push_back(' ');
        text.append(self->String(values[index]).value_or("<unprintable>"));
    }
    auto [source, line] = self->CurrentLocation();
    self->Console(ConsoleLevel::Warning, std::move(text), std::move(source), line);
    return JS_UNDEFINED;
}

JSValue JavaScriptHost::Impl::ErrorLog(JSContext* context, JSValueConst,
                                       const int count, JSValueConst* values) {
    auto* self = From(context);
    std::string text;
    for (int index = 0; index < count; ++index) {
        if (index) text.push_back(' ');
        text.append(self->String(values[index]).value_or("<unprintable>"));
    }
    auto [source, line] = self->CurrentLocation();
    self->Console(ConsoleLevel::Error, std::move(text), std::move(source), line);
    return JS_UNDEFINED;
}

bool JavaScriptHost::Impl::StringArgument(const int count, JSValueConst* values,
                                          const int index,
                                          std::string& result) const {
    if (index >= count || !JS_IsString(values[index])) return false;
    const auto converted = String(values[index]);
    if (!converted) return false;
    result = *converted;
    return true;
}

bool JavaScriptHost::Impl::NumberArgument(const int count, JSValueConst* values,
                                          const int index,
                                          double& result) const {
    return index < count && JS_IsNumber(values[index]) &&
           JS_ToFloat64(context, &result, values[index]) == 0 &&
           std::isfinite(result);
}

bool JavaScriptHost::Impl::BoolArgument(const int count, JSValueConst* values,
                                        const int index, bool& result) const {
    if (index >= count || !JS_IsBool(values[index])) return false;
    const int converted = JS_ToBool(context, values[index]);
    if (converted < 0) return false;
    result = converted != 0;
    return true;
}

std::optional<Variant> JavaScriptHost::Impl::FromJavaScript(
    JSValueConst value, const int depth) const {
    if (depth > 32) return std::nullopt;
    if (JS_IsNull(value) || JS_IsUndefined(value)) return Variant{};
    if (JS_IsBool(value)) {
        const int converted = JS_ToBool(context, value);
        return converted < 0 ? std::nullopt
                             : std::optional<Variant>(Variant(converted != 0));
    }
    if (JS_IsNumber(value)) {
        double number = 0.0;
        if (JS_ToFloat64(context, &number, value) < 0 || !std::isfinite(number))
            return std::nullopt;
        if (std::trunc(number) == number &&
            number >= static_cast<double>(std::numeric_limits<std::int64_t>::min()) &&
            number <= static_cast<double>(std::numeric_limits<std::int64_t>::max()))
            return Variant(static_cast<std::int64_t>(number));
        return Variant(number);
    }
    if (JS_IsString(value)) {
        const auto text = String(value);
        return text ? std::optional<Variant>(Variant(*text)) : std::nullopt;
    }
    if (JS_IsArray(value)) {
        JSValue lengthValue = JS_GetPropertyStr(context, value, "length");
        std::uint32_t length = 0;
        const bool validLength = JS_ToUint32(context, &length, lengthValue) == 0 &&
                                 length <= 1'000'000;
        JS_FreeValue(context, lengthValue);
        if (!validLength) return std::nullopt;
        VariantArray array;
        array.reserve(length);
        for (std::uint32_t index = 0; index < length; ++index) {
            JSValue item = JS_GetPropertyUint32(context, value, index);
            auto converted = FromJavaScript(item, depth + 1);
            JS_FreeValue(context, item);
            if (!converted) return std::nullopt;
            array.push_back(std::move(*converted));
        }
        return Variant(std::move(array));
    }
    if (JS_IsObject(value)) {
        JSPropertyEnum* properties = nullptr;
        std::uint32_t count = 0;
        if (JS_GetOwnPropertyNames(context, &properties, &count, value,
                                   JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) < 0 ||
            count > 1'000'000) {
            if (properties) js_free(context, properties);
            return std::nullopt;
        }
        VariantObject object;
        bool valid = true;
        for (std::uint32_t index = 0; index < count; ++index) {
            const char* key = JS_AtomToCString(context, properties[index].atom);
            if (!key) {
                valid = false;
                break;
            }
            JSValue item = JS_GetProperty(context, value, properties[index].atom);
            auto converted = FromJavaScript(item, depth + 1);
            JS_FreeValue(context, item);
            if (converted) object.emplace(key, std::move(*converted));
            else valid = false;
            JS_FreeCString(context, key);
            if (!valid) break;
        }
        js_free(context, properties);
        if (!valid) return std::nullopt;
        return Variant(std::move(object));
    }
    return std::nullopt;
}

std::optional<double> JavaScriptHost::Impl::NumberProperty(
    JSValueConst object, const char* name) const {
    JSValue value = JS_GetPropertyStr(context, object, name);
    if (JS_IsUndefined(value) || JS_IsNull(value)) {
        JS_FreeValue(context, value);
        return std::nullopt;
    }
    double result = 0.0;
    const bool valid = JS_IsNumber(value) &&
                       JS_ToFloat64(context, &result, value) == 0 &&
                       std::isfinite(result);
    JS_FreeValue(context, value);
    return valid ? std::optional<double>(result) : std::nullopt;
}

std::optional<std::string> JavaScriptHost::Impl::StringProperty(
    JSValueConst object, const char* name) const {
    JSValue value = JS_GetPropertyStr(context, object, name);
    if (JS_IsUndefined(value) || JS_IsNull(value)) {
        JS_FreeValue(context, value);
        return std::nullopt;
    }
    const auto result = JS_IsString(value) ? String(value) : std::nullopt;
    JS_FreeValue(context, value);
    return result;
}

bool JavaScriptHost::Impl::DrainJobs() {
    int jobs = 0;
    while (JS_IsJobPending(runtime) && jobs++ < 64) {
        JSContext* jobContext = nullptr;
        BeginExecution();
        const int result = JS_ExecutePendingJob(runtime, &jobContext);
        EndExecution();
        if (result < 0) return false;
    }
    return true;
}

std::string JavaScriptHost::Impl::ValueText(JSValueConst value) const {
    std::string message = String(value).value_or("JavaScript value");
    if (JS_IsObject(value)) {
        JSValue stack = JS_GetPropertyStr(context, value, "stack");
        if (!JS_IsUndefined(stack)) {
            if (const auto trace = String(stack); trace && *trace != message)
                message.append("\n").append(*trace);
        }
        JS_FreeValue(context, stack);
    }
    return message;
}

JSValue JavaScriptHost::Impl::ToJavaScript(const Variant& value,
                                           const int depth) {
    if (depth > 32) return JS_ThrowRangeError(context, "Variant nesting exceeds 32 levels");
    switch (value.Type()) {
        case VariantType::Null: return JS_NULL;
        case VariantType::Bool: return JS_NewBool(context, *value.TryGet<bool>());
        case VariantType::Integer: return JS_NewInt64(context, *value.TryGet<std::int64_t>());
        case VariantType::Number: return JS_NewFloat64(context, *value.TryGet<double>());
        case VariantType::String: return JS_NewString(context, value.TryGet<std::string>()->c_str());
        case VariantType::Uuid: return JS_NewString(context, value.TryGet<Uuid>()->ToString().c_str());
        case VariantType::TokenRef: return JS_NewString(context, value.TryGet<TokenRefValue>()->name.c_str());
        case VariantType::ResourceRef: {
            const auto& reference = *value.TryGet<ResourceRefValue>();
            JSValue object = JS_NewObject(context);
            JS_SetPropertyStr(context, object, "id", JS_NewString(context, reference.id.ToString().c_str()));
            JS_SetPropertyStr(context, object, "path", JS_NewString(context, reference.lastKnownPath.c_str()));
            return object;
        }
        case VariantType::Array: {
            JSValue array = JS_NewArray(context);
            std::uint32_t index = 0;
            for (const auto& item : *value.AsArray())
                JS_SetPropertyUint32(context, array, index++, ToJavaScript(item, depth + 1));
            return array;
        }
        case VariantType::Object: {
            JSValue object = JS_NewObject(context);
            for (const auto& [name, item] : *value.AsObject())
                JS_SetPropertyStr(context, object, name.c_str(), ToJavaScript(item, depth + 1));
            return object;
        }
        case VariantType::Vec2: {
            const auto vector = *value.TryGet<Vec2>();
            JSValue object = JS_NewObject(context);
            JS_SetPropertyStr(context, object, "x", JS_NewFloat64(context, vector.x));
            JS_SetPropertyStr(context, object, "y", JS_NewFloat64(context, vector.y));
            return object;
        }
        case VariantType::Rect: {
            const auto rectangle = *value.TryGet<Rect>();
            JSValue object = JS_NewObject(context);
            JS_SetPropertyStr(context, object, "x", JS_NewFloat64(context, rectangle.x));
            JS_SetPropertyStr(context, object, "y", JS_NewFloat64(context, rectangle.y));
            JS_SetPropertyStr(context, object, "w", JS_NewFloat64(context, rectangle.w));
            JS_SetPropertyStr(context, object, "h", JS_NewFloat64(context, rectangle.h));
            return object;
        }
        case VariantType::Color: {
            const auto color = *value.TryGet<Color>();
            JSValue object = JS_NewObject(context);
            JS_SetPropertyStr(context, object, "r", JS_NewInt32(context, color.r));
            JS_SetPropertyStr(context, object, "g", JS_NewInt32(context, color.g));
            JS_SetPropertyStr(context, object, "b", JS_NewInt32(context, color.b));
            JS_SetPropertyStr(context, object, "a", JS_NewInt32(context, color.a));
            return object;
        }
    }
    return JS_UNDEFINED;
}

JavaScriptHost::JavaScriptHost(const ScriptServices& services)
    : m_impl(std::make_unique<Impl>(*this, services)) {
    if (!m_impl->Ready()) {
        diag::Emit(ScriptDiagnostic("PXJS7000", "JavaScript runtime could not initialize"));
    }
}

JavaScriptHost::~JavaScriptHost() {
    // Handlers still running end with "shutdown": their abort listeners and
    // finally blocks run while the realm and its services still exist.
    if (m_impl && m_impl->Ready()) CancelPending(CancellationReason::Shutdown);
}

bool JavaScriptHost::RunString(const std::string& source,
                               const std::string& sourceName) {
    if (!m_impl->Ready()) return false;
    Impl::EntryScope entry(*m_impl);
    m_impl->BeginExecution();
    JSValue result = JS_Eval(m_impl->context, source.data(), source.size(),
                             sourceName.c_str(), JS_EVAL_TYPE_GLOBAL);
    m_impl->EndExecution();
    if (JS_IsException(result)) {
        m_impl->Error(sourceName, m_impl->Exception());
        JS_FreeValue(m_impl->context, result);
        return false;
    }
    JS_FreeValue(m_impl->context, result);
    return true;
}

bool JavaScriptHost::RunFile(const std::string& vfsPath) {
    if (!m_impl->services.vfs) return false;
    const auto source = m_impl->services.vfs->ReadText(vfsPath);
    if (!source) {
        m_impl->Error(vfsPath, "JavaScript source was not found");
        return false;
    }
    return RunString(*source, vfsPath);
}

bool JavaScriptHost::RunModuleFile(const std::string& vfsPath) {
    if (!m_impl->Ready()) return false;
    const auto source = m_impl->moduleSources.find(vfsPath);
    if (source == m_impl->moduleSources.end()) {
        m_impl->Error(vfsPath, "JavaScript module was not declared by its extension");
        return false;
    }
    Impl::EntryScope entry(*m_impl);
    m_impl->BeginExecution();
    JSValue result = JS_Eval(m_impl->context, source->second.data(),
                             source->second.size(), vfsPath.c_str(),
                             JS_EVAL_TYPE_MODULE);
    m_impl->EndExecution();
    if (JS_IsException(result)) {
        m_impl->Error(vfsPath, m_impl->Exception());
        JS_FreeValue(m_impl->context, result);
        return false;
    }

    int jobs = 0;
    while (JS_IsJobPending(m_impl->runtime) && jobs++ < 64) {
        JSContext* jobContext = nullptr;
        m_impl->BeginExecution();
        const int executed = JS_ExecutePendingJob(m_impl->runtime, &jobContext);
        m_impl->EndExecution();
        if (executed < 0) {
            m_impl->Error(vfsPath, m_impl->Exception());
            JS_FreeValue(m_impl->context, result);
            return false;
        }
    }
    if (JS_IsJobPending(m_impl->runtime)) {
        m_impl->Error(vfsPath,
                      "extension module exceeded the pending-job budget during initialization");
        JS_FreeValue(m_impl->context, result);
        return false;
    }
    if (JS_IsPromise(result) &&
        JS_PromiseState(m_impl->context, result) != JS_PROMISE_FULFILLED) {
        const auto details = JS_PromiseState(m_impl->context, result) ==
                                     JS_PROMISE_REJECTED
                                 ? m_impl->PromiseFailure(result)
                                 : std::string("extension module initialization did not settle");
        m_impl->Error(vfsPath, details);
        JS_FreeValue(m_impl->context, result);
        return false;
    }
    JS_FreeValue(m_impl->context, result);
    return true;
}

void JavaScriptHost::RenderRetained(const RenderPhase phase) {
    if (!m_impl->services.renderer) return;
    const std::string_view route = m_impl->services.routes
                                       ? m_impl->services.routes->CurrentRoute()
                                       : std::string_view{};
    const std::string_view modal =
        m_impl->services.routes
            ? m_impl->services.routes->CurrentModalRoute()
            : std::string_view{};
    m_impl->renderTree.Render(*m_impl->services.renderer, phase, route, modal);
    m_impl->raw.Render(phase, route, modal);
    for (const auto& realm : m_impl->extensionRealms)
        realm->RenderRetained(phase);
}

}  // namespace px::script
