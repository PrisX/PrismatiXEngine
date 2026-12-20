#include "Engine/Script/JavaScriptHostInternal.h"
#include "Engine/Script/ScriptNet.h"

#include <nlohmann/json.hpp>

// The engine operations scripts call (ctx.*) and their journal.

namespace px::script {

namespace {

// ReadResourceBytes refuses larger files.
constexpr std::size_t kResourceBytesLimit = 64U * 1024U * 1024U;

std::uint64_t SplitMix64(std::uint64_t& state) {
    std::uint64_t value = (state += 0x9e3779b97f4a7c15ULL);
    value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27)) * 0x94d049bb133111ebULL;
    return value ^ (value >> 31);
}

std::string_view CapabilityForOperation(const std::string_view operation) {
    if (operation.starts_with("route.") || operation.starts_with("ui.") ||
        operation == "wait.prompt" || operation == "await.prompt")
        return "ui";
    if (operation == "wait.input" || operation == "await.input") return "input";
    if (operation == "wait.net") return "net";
    if (operation.starts_with("audio.") || operation == "await.audio" ||
        operation == "wait.audio")
        return "audio";
    if (operation.starts_with("animation.")) return "animation";
    if (operation.starts_with("video.") || operation == "await.video" ||
        operation == "wait.video")
        return "video";
    if (operation.starts_with("save.") || operation == "profile.getData" ||
        operation == "profile.setData")
        return "persistence";
    if (operation == "renderer.upsert" || operation == "renderer.remove" ||
        operation == "renderer.clear")
        return "render";
    // Raw pointer access is part of the runtime capability; the
    // device-neutral action queries need the input capability.
    if (operation == "input.actionPressed" || operation == "input.actionDown")
        return "input";
    return "runtime";
}

}  // namespace

JSValue ScriptHost::Impl::CreatePromiseWait(WaitToken wait) {
    // A handler that is being cancelled cannot start another wait: the
    // wait throws the same AbortError, so `finally` keeps unwinding.
    if (!JS_IsUndefined(cancellationError))
        return JS_Throw(context, JS_DupValue(context, cancellationError));
    if (!acceptingPromiseWait)
        return JS_ThrowTypeError(
            context,
            "Wait operations are only valid inside an invoked async command or Action");
    if (createdPromiseWait)
        return JS_ThrowTypeError(
            context,
            "Only one unresolved engine wait may be created at an async boundary");
    JSValue resolvingFunctions[2] = {JS_UNDEFINED, JS_UNDEFINED};
    JSValue promise = JS_NewPromiseCapability(context, resolvingFunctions);
    if (JS_IsException(promise)) return promise;
    createdPromiseWait = PromiseWaitCapability{
        .wait = std::move(wait), .resolve = resolvingFunctions[0],
        .reject = resolvingFunctions[1]};
    return promise;
}

JSValue ScriptHost::Impl::RuntimeOperationLive(
    const std::string_view operation, const int count, JSValueConst* values) {
    const auto capability = CapabilityForOperation(operation);
    if (!HasCapability(capability))
        return PermissionDenied(capability, operation);
    std::string first;
    std::string second;
    std::int64_t integer = 0;

    if (operation == "debug.point") {
        if (!StringArgument(count, values, 0, first) ||
            !IntegerArgument(count, values, 1, integer) || integer <= 0 ||
            integer > std::numeric_limits<int>::max())
            return JS_ThrowTypeError(
                context, "DebugPoint requires a source path and positive line");
        const std::string source = NormalizeDebugSource(std::move(first));
        std::string reason;
        if (!ShouldPauseAt(source, static_cast<int>(integer), reason))
            return JS_NewSettledPromise(context, false, JS_UNDEFINED);
        if (!acceptingPromiseWait)
            return JS_ThrowTypeError(
                context,
                "DebugPoint can only pause inside an invoked async command or Action");
        std::string function;
        if (count >= 4 && !JS_IsUndefined(values[3]) &&
            !StringArgument(count, values, 3, function))
            return JS_ThrowTypeError(context,
                                      "DebugPoint function must be a string");
        const JSValueConst locals = count >= 3 ? values[2] : JS_UNDEFINED;
        if (!JS_IsUndefined(locals) && !JS_IsObject(locals))
            return JS_ThrowTypeError(context,
                                      "DebugPoint locals must be an object");
        CaptureDebugPoint(source, static_cast<int>(integer), locals,
                          std::move(function), std::move(reason));
        return CreatePromiseWait({.kind = "debug"});
    }
    if (operation == "await.timer") {
        double seconds = 0.0;
        if (!NumberArgument(count, values, 0, seconds) || seconds < 0.0 ||
            seconds > std::numeric_limits<float>::max())
            return JS_ThrowRangeError(context,
                                      "AwaitSeconds requires non-negative seconds");
        JSValue token = JS_NewObject(context);
        JS_SetPropertyStr(context, token, "kind",
                          JS_NewString(context, "timer"));
        JS_SetPropertyStr(context, token, "seconds",
                          JS_NewFloat64(context, seconds));
        return token;
    }
    if (operation == "await.animation") {
        if (!IntegerArgument(count, values, 0, integer) || integer < 0)
            return JS_ThrowRangeError(context,
                                      "AwaitAnimation requires a valid handle");
        JSValue token = JS_NewObject(context);
        JS_SetPropertyStr(context, token, "kind",
                          JS_NewString(context, "animation"));
        JS_SetPropertyStr(context, token, "handle",
                          JS_NewInt64(context, integer));
        return token;
    }
    if (operation == "await.screenEffect") {
        if (!IntegerArgument(count, values, 0, integer) || integer < 0)
            return JS_ThrowRangeError(
                context, "AwaitScreenEffect requires a valid handle");
        JSValue token = JS_NewObject(context);
        JS_SetPropertyStr(context, token, "kind",
                          JS_NewString(context, "screen-effect"));
        JS_SetPropertyStr(context, token, "handle",
                          JS_NewInt64(context, integer));
        return token;
    }
    if (operation == "await.video") {
        if (!IntegerArgument(count, values, 0, integer) || integer <= 0)
            return JS_ThrowRangeError(context,
                                      "AwaitVideo requires a valid handle");
        JSValue token = JS_NewObject(context);
        JS_SetPropertyStr(context, token, "kind",
                          JS_NewString(context, "video"));
        JS_SetPropertyStr(context, token, "handle",
                          JS_NewInt64(context, integer));
        return token;
    }
    if (operation == "await.audio") {
        if (!IntegerArgument(count, values, 0, integer) || integer <= 0)
            return JS_ThrowRangeError(context,
                                      "AwaitAudio requires a valid handle");
        JSValue token = JS_NewObject(context);
        JS_SetPropertyStr(context, token, "kind",
                          JS_NewString(context, "audio"));
        JS_SetPropertyStr(context, token, "handle",
                          JS_NewInt64(context, integer));
        return token;
    }
    if (operation == "wait.timer") {
        double seconds = 0.0;
        if (!NumberArgument(count, values, 0, seconds) || seconds < 0.0 ||
            seconds > std::numeric_limits<float>::max())
            return JS_ThrowRangeError(context,
                                      "WaitSeconds requires non-negative seconds");
        return CreatePromiseWait(
            {.kind = "timer",
             .remainingSeconds = static_cast<float>(seconds)});
    }
    if (operation == "wait.dialogue") {
        if (!activeCommand)
            return JS_ThrowTypeError(context,
                                      "Say is only valid inside a Story command callback");
        return CreatePromiseWait({.kind = "dialogue"});
    }
    if (operation == "wait.animation") {
        if (!IntegerArgument(count, values, 0, integer) || integer < 0)
            return JS_ThrowRangeError(context,
                                      "WaitAnimation requires a valid handle");
        return CreatePromiseWait(
            {.kind = "animation",
             .handle = static_cast<std::uint64_t>(integer)});
    }
    if (operation == "wait.screenEffect") {
        if (!IntegerArgument(count, values, 0, integer) || integer < 0)
            return JS_ThrowRangeError(
                context, "WaitScreenEffect requires a valid handle");
        return CreatePromiseWait(
            {.kind = "screen-effect",
             .handle = static_cast<std::uint64_t>(integer)});
    }
    if (operation == "wait.video") {
        if (!IntegerArgument(count, values, 0, integer) || integer <= 0)
            return JS_ThrowRangeError(context,
                                      "WaitVideo requires a valid handle");
        return CreatePromiseWait(
            {.kind = "video",
             .handle = static_cast<std::uint64_t>(integer)});
    }
    if (operation == "wait.audio") {
        if (!IntegerArgument(count, values, 0, integer) || integer <= 0)
            return JS_ThrowRangeError(context,
                                      "WaitAudio requires a valid handle");
        return CreatePromiseWait(
            {.kind = "audio",
             .handle = static_cast<std::uint64_t>(integer)});
    }
    if (operation == "wait.prompt" || operation == "await.prompt") {
        // ctx.ui.prompt(route): shows `route` as a modal and waits until an
        // Action resolves it (ctx.ui.resolve) or it closes (null).
        if (!StringArgument(count, values, 0, first) || first.empty() || first.size() > 64)
            return JS_ThrowTypeError(context, "Prompt needs a route name");
        if (!services.routes)
            return JS_ThrowInternalError(context, "UIRouter is unavailable");
        ui::RouteTransition transition;
        if (count >= 2 && !JS_IsUndefined(values[1]) && !JS_IsNull(values[1])) {
            if (!JS_IsObject(values[1]))
                return JS_ThrowTypeError(context, "Prompt transition must be an object");
            if (const auto preset = StringProperty(values[1], "preset")) transition.preset = *preset;
            if (const auto duration = NumberProperty(values[1], "durationSeconds"))
                transition.durationSeconds = static_cast<float>(*duration);
        }
        if (operation == "wait.prompt") {
            if (!JS_IsUndefined(cancellationError))
                return JS_Throw(context, JS_DupValue(context, cancellationError));
            if (!acceptingPromiseWait || createdPromiseWait)
                return JS_ThrowTypeError(
                    context, "Prompt waits only inside an invoked async command or Action, one wait at a time");
        }
        // A replay (load, rollback) finds the route as the save left it.
        if (!replayJournal && !RouteOpen(first)) {
            const Status shown = services.routes->ShowModal(first, transition);
            if (!shown)
                return JS_ThrowTypeError(context, "%s",
                                         diag::Describe(shown.Diagnostics().front()).c_str());
        }
        if (operation == "wait.prompt")
            return CreatePromiseWait({.kind = "prompt", .key = first});
        JSValue token = JS_NewObject(context);
        JS_SetPropertyStr(context, token, "kind", JS_NewString(context, "prompt"));
        JS_SetPropertyStr(context, token, "route",
                          JS_NewStringLen(context, first.data(), first.size()));
        return token;
    }
    if (operation == "wait.net") {
        // ctx.net.fetch(url, {method, headers, body}): checked here, sent by
        // Update (ScriptHost::Update starts it on the next frame). Its answer
        // is journaled, so a replay (load, rollback) resumes with the same
        // answer instead of asking again.
        if (!StringArgument(count, values, 0, first) || first.size() > 2048)
            return JS_ThrowTypeError(context, "ctx.net.fetch needs a URL of at most 2048 characters");
        const auto origin = NetOrigin(first);
        if (!origin)
            return JS_ThrowTypeError(context, "ctx.net.fetch takes an https:// URL: %s", first.c_str());
        if (std::ranges::find(netOrigins, *origin) == netOrigins.end())
            return JS_ThrowTypeError(context,
                                     "%s is not among the origins this extension's manifest declares (net.origins)",
                                     origin->c_str());
        nlohmann::json request{{"url", first}, {"method", "GET"}, {"headers", nlohmann::json::object()}, {"body", ""}};
        if (count >= 2 && !JS_IsUndefined(values[1]) && !JS_IsNull(values[1])) {
            const auto options = FromJavaScript(values[1]);
            const auto* fields = options ? options->AsObject() : nullptr;
            if (!fields) return JS_ThrowTypeError(context, "ctx.net.fetch options must be an object");
            for (const auto& [name, value] : *fields) {
                if (name == "method") {
                    const auto* method = value.TryGet<std::string>();
                    if (!method || (*method != "GET" && *method != "POST" && *method != "PUT" &&
                                    *method != "PATCH" && *method != "DELETE" && *method != "HEAD"))
                        return JS_ThrowTypeError(context, "ctx.net.fetch method is GET, POST, PUT, PATCH, DELETE or HEAD");
                    request["method"] = *method;
                } else if (name == "body") {
                    const auto* body = value.TryGet<std::string>();
                    if (!body || body->size() > 1024U * 1024U)
                        return JS_ThrowTypeError(context, "ctx.net.fetch body is a string of at most 1 MiB");
                    request["body"] = *body;
                } else if (name == "headers") {
                    const auto* headers = value.AsObject();
                    if (!headers || headers->size() > 32)
                        return JS_ThrowTypeError(context, "ctx.net.fetch headers are at most 32 names and texts");
                    for (const auto& [header, text] : *headers) {
                        const auto* string = text.TryGet<std::string>();
                        std::string lowered;
                        for (const char character : header)
                            lowered.push_back(character >= 'A' && character <= 'Z'
                                                  ? static_cast<char>(character - 'A' + 'a') : character);
                        const bool token = !header.empty() && header.size() <= 64 &&
                            std::ranges::all_of(header, [](const char character) {
                                return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
                                       (character >= '0' && character <= '9') || character == '-' || character == '_';
                            });
                        // The engine sets these; a script cannot send cookies or credentials.
                        if (!token || !string || string->size() > 4096 ||
                            string->find_first_of("\r\n") != std::string::npos || lowered == "host" ||
                            lowered == "cookie" || lowered == "content-length" ||
                            lowered == "connection" || lowered == "transfer-encoding" || lowered.starts_with("proxy-"))
                            return JS_ThrowTypeError(context, "ctx.net.fetch header %s cannot be sent", header.c_str());
                        request["headers"][header] = *string;
                    }
                } else {
                    return JS_ThrowTypeError(context, "ctx.net.fetch has no option %s", name.c_str());
                }
            }
        }
        return CreatePromiseWait({.kind = "net", .key = request.dump()});
    }
    if (operation == "wait.input" || operation == "await.input") {
        // ctx.input.waitFor(names): the next press of one of them, seen on
        // every frame (a one-frame press is never missed).
        if (!services.input)
            return JS_ThrowInternalError(context, "Input is unavailable");
        std::vector<std::string> names;
        if (count >= 1 && JS_IsString(values[0])) {
            if (StringArgument(count, values, 0, first)) names.push_back(first);
        } else if (count >= 1 && JS_IsArray(values[0])) {
            const auto list = FromJavaScript(values[0]);
            if (list && list->AsArray()) {
                for (const auto& item : *list->AsArray()) {
                    const auto* name = item.TryGet<std::string>();
                    if (!name) return JS_ThrowTypeError(context, "waitFor takes input action names");
                    names.push_back(*name);
                }
            }
        }
        if (names.empty() || names.size() > 16 ||
            std::ranges::any_of(names, [](const std::string& name) {
                return name.empty() || name.size() > 64 || name.find(',') != std::string::npos;
            }))
            return JS_ThrowTypeError(context, "waitFor takes 1 to 16 input action names");
        std::string key;
        for (const auto& action : names) key += (key.empty() ? "" : ",") + action;
        if (operation == "wait.input")
            return CreatePromiseWait({.kind = "input", .key = key,
                                      .inputFrame = services.input->FrameSequence()});
        JSValue token = JS_NewObject(context);
        JS_SetPropertyStr(context, token, "kind", JS_NewString(context, "input"));
        JS_SetPropertyStr(context, token, "names",
                          JS_NewStringLen(context, key.data(), key.size()));
        return token;
    }
    if (operation == "session.jump" || operation == "session.call") {
        // Where the Story goes when this command ends. Not journaled: a
        // replay (load, rollback) asks again.
        if (!activeCommand || !activeFlow)
            return JS_ThrowTypeError(
                context, "ctx.session.jump and call work only inside a Story command's handler");
        const auto* descriptor = Commands().Find(activeCommand->type);
        if (!descriptor || descriptor->rollbackPolicy != vn::RollbackPolicy::Boundary)
            return JS_ThrowTypeError(
                context,
                "[%s] moves the Story, so its manifest must say \"rollback\": \"boundary\"",
                activeCommand->type.c_str());
        if (!StringArgument(count, values, 0, first) || first.empty() || first.size() > 512)
            return JS_ThrowTypeError(context, "ctx.session.%s needs a label",
                                     operation == "session.jump" ? "jump" : "call");
        if (*activeFlow)
            return JS_ThrowTypeError(context, "a command may jump or call once");
        if (services.storyLabelExists && !services.storyLabelExists(first))
            return JS_ThrowRangeError(context, "the Story has no label %s", first.c_str());
        *activeFlow = FlowRequest{.call = operation == "session.call", .label = first};
        return JS_UNDEFINED;
    }
    if (operation == "extension.folder") {
        // Where this extension's manifest is (ctx.assets.path): its assets/
        // and effects/ are beside it, wherever the game installed it.
        const std::string& folder = host.m_impl->moduleRoot;
        return JS_NewStringLen(context, folder.data(), folder.size());
    }
    if (operation == "extensions.has" || operation == "extensions.list") {
        // Which extensions the game loaded (ctx.extensions.has), so packs
        // that work together can tell whether the other one is there.
        ScriptHost& root = eventRoot ? *eventRoot : host;
        std::vector<std::string> loaded;
        for (const auto& realm : root.m_impl->extensionRealms)
            if (!realm->m_impl->extensionId.empty()) loaded.push_back(realm->m_impl->extensionId);
        if (operation == "extensions.list") {
            JSValue list = JS_NewArray(context);
            for (std::uint32_t index = 0; index < loaded.size(); ++index)
                JS_SetPropertyUint32(context, list, index,
                                     JS_NewStringLen(context, loaded[index].data(), loaded[index].size()));
            return list;
        }
        if (!StringArgument(count, values, 0, first) || first.empty())
            return JS_ThrowTypeError(context, "ctx.extensions.has needs an extension id");
        return JS_NewBool(context, std::ranges::find(loaded, first) != loaded.end());
    }
    if (operation == "variables.get") {
        if (!services.variables)
            return JS_ThrowInternalError(context, "VariableStore is unavailable");
        if (!StringArgument(count, values, 0, first))
            return JS_ThrowTypeError(context, "GetVariable requires a name");
        const auto* value = services.variables->GetValue(first);
        return value ? ToJavaScript(*value) : JS_UNDEFINED;
    }
    if (operation == "variables.set") {
        if (!services.variables)
            return JS_ThrowInternalError(context, "VariableStore is unavailable");
        if (!StringArgument(count, values, 0, first) || count < 2)
            return JS_ThrowTypeError(context, "SetVariable requires a name and value");
        auto value = FromJavaScript(values[1]);
        if (!value)
            return JS_ThrowTypeError(context, "SetVariable received an unsupported value");
        std::string scope = "session";
        if (count >= 3 && !JS_IsUndefined(values[2]) &&
            !StringArgument(count, values, 2, scope))
            return JS_ThrowTypeError(context, "SetVariable scope must be a string");
        vn::VariableScope selected = vn::VariableScope::Session;
        if (scope == "profile") selected = vn::VariableScope::Profile;
        else if (scope != "session")
            return JS_ThrowRangeError(context, "unknown variable scope: %s", scope.c_str());
        services.variables->SetValue(first, std::move(*value), selected);
        return JS_UNDEFINED;
    }
    if (operation == "ui.defineOverlay") {
        if (!StringArgument(count, values, 0, first) || first.empty() || first.size() > 64)
            return JS_ThrowTypeError(context, "DefineOverlay needs a route name");
        if (!services.defineStoryOverlay) return JS_FALSE;
        return JS_NewBool(context, services.defineStoryOverlay(first));
    }
    if (operation == "ui.notify") {
        if (!StringArgument(count, values, 0, first) || first.empty() || first.size() > 1024)
            return JS_ThrowTypeError(context, "ShowNotice needs a text of 1 to 1024 bytes");
        double seconds = 3.0;
        if (count >= 2 && !JS_IsUndefined(values[1]) &&
            (!NumberArgument(count, values, 1, seconds) || !(seconds > 0.0) || seconds > 60.0))
            return JS_ThrowRangeError(context, "ShowNotice seconds must be above 0 and at most 60");
        if (!services.showNotice) return JS_FALSE;
        return JS_NewBool(context, services.showNotice(first, static_cast<float>(seconds)));
    }
    if (operation == "ui.setData" || operation == "ui.getData") {
        if (!StringArgument(count, values, 0, first))
            return JS_ThrowTypeError(context, "ui data needs a path");
        // Extensions publish under "ext." only: the Player's own data
        // (dialogue.*, settings.*, ...) stays the Player's. They may read
        // their own UI text in the player's language (strings.ext.*,
        // ctx.ui.text).
        const bool ownText = operation == "ui.getData" && first.starts_with("strings.ext.") && first.size() <= 264;
        if (!ownText && (!first.starts_with("ext.") || first.size() <= 4 || first.size() > 256))
            return JS_ThrowRangeError(context, "ui data paths of extensions start with \"ext.\": %s",
                                      first.c_str());
        if (operation == "ui.getData") {
            if (!services.readUiData) return JS_NULL;
            const auto value = services.readUiData(first);
            return value ? ToJavaScript(*value) : JS_NULL;
        }
        if (count < 2) return JS_ThrowTypeError(context, "SetUiData requires a path and a value");
        auto value = FromJavaScript(values[1]);
        if (!value) return JS_ThrowTypeError(context, "SetUiData received an unsupported value");
        // JavaScript has one number type: a whole number is not an Integer
        // that a later 0.5 at the same path could not replace. A number
        // keeps the kind the path already holds, and a new one is a Number.
        if (const auto* whole = value->TryGet<std::int64_t>()) {
            const auto existing = services.readUiData ? services.readUiData(first) : std::nullopt;
            if (!existing || existing->Type() != VariantType::Integer)
                *value = Variant(static_cast<double>(*whole));
        } else if (const auto* number = value->TryGet<double>()) {
            const auto existing = services.readUiData ? services.readUiData(first) : std::nullopt;
            if (existing && existing->Type() == VariantType::Integer && std::isfinite(*number) &&
                std::floor(*number) == *number && std::abs(*number) <= 9007199254740992.0)
                *value = Variant(static_cast<std::int64_t>(*number));
        }
        if (!services.setUiData) return JS_FALSE;
        const Status written = services.setUiData(first, *value);
        if (!written)
            return JS_ThrowTypeError(context, "%s",
                                     diag::Describe(written.Diagnostics().front()).c_str());
        return JS_TRUE;
    }
    if (operation == "resource.exists") {
        if (!services.vfs) return JS_ThrowInternalError(context, "VFS is unavailable");
        if (!StringArgument(count, values, 0, first))
            return JS_ThrowTypeError(context, "ResourceExists requires a path");
        return JS_NewBool(context, services.vfs->Exists(first) || dataDefaults.contains(first));
    }
    if (operation == "resource.readText") {
        if (!services.vfs) return JS_ThrowInternalError(context, "VFS is unavailable");
        if (!StringArgument(count, values, 0, first))
            return JS_ThrowTypeError(context, "ReadResourceText requires a path");
        const auto text = services.vfs->ReadText(first);
        if (!text) {
            // A declared data file the game lacks reads as its default (PXJS7002).
            if (const auto declared = dataDefaults.find(first); declared != dataDefaults.end())
                return JS_NewStringLen(context, declared->second.data(), declared->second.size());
            return JS_ThrowReferenceError(context, "resource was not found: %s", first.c_str());
        }
        return JS_NewStringLen(context, text->data(), text->size());
    }
    if (operation == "resource.readBytes") {
        if (!services.vfs) return JS_ThrowInternalError(context, "VFS is unavailable");
        if (!StringArgument(count, values, 0, first))
            return JS_ThrowTypeError(context, "ReadResourceBytes requires a path");
        const auto stream = services.vfs->Open(first);
        if (!stream) return JS_ThrowReferenceError(context, "resource was not found: %s", first.c_str());
        if (stream->Size() > kResourceBytesLimit)
            return ThrowCoded(true, "PXJS7804", "ReadResourceBytes reads files of at most " +
                                                    std::to_string(kResourceBytesLimit / (1024U * 1024U)) +
                                                    " MiB: " + first);
        const auto bytes = services.vfs->Read(first);
        if (!bytes) return JS_ThrowReferenceError(context, "resource was not found: %s", first.c_str());
        return JS_NewUint8ArrayCopy(context, bytes->data(), bytes->size());
    }
    if (operation == "random.next") {
        // 53 random bits as a number in [0, 1). The draw is journaled
        // like any engine operation; the generator state is saved.
        const std::uint64_t bits = SplitMix64(RandomState()) >> 11;
        randomUsed = true;
        return JS_NewFloat64(context, static_cast<double>(bits) * 0x1.0p-53);
    }
    if (operation.starts_with("route.")) {
        if (!services.routes)
            return JS_ThrowInternalError(context, "UIRouter is unavailable");
        const auto parseTransition = [&](const int index)
            -> std::optional<ui::RouteTransition> {
            ui::RouteTransition transition;
            if (index >= count || JS_IsUndefined(values[index]) ||
                JS_IsNull(values[index]))
                return transition;
            if (!JS_IsObject(values[index])) return std::nullopt;
            if (const auto preset = StringProperty(values[index], "preset"))
                transition.preset = *preset;
            if (const auto duration =
                    NumberProperty(values[index], "durationSeconds"))
                transition.durationSeconds = static_cast<float>(*duration);
            return transition;
        };
        if (operation == "route.defaultTransition") {
            if (!StringArgument(count, values, 0, first) ||
                !StringArgument(count, values, 1, second))
                return JS_ThrowTypeError(
                    context,
                    "SetRouteTransition requires outgoing and incoming routes");
            const auto transition = parseTransition(2);
            if (!transition || transition->preset.empty())
                return JS_ThrowTypeError(
                    context,
                    "SetRouteTransition requires a preset transition object");
            const Status status = services.routes->SetDefaultTransition(
                first, second, *transition);
            if (!status)
                return JS_ThrowTypeError(
                    context, "%s",
                    diag::Describe(status.Diagnostics().front()).c_str());
            return JS_TRUE;
        }
        if (operation == "route.isOpen") {
            if (!StringArgument(count, values, 0, first))
                return JS_ThrowTypeError(context, "IsRouteOpen requires a route id");
            return JS_NewBool(context, RouteOpen(first));
        }
        if (operation == "route.resolve") {
            // ResolvePrompt(value, route?): ends the prompt on `route` (the
            // top modal when omitted) with `value` and closes it.
            Variant value;
            if (count >= 1 && !JS_IsUndefined(values[0])) {
                auto converted = FromJavaScript(values[0]);
                if (!converted || !IsJsonValue(*converted))
                    return JS_ThrowTypeError(context, "ctx.ui.resolve takes a JSON value");
                value = std::move(*converted);
            }
            if (count >= 2 && !JS_IsUndefined(values[1])) {
                if (!StringArgument(count, values, 1, first) || first.empty())
                    return JS_ThrowTypeError(context, "ctx.ui.resolve route must be a route id");
            } else {
                first = std::string(services.routes->CurrentModalRoute());
            }
            if (first.empty()) return JS_FALSE;
            ScriptHost& root = eventRoot ? *eventRoot : host;
            if (!root.ResolvePromptInTree(first, value)) return JS_FALSE;
            if (RouteOpen(first)) (void)services.routes->CloseModalRoute(first);
            return JS_TRUE;
        }
        if (operation == "route.back" || operation == "route.closeModal") {
            const auto transition = parseTransition(0);
            if (!transition)
                return JS_ThrowTypeError(
                    context, "route transition must be an object");
            // CloseModal(transition, route): that modal, wherever it is.
            if (operation == "route.closeModal" && count >= 2 && !JS_IsUndefined(values[1])) {
                if (!StringArgument(count, values, 1, second) || second.empty())
                    return JS_ThrowTypeError(context, "CloseModal route must be a route id");
                if (!RouteOpen(second)) return JS_FALSE;
                const Status closed = services.routes->CloseModalRoute(second, *transition);
                if (!closed)
                    return JS_ThrowInternalError(
                        context, "%s", diag::Describe(closed.Diagnostics().front()).c_str());
                return JS_TRUE;
            }
            const Status status = operation == "route.back"
                                      ? services.routes->Back(*transition)
                                      : services.routes->CloseModal(*transition);
            if (!status)
                return JS_ThrowInternalError(
                    context, "%s",
                    diag::Describe(status.Diagnostics().front()).c_str());
            return JS_TRUE;
        }
        if (!StringArgument(count, values, 0, first))
            return JS_ThrowTypeError(context, "route operation requires a route id");
        const auto transition = parseTransition(1);
        if (!transition)
            return JS_ThrowTypeError(context,
                                     "route transition must be an object");
        Status status;
        if (operation == "route.push")
            status = services.routes->Push(first, *transition);
        else if (operation == "route.replace")
            status = services.routes->Replace(first, *transition);
        else if (operation == "route.showModal")
            status = services.routes->ShowModal(first, *transition);
        else return JS_ThrowRangeError(context, "unknown route operation");
        if (!status)
            return JS_ThrowInternalError(context, "%s",
                diag::Describe(status.Diagnostics().front()).c_str());
        return JS_TRUE;
    }
    if (operation == "profile.getData" || operation == "profile.setData") {
        // An extension's player-global values (ctx.state.defineGlobal), kept
        // in the profile under its own id: one extension never sees another's.
        if (!StringArgument(count, values, 0, first) || first.empty() || first.size() > 128)
            return JS_ThrowTypeError(context, "global data needs an id of 1 to 128 characters");
        const std::string key = extensionId + "/" + first;
        if (operation == "profile.getData") {
            if (!services.profile) return JS_NULL;
            const Variant* stored = services.profile->ExtensionData(key);
            return stored ? ToJavaScript(*stored) : JS_NULL;
        }
        if (count < 2) return JS_ThrowTypeError(context, "SetProfileData requires an id and a value");
        auto value = FromJavaScript(values[1]);
        if (!value || !IsJsonValue(*value))
            return JS_ThrowTypeError(context, "SetProfileData needs a JSON value");
        // A host without a profile (Preview) keeps nothing.
        if (!services.profile) return JS_FALSE;
        if (!services.profile->SetExtensionData(key, *value))
            return JS_ThrowRangeError(context, "%s cannot be kept in the profile (too large)",
                                      first.c_str());
        if (services.profileChanged) services.profileChanged();
        return JS_TRUE;
    }
    if (operation.starts_with("profile.")) {
        if (!services.profile)
            return JS_ThrowInternalError(context, "GlobalProfile is unavailable");
        if (operation == "profile.clearCount")
            return JS_NewInt32(context, services.profile->ClearCount());
        if (!StringArgument(count, values, 0, first))
            return JS_ThrowTypeError(context, "profile operation requires an id");
        if (operation == "profile.hasSeen")
            return JS_NewBool(context, services.profile->HasSeen(first));
        if (operation == "profile.markSeen") {
            services.profile->MarkSeen(first);
            if (services.profileChanged) services.profileChanged();
            return JS_UNDEFINED;
        }
        if (operation == "profile.cgUnlocked")
            return JS_NewBool(context, services.profile->CGUnlocked(first));
        if (operation == "profile.sceneUnlocked")
            return JS_NewBool(context, services.profile->SceneUnlocked(first));
        if (operation == "profile.unlockCG") {
            services.profile->UnlockCG(first);
            if (services.profileChanged) services.profileChanged();
            return JS_UNDEFINED;
        }
        if (operation == "profile.unlockScene") {
            services.profile->UnlockScene(first);
            if (services.profileChanged) services.profileChanged();
            return JS_UNDEFINED;
        }
        return JS_ThrowRangeError(context, "unknown profile operation");
    }
    if (operation.starts_with("model.")) {
        std::function<Variant()>* query = nullptr;
        const char* unavailable = "VN model service is unavailable";
        if (operation == "model.dialogue")
            query = &services.queryDialogue;
        else if (operation == "model.choices")
            query = &services.queryChoices;
        else if (operation == "model.backlog")
            query = &services.queryBacklog;
        else if (operation == "model.settings")
            query = &services.querySettings;
        else
            return JS_ThrowRangeError(context, "unknown VN model operation");
        if (!*query) return JS_ThrowInternalError(context, "%s", unavailable);
        Variant snapshot = (*query)();
        if (!IsJsonValue(snapshot))
            return JS_ThrowInternalError(
                context, "VN model service returned a non-JSON value");
        return ToJavaScript(snapshot);
    }
    if (operation == "session.advance") {
        if (!services.advanceDialogue)
            return JS_ThrowInternalError(
                context, "session advance service is unavailable");
        return JS_NewBool(context, services.advanceDialogue());
    }
    if (operation == "session.presentSay") {
        // Which condition failed, so the author knows what to change (PXVM7602 too).
        if (!activeCommand)
            return JS_ThrowTypeError(context,
                "ctx.session.say works only inside a Story command's handler, not an Action or listener");
        if (!recordingJournal || !acceptingPromiseWait)
            return JS_ThrowTypeError(context,
                "ctx.session.say must be awaited in an async command handler (or yielded from a generator)");
        if (createdPromiseWait)
            return JS_ThrowTypeError(context,
                "ctx.session.say: the handler already waits on another engine wait; await it first");
        if (activeCommand->sourceId.empty() || activeCommand->operationId.empty())
            return JS_ThrowTypeError(context,
                "ctx.session.say needs the command to come from a compiled Story line (its source and operation ids are empty)");
        if (std::ranges::any_of(*recordingJournal, [](const auto& entry) {
                return entry.operation == "session.presentSay";
            }))
            return JS_ThrowTypeError(
                context, "a Story command may author only one dialogue line");
        if (!services.presentScriptSay)
            return JS_ThrowInternalError(
                context, "script say service is unavailable");
        if (!StringArgument(count, values, 0, first))
            return JS_ThrowTypeError(context, "Say requires text");
        vn::Command say = *activeCommand;
        say.type = "say";
        say.args.clear();
        say.typedArgs.clear();
        say.args.push_back({"text", std::move(first)});
        for (int index = 1; index < count; ++index) {
            constexpr const char* fields[] = {"speaker", "character", "voice", "textId"};
            if (index > 4)
                return JS_ThrowTypeError(context, "Say received an invalid option");
            if (JS_IsUndefined(values[index])) continue;
            std::string value;
            if (!StringArgument(count, values, index, value))
                return JS_ThrowTypeError(context, "Say options must be strings");
            say.args.push_back({fields[index - 1], std::move(value)});
        }
        const Status status = services.presentScriptSay(say);
        if (!status)
            return JS_ThrowInternalError(context, "%s",
                status.Diagnostics().empty() ? "script say presentation failed"
                                             : diag::Describe(status.Diagnostics().front()).c_str());
        return JS_UNDEFINED;
    }
    if (operation == "session.selectChoice") {
        if (!IntegerArgument(count, values, 0, integer) || integer < 0 ||
            integer > (std::numeric_limits<int>::max)())
            return JS_ThrowRangeError(
                context, "SelectChoice requires a non-negative choice index");
        if (!services.selectChoice)
            return JS_ThrowInternalError(
                context, "choice selection service is unavailable");
        return JS_NewBool(
            context, services.selectChoice(static_cast<int>(integer)));
    }
    if (operation == "backlog.replayVoice" ||
        operation == "backlog.rollback") {
        if (!IntegerArgument(count, values, 0, integer) || integer <= 0)
            return JS_ThrowRangeError(
                context, "backlog operation requires a positive sequence");
        const auto sequence = static_cast<std::uint64_t>(integer);
        if (operation == "backlog.replayVoice") {
            if (!services.replayBacklogVoice)
                return JS_ThrowInternalError(
                    context, "backlog voice service is unavailable");
            return JS_NewBool(context,
                              services.replayBacklogVoice(sequence));
        }
        if (!services.rollbackBacklog)
            return JS_ThrowInternalError(
                context, "backlog rollback service is unavailable");
        return JS_NewBool(context, services.rollbackBacklog(sequence));
    }
    if (operation == "settings.set") {
        if (!StringArgument(count, values, 0, first) || first.empty() ||
            count < 2)
            return JS_ThrowTypeError(
                context, "SetSetting requires a setting name and value");
        auto value = FromJavaScript(values[1]);
        if (!value || !IsJsonValue(*value))
            return JS_ThrowTypeError(
                context, "SetSetting received an unsupported value");
        if (!services.updateSetting)
            return JS_ThrowInternalError(
                context, "settings update service is unavailable");
        return JS_NewBool(context,
                          services.updateSetting(first, *value));
    }
    if (operation.starts_with("audio."))
        return AudioOperation(operation, count, values);
    if (operation.starts_with("save.")) {
        if (insidePersistentCallback &&
            operation != "save.query" && operation != "save.list")
            return JS_ThrowTypeError(
                context,
                "save mutations are forbidden inside a persistent callback");
        if (operation == "save.autosave") {
            if (!services.requestSave)
                return JS_ThrowInternalError(context,
                                             "save service is unavailable");
            return JS_NewBool(context, services.requestSave(-1));
        }
        if (operation == "save.list") {
            std::int64_t countValue = 20;
            if (count >= 1 && !JS_IsUndefined(values[0]) &&
                (!IntegerArgument(count, values, 0, countValue) ||
                 countValue < 0 || countValue > 1000))
                return JS_ThrowRangeError(
                    context, "save list count must be between 0 and 1000");
            if (!services.listSaves)
                return JS_ThrowInternalError(context,
                                             "save query service is unavailable");
            return ToJavaScript(services.listSaves(
                static_cast<int>(countValue)));
        }
        if (!IntegerArgument(count, values, 0, integer) || integer < 0 ||
            integer > 999)
            return JS_ThrowRangeError(context,
                                      "save slot must be between 0 and 999");
        if (operation == "save.write") {
            if (!services.requestSave)
                return JS_ThrowInternalError(context,
                                             "save service is unavailable");
            return JS_NewBool(
                context, services.requestSave(static_cast<int>(integer)));
        }
        if (operation == "save.load") {
            if (!services.requestLoad)
                return JS_ThrowInternalError(context,
                                             "load service is unavailable");
            return JS_NewBool(
                context, services.requestLoad(static_cast<int>(integer)));
        }
        if (operation == "save.delete") {
            if (!services.deleteSave)
                return JS_ThrowInternalError(context,
                                             "save service is unavailable");
            return JS_NewBool(
                context, services.deleteSave(static_cast<int>(integer)));
        }
        if (operation == "save.query") {
            if (!services.querySave)
                return JS_ThrowInternalError(context,
                                             "save query service is unavailable");
            return ToJavaScript(
                services.querySave(static_cast<int>(integer)));
        }
        return JS_ThrowRangeError(context, "unknown save operation");
    }
    if (operation.starts_with("video."))
        return VideoOperation(operation, count, values);
    if (operation.starts_with("stage."))
        return StageOperation(operation, count, values);
    if (operation.starts_with("animation."))
        return AnimationOperation(operation, count, values);
    if (operation.starts_with("effect."))
        return EffectOperation(operation, count, values);
    if (operation == "platform.info") {
        const PlatformInfo platform = CurrentPlatform();
        JSValue info = JS_NewObject(context);
        JS_SetPropertyStr(context, info, "os",
                          JS_NewStringLen(context, platform.os.data(), platform.os.size()));
        JS_SetPropertyStr(context, info, "mobile", JS_NewBool(context, platform.mobile));
        return info;
    }
    if (operation.starts_with("input."))
        return InputOperation(operation, count, values);
    if (operation.starts_with("renderer.")) {
        if (!services.renderer)
            return JS_ThrowInternalError(context, "Renderer2D is unavailable");
        if (operation == "renderer.upsert") {
            if (!StringArgument(count, values, 0, first) || count < 2)
                return JS_ThrowTypeError(
                    context, "UpsertRenderNode requires an id and plan");
            const auto plan = FromJavaScript(values[1]);
            if (!plan)
                return JS_ThrowTypeError(
                    context, "render node plan is not JSON-compatible");
            auto parsed = ScriptRenderTree::ParseNode(first, *plan);
            if (!parsed)
                return JS_ThrowTypeError(
                    context, "%s",
                    diag::Describe(parsed.Diagnostics().front()).c_str());
            const Status status = renderTree.Upsert(parsed.TakeValue());
            if (!status)
                return JS_ThrowTypeError(
                    context, "%s",
                    diag::Describe(status.Diagnostics().front()).c_str());
            return JS_TRUE;
        }
        if (operation == "renderer.remove") {
            if (!StringArgument(count, values, 0, first))
                return JS_ThrowTypeError(
                    context, "RemoveRenderNode requires an id");
            return JS_NewBool(context, renderTree.Remove(first));
        }
        if (operation == "renderer.clear") {
            renderTree.Clear();
            return JS_UNDEFINED;
        }
        if (operation == "renderer.logicalSize") {
            int width = 0, height = 0;
            services.renderer->GetLogicalSize(width, height);
            JSValue result = JS_NewObject(context);
            JS_SetPropertyStr(context, result, "w", JS_NewInt32(context, width));
            JS_SetPropertyStr(context, result, "h", JS_NewInt32(context, height));
            return result;
        }
        if (operation == "renderer.drawImage") {
            if (!StringArgument(count, values, 0, first)) return JS_ThrowTypeError(context, "DrawImage requires a path");
            double x=0,y=0,width=0,height=0;std::int64_t alpha=255;
            if (!NumberArgument(count, values, 1, x) || !NumberArgument(count, values, 2, y) ||
                !NumberArgument(count, values, 3, width) || !NumberArgument(count, values, 4, height))
                return JS_ThrowTypeError(context, "DrawImage requires numeric bounds");
            if (count >= 6 && !JS_IsUndefined(values[5]) && !IntegerArgument(count, values, 5, alpha))
                return JS_ThrowTypeError(context, "DrawImage alpha must be integer");
            services.renderer->DrawImage(first,
                                         Rect{static_cast<float>(x), static_cast<float>(y), static_cast<float>(width),
                                              static_cast<float>(height)},
                                         static_cast<std::uint8_t>(std::clamp<std::int64_t>(alpha, 0, 255)));
            return JS_UNDEFINED;
        }
        if (operation == "renderer.drawAuto") {
            if (!StringArgument(count, values, 0, first) || !IntegerArgument(count, values, 1, integer))
                return JS_ThrowTypeError(context, "DrawAuto requires a path and display mode");
            std::int64_t alpha = 255;
            if (count >= 3 && !JS_IsUndefined(values[2]) && !IntegerArgument(count, values, 2, alpha))
                return JS_ThrowTypeError(context, "DrawAuto alpha must be integer");
            (void)services.renderer->DrawImageAuto(first, static_cast<graphics::DisplayMode>(integer),
                                                   static_cast<std::uint8_t>(std::clamp<std::int64_t>(alpha, 0, 255)));
            return JS_UNDEFINED;
        }
        if (operation == "renderer.drawRect" || operation == "renderer.drawRoundedRect") {
            double x=0,y=0,width=0,height=0,radius=0;int offset=4;
            if (!NumberArgument(count, values, 0, x) || !NumberArgument(count, values, 1, y) ||
                !NumberArgument(count, values, 2, width) || !NumberArgument(count, values, 3, height))
                return JS_ThrowTypeError(context, "rectangle bounds must be numeric");
            if (operation == "renderer.drawRoundedRect") {
                if (!NumberArgument(count, values, 4, radius))
                    return JS_ThrowTypeError(context, "rounded radius must be numeric");
                offset = 5;
            }
            std::int64_t red=0,green=0,blue=0,alpha=0;
            if (!IntegerArgument(count, values, offset, red) || !IntegerArgument(count, values, offset + 1, green) ||
                !IntegerArgument(count, values, offset + 2, blue) || !IntegerArgument(count, values, offset + 3, alpha))
                return JS_ThrowTypeError(context, "rectangle color channels must be integers");
            const Color color{static_cast<std::uint8_t>(std::clamp<std::int64_t>(red, 0, 255)),
                              static_cast<std::uint8_t>(std::clamp<std::int64_t>(green, 0, 255)),
                              static_cast<std::uint8_t>(std::clamp<std::int64_t>(blue, 0, 255)),
                              static_cast<std::uint8_t>(std::clamp<std::int64_t>(alpha, 0, 255))};
            const Rect rect{static_cast<float>(x),static_cast<float>(y),static_cast<float>(width),static_cast<float>(height)};
            if (operation == "renderer.drawRect")
                services.renderer->DrawRect(rect, color);
            else
                services.renderer->DrawRoundedRect(rect, static_cast<float>(radius), color);
            return JS_UNDEFINED;
        }
        if (operation == "renderer.drawText") {
            if(!StringArgument(count,values,0,first))return JS_ThrowTypeError(context,"DrawText requires text");
            double x=0,y=0;std::string font;std::int64_t size=0,red=0,green=0,blue=0,alpha=255;
            if (!NumberArgument(count, values, 1, x) || !NumberArgument(count, values, 2, y) ||
                !StringArgument(count, values, 3, font) || !IntegerArgument(count, values, 4, size) ||
                !IntegerArgument(count, values, 5, red) || !IntegerArgument(count, values, 6, green) ||
                !IntegerArgument(count, values, 7, blue))
                return JS_ThrowTypeError(context, "DrawText arguments are invalid");
            if(count>=9&&!JS_IsUndefined(values[8])&&!IntegerArgument(count,values,8,alpha))return JS_ThrowTypeError(context,"DrawText alpha must be integer");
            services.renderer->DrawText(first, static_cast<float>(x), static_cast<float>(y), font,
                                        static_cast<int>(size),
                                        Color{static_cast<std::uint8_t>(std::clamp<std::int64_t>(red, 0, 255)),
                                              static_cast<std::uint8_t>(std::clamp<std::int64_t>(green, 0, 255)),
                                              static_cast<std::uint8_t>(std::clamp<std::int64_t>(blue, 0, 255)),
                                              static_cast<std::uint8_t>(std::clamp<std::int64_t>(alpha, 0, 255))});
            return JS_UNDEFINED;
        }
        if (operation == "renderer.measureText") {
            if (!StringArgument(count, values, 0, first) || !StringArgument(count, values, 1, second) ||
                !IntegerArgument(count, values, 2, integer))
                return JS_ThrowTypeError(context, "MeasureText requires text, font, and size");
            const Vec2 measured = services.renderer->MeasureText(first, second, static_cast<int>(integer));
            JSValue result = JS_NewObject(context);
            JS_SetPropertyStr(context, result, "w", JS_NewFloat64(context, measured.x));
            JS_SetPropertyStr(context, result, "h", JS_NewFloat64(context, measured.y));
            return result;
        }
        return JS_ThrowRangeError(context, "unknown renderer operation");
    }
    return JS_ThrowRangeError(context, "unknown runtime operation: %.*s",
                              static_cast<int>(operation.size()), operation.data());
}

bool ScriptHost::Impl::JournaledOperation(
    const std::string_view operation) const {
    // Packaged bytes never change during a session, so a replay reads
    // them again instead of keeping them in the journal.
    // Screen data is presentation: a replayed handler publishes it again
    // live, so the screens show what the restored state says.
    // A Story command's jump/call request is asked again by its replay.
    return operation != "debug.point" &&
           operation != "resource.readBytes" &&
           operation != "audio.voiceLevel" &&
           operation != "session.jump" && operation != "session.call" &&
           !operation.starts_with("ui.") &&
           !operation.starts_with("await.") &&
           !operation.starts_with("wait.") &&
           !operation.starts_with("video.");
}

JSValue ScriptHost::Impl::RuntimeOperation(
    const std::string_view operation, const int count, JSValueConst* values) {
    if (insideStateProviderCallback)
        return JS_ThrowTypeError(
            context,
            "Engine operations are forbidden inside a state provider callback");
    const auto capability = CapabilityForOperation(operation);
    if (!HasCapability(capability))
        return PermissionDenied(capability, operation);
    if ((!recordingJournal && !replayJournal) ||
        !JournaledOperation(operation))
        return RuntimeOperationLive(operation, count, values);

    VariantArray arguments;
    arguments.reserve(static_cast<std::size_t>(std::max(0, count)));
    for (int index = 0; index < count; ++index) {
        // A sound's bytes are journaled by their digest, not copied.
        if (operation == "audio.playBytes" && index == 0) {
            int kind = -1;
            std::size_t size = 0;
            const std::uint8_t* data = TypedArrayBytes(values[0], {JS_TYPED_ARRAY_UINT8}, size, kind);
            std::uint64_t hash = 1469598103934665603ull;
            for (std::size_t at = 0; data && at < size; ++at) hash = (hash ^ data[at]) * 1099511628211ull;
            arguments.push_back(Variant("bytes:" + std::to_string(size) + ":" + std::to_string(hash)));
            continue;
        }
        auto converted = FromJavaScript(values[index]);
        if (!converted)
            return JS_ThrowTypeError(
                context, "engine operation arguments are not journalable");
        arguments.push_back(converted->Clone());
    }

    if (replayJournal) {
        if (replayJournalCursor >= replayJournal->size())
            return JS_ThrowInternalError(
                context, "engine operation journal ended before replay");
        const auto& expected = (*replayJournal)[replayJournalCursor++];
        if (expected.operation != operation ||
            expected.arguments != arguments)
            return JS_ThrowInternalError(
                context, "engine operation journal diverged at operation %s",
                std::string(operation).c_str());
        return expected.resultUndefined ? JS_UNDEFINED
                                        : ToJavaScript(expected.result);
    }

    JSValue result = RuntimeOperationLive(operation, count, values);
    if (JS_IsException(result)) return result;
    const bool undefined = JS_IsUndefined(result);
    auto converted = FromJavaScript(result);
    if (!converted) {
        JS_FreeValue(context, result);
        return JS_ThrowInternalError(
            context, "engine operation returned a non-journalable value");
    }
    recordingJournal->push_back({.operation = std::string(operation),
                                 .arguments = std::move(arguments),
                                 .result = converted->Clone(),
                                 .resultUndefined = undefined});
    return result;
}

JSValue ScriptHost::Impl::RuntimeCall(JSContext* context, JSValueConst,
                                          const int count,
                                          JSValueConst* values) {
    auto* self = From(context);
    if (count < 1 || !JS_IsString(values[0]))
        return JS_ThrowTypeError(context, "runtime operation id must be a string");
    const auto operation = self->String(values[0]);
    if (!operation) return JS_EXCEPTION;
    return self->RuntimeOperation(*operation, count - 1, values + 1);
}

std::uint64_t& ScriptHost::Impl::RandomState() {
    if (!randomInitial) {
        std::uint64_t seed = services.randomSeed.value_or(0);
        if (!services.randomSeed) {
            std::random_device device;
            seed = (static_cast<std::uint64_t>(device()) << 32) ^ device() ^
                   static_cast<std::uint64_t>(
                       std::chrono::steady_clock::now().time_since_epoch().count());
        }
        for (const char character : extensionId)
            seed = (seed ^ static_cast<unsigned char>(character)) * 0x100000001b3ULL;
        randomInitial = SplitMix64(seed);
        randomState = *randomInitial;
    }
    return randomState;
}

}  // namespace px::script
