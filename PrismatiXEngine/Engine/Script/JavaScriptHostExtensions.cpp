#include "Engine/Script/JavaScriptHostInternal.h"
#include "Engine/Script/ScriptNet.h"
#include "Engine/Text/GlyphEffects.h"
#include <algorithm>

// Extension manifests and indexes, the commands, Actions and state providers
// they register, and their native libraries.

namespace px::script {

namespace {

// The empty value of a uiData type: what a bound screen shows before the
// extension publishes the path.
Variant UiDataDefault(const std::string& type) {
    if (type == "boolean") return Variant(false);
    if (type == "number") return Variant(0.0);
    if (type == "integer") return Variant(std::int64_t{0});
    if (type == "list") return Variant(VariantArray{});
    if (type == "object") return Variant(VariantObject{});
    return Variant(std::string{});
}

std::string Lower(std::string value) {
    std::ranges::transform(value, value.begin(), [](const unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return value;
}

std::optional<VariantType> ManifestType(const std::string& raw) {
    const auto type = Lower(raw);
    if (type == "null") return VariantType::Null;
    if (type == "bool" || type == "boolean") return VariantType::Bool;
    if (type == "int" || type == "integer") return VariantType::Integer;
    if (type == "number" || type == "float") return VariantType::Number;
    if (type == "string") return VariantType::String;
    if (type == "vec2" || type == "vector2") return VariantType::Vec2;
    if (type == "rect") return VariantType::Rect;
    if (type == "color") return VariantType::Color;
    if (type == "uuid" || type == "node") return VariantType::Uuid;
    if (type == "list" || type == "array") return VariantType::Array;
    if (type == "map" || type == "object" || type == "expression")
        return VariantType::Object;
    if (type == "resource") return VariantType::ResourceRef;
    if (type == "token") return VariantType::TokenRef;
    return std::nullopt;
}

std::optional<vn::CommandEditorWidget> ManifestCommandEditorHint(
    const std::string& raw) {
    const auto hint = Lower(raw);
    if (hint.empty() || hint == "default") return vn::CommandEditorWidget::Default;
    if (hint == "multiline") return vn::CommandEditorWidget::Multiline;
    if (hint == "resource") return vn::CommandEditorWidget::Resource;
    if (hint == "character") return vn::CommandEditorWidget::Character;
    if (hint == "expression") return vn::CommandEditorWidget::Expression;
    if (hint == "target") return vn::CommandEditorWidget::Target;
    if (hint == "preset") return vn::CommandEditorWidget::Preset;
    if (hint == "hidden") return vn::CommandEditorWidget::Hidden;
    if (hint == "enum") return vn::CommandEditorWidget::Enum;
    if (hint == "color") return vn::CommandEditorWidget::Color;
    if (hint == "route") return vn::CommandEditorWidget::Route;
    if (hint == "node") return vn::CommandEditorWidget::Node;
    if (hint == "animation") return vn::CommandEditorWidget::Animation;
    if (hint == "token") return vn::CommandEditorWidget::Token;
    return std::nullopt;
}

std::optional<ui::ActionEditorHint> ManifestActionEditorHint(
    const std::string& raw) {
    const auto hint = Lower(raw);
    if (hint.empty() || hint == "default") return ui::ActionEditorHint::Default;
    if (hint == "multiline") return ui::ActionEditorHint::Multiline;
    if (hint == "enum") return ui::ActionEditorHint::Enum;
    if (hint == "color") return ui::ActionEditorHint::Color;
    if (hint == "resource") return ui::ActionEditorHint::Resource;
    if (hint == "route") return ui::ActionEditorHint::Route;
    if (hint == "node") return ui::ActionEditorHint::Node;
    if (hint == "animation") return ui::ActionEditorHint::Animation;
    if (hint == "token") return ui::ActionEditorHint::Token;
    return std::nullopt;
}

bool ActionHintMatchesType(const ui::ActionEditorHint hint,
                           const VariantType type, const bool hasEnum) {
    switch (hint) {
        case ui::ActionEditorHint::Default: return true;
        case ui::ActionEditorHint::Multiline:
        case ui::ActionEditorHint::Route: return type == VariantType::String;
        case ui::ActionEditorHint::Enum:
            return type == VariantType::String && hasEnum;
        case ui::ActionEditorHint::Color: return type == VariantType::Color;
        case ui::ActionEditorHint::Resource:
            return type == VariantType::ResourceRef;
        case ui::ActionEditorHint::Node: return type == VariantType::Uuid;
        case ui::ActionEditorHint::Animation:
            return type == VariantType::ResourceRef || type == VariantType::String;
        case ui::ActionEditorHint::Token: return type == VariantType::TokenRef;
    }
    return false;
}

bool SupportedCapability(const std::string_view capability) {
    return capability == "runtime" || capability == "animation" ||
           capability == "ui" || capability == "audio" ||
           capability == "video" || capability == "persistence" ||
           capability == "input" || capability == "render" ||
           capability == "raw.mesh" || capability == "raw.texture" ||
           capability == "raw.target" || capability == "native" || capability == "net";
}

// Directories that may hold `<extension id>/<library>`: PRISMATIX_NATIVE_PLUGIN_PATH
// (a path list, for development) first, then the host's own.
std::vector<std::string> NativePluginDirectories(const std::vector<std::string>& hosted) {
    std::vector<std::string> directories;
    if (const char* configured = SDL_getenv("PRISMATIX_NATIVE_PLUGIN_PATH")) {
#if defined(_WIN32)
        constexpr char separator = ';';
#else
        constexpr char separator = ':';
#endif
        std::string_view list(configured);
        while (!list.empty()) {
            const auto end = list.find(separator);
            const auto item = list.substr(0, end);
            if (!item.empty()) directories.emplace_back(item);
            if (end == std::string_view::npos) break;
            list.remove_prefix(end + 1);
        }
    }
    directories.insert(directories.end(), hosted.begin(), hosted.end());
    return directories;
}

struct ManifestSafety {
    bool previewSafe = false;
    bool deterministic = false;
    bool seekSafe = false;
    bool rollbackSafe = false;
};

ManifestSafety ReadManifestSafety(const nlohmann::json& descriptor,
                                  const nlohmann::json& manifest) {
    const nlohmann::json* safety = nullptr;
    if (const auto local = descriptor.find("safety");
        local != descriptor.end()) {
        safety = &*local;
    } else if (const auto inherited = manifest.find("safety");
               inherited != manifest.end()) {
        safety = &*inherited;
    }
    if (!safety || !safety->is_object())
        throw std::invalid_argument(
            "extension commands and actions require an explicit safety contract");
    for (const char* field : {"previewSafe", "deterministic", "seekSafe",
                              "rollbackSafe"}) {
        if (!safety->contains(field) || !(*safety)[field].is_boolean())
            throw std::invalid_argument(
                std::string("extension safety flag is missing or invalid: ") +
                field);
    }
    return {safety->at("previewSafe").get<bool>(),
            safety->at("deterministic").get<bool>(),
            safety->at("seekSafe").get<bool>(),
            safety->at("rollbackSafe").get<bool>()};
}

// A manifest's JSON value as a Variant (a command's preview.result).
std::optional<Variant> ManifestVariant(const nlohmann::json& value, const int depth = 0) {
    if (depth > 32) return std::nullopt;
    if (value.is_boolean()) return Variant(value.get<bool>());
    if (value.is_number_integer()) return Variant(value.get<std::int64_t>());
    if (value.is_number()) return Variant(value.get<double>());
    if (value.is_string()) return Variant(value.get<std::string>());
    if (value.is_array()) {
        VariantArray result;
        for (const auto& item : value) {
            auto converted = ManifestVariant(item, depth + 1);
            if (!converted) return std::nullopt;
            result.push_back(std::move(*converted));
        }
        return Variant(std::move(result));
    }
    if (value.is_object()) {
        VariantObject result;
        for (auto item = value.begin(); item != value.end(); ++item) {
            auto converted = ManifestVariant(item.value(), depth + 1);
            if (!converted) return std::nullopt;
            result.emplace(item.key(), std::move(*converted));
        }
        return Variant(std::move(result));
    }
    return std::nullopt;
}

// A command's `preview`: "run", "skip", or {"mode", "effect", "result"}.
void ReadManifestPreview(const nlohmann::json& descriptor, vn::CommandDescriptor& command) {
    const auto found = descriptor.find("preview");
    if (found == descriptor.end()) return;
    const nlohmann::json& preview = *found;
    std::string mode;
    if (preview.is_string()) mode = preview.get<std::string>();
    else if (preview.is_object()) mode = preview.value("mode", std::string{});
    else throw std::invalid_argument("command preview must be \"run\", \"skip\" or an object");
    if (mode == "run") command.previewMode = vn::PreviewMode::Run;
    else if (mode == "skip") command.previewMode = vn::PreviewMode::Skip;
    else throw std::invalid_argument("command preview mode must be run or skip");
    if (!preview.is_object()) return;
    if (const auto effect = preview.find("effect"); effect != preview.end() && effect->is_string())
        command.previewEffect = effect->get<std::string>();
    if (const auto result = preview.find("result"); result != preview.end()) {
        auto value = ManifestVariant(*result);
        if (!value) throw std::invalid_argument("command preview result is not a value");
        command.previewResult = std::make_shared<const Variant>(std::move(*value));
    }
}

bool SafeRelativePath(const std::string_view path) {
    const auto normalized = io::VFS::NormalizeVirtualPath(path);
    return normalized && *normalized == path;
}

std::optional<std::string> ManifestRelativePath(
    const std::string_view manifestPath, const std::string_view relativePath) {
    if (!SafeRelativePath(relativePath)) return std::nullopt;
    const auto separator = manifestPath.find_last_of('/');
    const std::string joined = separator == std::string_view::npos
                                   ? std::string(relativePath)
                                   : std::string(manifestPath.substr(0, separator + 1)) +
                                         std::string(relativePath);
    return io::VFS::NormalizeVirtualPath(joined);
}

std::optional<Variant> JsonVariant(const nlohmann::json& value,
                                   const VariantType expected,
                                   const int depth = 0) {
    if (depth > 32) return std::nullopt;
    if (expected == VariantType::Null && value.is_null()) return Variant{};
    if (expected == VariantType::Bool && value.is_boolean())
        return Variant(value.get<bool>());
    if (expected == VariantType::Integer && value.is_number_integer())
        return Variant(value.get<std::int64_t>());
    if (expected == VariantType::Number && value.is_number())
        return Variant(value.get<double>());
    if (expected == VariantType::String && value.is_string())
        return Variant(value.get<std::string>());
    if (expected == VariantType::Uuid && value.is_string()) {
        if (const auto id = Uuid::Parse(value.get<std::string>())) return Variant(*id);
        return std::nullopt;
    }
    if (expected == VariantType::TokenRef && value.is_string())
        return Variant(TokenRefValue{value.get<std::string>()});
    if (expected == VariantType::ResourceRef && value.is_string()) {
        const auto path = value.get<std::string>();
        return Variant(ResourceRefValue{Uuid::FromName(path), path});
    }
    if (expected == VariantType::ResourceRef && value.is_object() &&
        value.contains("path") && value["path"].is_string()) {
        const auto path = value["path"].get<std::string>();
        Uuid id = Uuid::FromName(path);
        if (value.contains("id")) {
            if (!value["id"].is_string()) return std::nullopt;
            const auto parsed = Uuid::Parse(value["id"].get<std::string>());
            if (!parsed) return std::nullopt;
            id = *parsed;
        }
        return Variant(ResourceRefValue{id, path});
    }
    if (expected == VariantType::Vec2 && value.is_array() && value.size() == 2 &&
        value[0].is_number() && value[1].is_number()) {
        return Variant(Vec2{value[0].get<float>(), value[1].get<float>()});
    }
    if (expected == VariantType::Rect && value.is_array() && value.size() == 4) {
        return Variant(Rect{value[0].get<float>(), value[1].get<float>(),
                            value[2].get<float>(), value[3].get<float>()});
    }
    if (expected == VariantType::Color && value.is_array() && value.size() == 4) {
        int channels[4]{};
        for (int index = 0; index < 4; ++index) {
            if (!value[index].is_number_integer()) return std::nullopt;
            channels[index] = value[index].get<int>();
            if (channels[index] < 0 || channels[index] > 255) return std::nullopt;
        }
        return Variant(Color{static_cast<std::uint8_t>(channels[0]),
                             static_cast<std::uint8_t>(channels[1]),
                             static_cast<std::uint8_t>(channels[2]),
                             static_cast<std::uint8_t>(channels[3])});
    }
    if (expected == VariantType::Array && value.is_array()) {
        VariantArray result;
        for (const auto& item : value) {
            if (item.is_string()) result.emplace_back(item.get<std::string>());
            else if (item.is_boolean()) result.emplace_back(item.get<bool>());
            else if (item.is_number_integer()) result.emplace_back(item.get<std::int64_t>());
            else if (item.is_number()) result.emplace_back(item.get<double>());
            else return std::nullopt;
        }
        return Variant(std::move(result));
    }
    if (expected == VariantType::Object && value.is_object()) {
        VariantObject result;
        for (auto item = value.begin(); item != value.end(); ++item) {
            if (item.value().is_string()) result.emplace(item.key(), Variant(item.value().get<std::string>()));
            else if (item.value().is_boolean()) result.emplace(item.key(), Variant(item.value().get<bool>()));
            else if (item.value().is_number_integer()) result.emplace(item.key(), Variant(item.value().get<std::int64_t>()));
            else if (item.value().is_number()) result.emplace(item.key(), Variant(item.value().get<double>()));
            else return std::nullopt;
        }
        return Variant(std::move(result));
    }
    return std::nullopt;
}

std::optional<double> FiniteNumber(const nlohmann::json& object,
                                   const char* key) {
    const auto found = object.find(key);
    if (found == object.end() || found->is_null()) return std::nullopt;
    if (!found->is_number()) throw std::invalid_argument(std::string(key) + " must be numeric");
    const double number = found->get<double>();
    if (!std::isfinite(number)) throw std::invalid_argument(std::string(key) + " must be finite");
    return number;
}

}  // namespace

JSValue ScriptHost::Impl::RegisterCommand(JSContext* context, JSValueConst,
                                              const int count,
                                              JSValueConst* values) {
    auto* self = From(context);
    if (self->insidePersistentCallback)
        return JS_ThrowTypeError(
            context, "registrations are forbidden inside a persistent callback");
    if (!self->HasCapability("runtime"))
        return self->PermissionDenied("runtime", "Engine.RegisterCommand");
    if (count != 2 || !JS_IsString(values[0]) ||
        !JS_IsFunction(context, values[1]))
        return JS_ThrowTypeError(context,
                                 "Engine.RegisterCommand requires an id and function");
    const auto name = self->String(values[0]);
    if (!name || name->empty()) return JS_ThrowTypeError(context, "command id is empty");
    if (!self->activeExtension.empty() &&
        !self->declaredCommands.contains(*name))
        return JS_ThrowTypeError(context, "command is not declared by the active extension");
    if (const auto found = self->commands.find(*name); found != self->commands.end())
        JS_FreeValue(context, found->second);
    self->commands[*name] = JS_DupValue(context, values[1]);
    return JS_UNDEFINED;
}

JSValue ScriptHost::Impl::RegisterAction(JSContext* context, JSValueConst,
                                             const int count,
                                             JSValueConst* values) {
    auto* self = From(context);
    if (self->insidePersistentCallback)
        return JS_ThrowTypeError(
            context, "registrations are forbidden inside a persistent callback");
    if (!self->HasCapability("ui"))
        return self->PermissionDenied("ui", "Engine.RegisterAction");
    if (count != 2 || !JS_IsString(values[0]) ||
        !JS_IsFunction(context, values[1]))
        return JS_ThrowTypeError(context,
                                 "Engine.RegisterAction requires an id and function");
    const auto name = self->String(values[0]);
    if (!name || name->empty()) return JS_ThrowTypeError(context, "action id is empty");
    if (!self->activeExtension.empty() &&
        !self->declaredActions.contains(*name))
        return JS_ThrowTypeError(context, "action is not declared by the active extension");
    if (const auto found = self->actions.find(*name); found != self->actions.end())
        JS_FreeValue(context, found->second);
    self->actions[*name] = JS_DupValue(context, values[1]);
    return JS_UNDEFINED;
}

JSValue ScriptHost::Impl::RegisterStateProvider(
    JSContext* context, JSValueConst, const int count, JSValueConst* values) {
    auto* self = From(context);
    if (self->insidePersistentCallback ||
        self->insideStateProviderCallback)
        return JS_ThrowTypeError(
            context,
            "state provider registration is forbidden inside a persistent callback");
    if (!self->HasCapability("persistence"))
        return self->PermissionDenied(
            "persistence", "Engine.RegisterStateProvider");
    std::int64_t version = 0;
    if (count != 3 || !JS_IsString(values[0]) ||
        JS_ToInt64(context, &version, values[1]) != 0 || version <= 0 ||
        version > (std::numeric_limits<std::uint32_t>::max)() ||
        !JS_IsObject(values[2]))
        return JS_ThrowTypeError(
            context,
            "RegisterStateProvider requires an id, positive version, and provider object");
    const auto id = self->String(values[0]);
    const auto validId = [](const std::string_view value) {
        return !value.empty() && value.size() <= 128 &&
               std::ranges::all_of(value, [](const unsigned char character) {
                   return std::isalnum(character) || character == '.' ||
                          character == '_' || character == '-';
               });
    };
    if (!id || !validId(*id))
        return JS_ThrowRangeError(
            context, "state provider id must be a portable identifier");
    if (self->stateProviders.size() >= 256 ||
        self->stateProviders.contains(*id))
        return JS_ThrowRangeError(
            context, "state provider id is duplicated or limit was exceeded");

    JSValue capture = JS_GetPropertyStr(context, values[2], "capture");
    JSValue restore = JS_GetPropertyStr(context, values[2], "restore");
    JSValue migrate = JS_GetPropertyStr(context, values[2], "migrate");
    const bool valid = JS_IsFunction(context, capture) &&
                       JS_IsFunction(context, restore) &&
                       (JS_IsUndefined(migrate) ||
                        JS_IsFunction(context, migrate));
    if (!valid) {
        JS_FreeValue(context, capture);
        JS_FreeValue(context, restore);
        JS_FreeValue(context, migrate);
        return JS_ThrowTypeError(
            context,
            "state provider requires capture/restore functions and optional migrate function");
    }
    self->stateProviders.emplace(
        *id, StateProvider{static_cast<std::uint32_t>(version), capture,
                           restore, migrate});
    return JS_UNDEFINED;
}

void ScriptHost::Impl::LoadNative(const nlohmann::json& manifest) {
    nativeHost.reset();
    nativeServices.clear();
    nativeUnavailable.clear();
    const auto found = manifest.find("native");
    if (found == manifest.end() || !found->is_object()) return;
    for (const auto& service : found->value("services", nlohmann::json::array()))
        if (service.is_string()) nativeServices.push_back(service.get<std::string>());
    if (!services.loadNativeLibraries) {
        nativeUnavailable = "the Preview does not load native libraries; play the game (prismatix run) to use them";
        Console(ConsoleLevel::Warning, "Extension '" + extensionId + "': " + nativeUnavailable, {});
        return;
    }
    const auto platform = native::CurrentPlatform();
    const auto libraries = found->find("libraries");
    if (platform.empty() || libraries == found->end() || !libraries->is_object() ||
        !libraries->contains(std::string(platform))) {
        nativeUnavailable = platform.empty() ? "this Player does not load native libraries"
                                             : "the extension has no library for " + std::string(platform);
        Console(ConsoleLevel::Warning, "Extension '" + extensionId + "': " + nativeUnavailable, {});
        return;
    }
    const auto& library = libraries->at(std::string(platform));
    native::NativeLibrarySpec spec;
    spec.extensionId = extensionId;
    spec.version = manifest.value("version", std::string{});
    spec.platform = std::string(platform);
    spec.abi = found->value("abi", 0U);
    spec.services = nativeServices;
    spec.audio = capabilities.contains("audio");
    spec.publicKey = found->value("publicKey", std::string{});
    spec.signature = library.value("signature", std::string{});
    spec.files.push_back({library.value("path", std::string{}), library.value("sha256", std::string{})});
    std::vector<native::NativeLibrarySpec::File> extra;
    for (const auto& file : library.value("files", nlohmann::json::array()))
        if (file.is_object())
            extra.push_back({file.value("path", std::string{}), file.value("sha256", std::string{})});
    std::ranges::sort(extra, {}, &native::NativeLibrarySpec::File::path);
    spec.files.insert(spec.files.end(), extra.begin(), extra.end());
    for (const auto& file : library.value("userFiles", nlohmann::json::array()))
        if (file.is_object()) spec.userFiles.push_back(file.value("name", std::string{}));
    native::NativeFailure failure;
    if (!services.nativePluginAssets.empty() && !services.nativePluginDirectories.empty() &&
        !native::CopyBundledFiles(spec, services.nativePluginAssets,
                                  services.nativePluginDirectories.back(), failure)) {
        nativeUnavailable = failure.message;
        Console(ConsoleLevel::Error, failure.code + " " + failure.message, {});
        return;
    }
    nativeHost = native::NativePluginHost::Load(
        spec, NativePluginDirectories(services.nativePluginDirectories),
        [this](const int level, const std::string& message) {
            Console(level >= 2 ? ConsoleLevel::Error : level == 1 ? ConsoleLevel::Warning
                                                                   : ConsoleLevel::Info, message, {});
        },
        failure);
    if (!nativeHost) {
        nativeUnavailable = failure.message;
        Console(ConsoleLevel::Error, failure.code + " " + failure.message, {});
    }
}

bool ScriptHost::LoadExtensionManifest(const std::string& manifestPath) {
    if (m_impl->isExtensionRealm)
        return LoadExtensionManifestIntoCurrentRealm(manifestPath);

    auto candidate = std::make_unique<ScriptHost>(m_impl->services);
    candidate->m_impl->isExtensionRealm = true;
    candidate->m_impl->eventRoot = this;
    if (m_impl->nextRealmNamespace > 0xffffU) {
        m_impl->Error(manifestPath, "extension realm namespace limit was exceeded");
        return false;
    }
    candidate->m_impl->nextActionHandle =
        (m_impl->nextRealmNamespace++ << 48U) | 1U;
    if (!candidate->LoadExtensionManifestIntoCurrentRealm(manifestPath))
        return false;

    const std::string id = candidate->m_impl->extensionId;
    const auto current = std::ranges::find_if(
        m_impl->extensionRealms, [&](const auto& realm) {
            return realm->m_impl->extensionId == id;
        });
    if (current == m_impl->extensionRealms.end()) {
        m_impl->extensionRealms.push_back(std::move(candidate));
    } else {
        // The candidate has already atomically replaced both descriptor
        // sources. Prevent the retired realm from removing the new source.
        (*current)->m_impl->ownsRegistrations = false;
        // Handlers of the retired realm end with "reload"; its listeners go
        // with it.
        (*current)->CancelPending(CancellationReason::Reload);
        *current = std::move(candidate);
    }
    return true;
}

bool ScriptHost::LoadExtensionManifestIntoCurrentRealm(
    const std::string& manifestPath) {
    if (!m_impl->services.vfs) return false;
    const auto text = m_impl->services.vfs->ReadText(manifestPath);
    if (!text) {
        m_impl->Error(manifestPath, "extension manifest was not found");
        return false;
    }
    const auto json = nlohmann::json::parse(*text, nullptr, false);
    if (json.is_discarded() || !json.is_object()) {
        m_impl->Error(manifestPath, "extension manifest is corrupt");
        return false;
    }
    std::unordered_set<std::string> stagedCommandIds;
    std::unordered_set<std::string> stagedActionIds;
    std::string stagedExtensionId;
    bool stagedActionSource = false;
    bool stagedCommandSource = false;
    const auto discardStagedCallbacks = [&] {
        if (!m_impl->context) return;
        for (const auto& command : stagedCommandIds) {
            if (const auto found = m_impl->commands.find(command);
                found != m_impl->commands.end()) {
                JS_FreeValue(m_impl->context, found->second);
                m_impl->commands.erase(found);
            }
            m_impl->declaredCommands.erase(command);
        }
        for (const auto& action : stagedActionIds) {
            if (const auto found = m_impl->actions.find(action);
                found != m_impl->actions.end()) {
                JS_FreeValue(m_impl->context, found->second);
                m_impl->actions.erase(found);
            }
            m_impl->declaredActions.erase(action);
        }
        if (stagedActionSource && !stagedExtensionId.empty()) {
            (void)ui::ActionCatalog::Global().RemoveSource(
                ui::ActionOrigin::ScriptExtension, stagedExtensionId);
            m_impl->loadedActionSources.erase(stagedExtensionId);
        }
        if (stagedCommandSource && !stagedExtensionId.empty()) {
            (void)m_impl->Commands().RemoveSource(stagedExtensionId);
            m_impl->loadedCommandSources.erase(stagedExtensionId);
        }
    };
    try {
        if (json.value("format", std::string{}) != "PrismatiXExtension" ||
            json.value("schemaRevision", 0) != 1 ||
            Lower(json.value("language", std::string{})) != "javascript") {
            m_impl->Error(manifestPath,
                          "extension manifest must be PrismatiXExtension schemaRevision 1 with language javascript");
            return false;
        }
        const std::string id = json.at("id").get<std::string>();
        const std::string version = json.at("version").get<std::string>();
        const std::string requiredEngineVersion =
            json.at("requiredEngineVersion").get<std::string>();
        const std::string entry = json.at("entry").get<std::string>();
        if (id.empty() || !semver::Parse(version) ||
            !SafeRelativePath(entry) || !entry.ends_with(".js")) {
            m_impl->Error(manifestPath, "extension id or JavaScript entry is unsafe");
            return false;
        }
        const auto engineCompatible = semver::Satisfies(
            semver::Version{::px::sdk::kEngineVersionMajor,
                            ::px::sdk::kEngineVersionMinor,
                            ::px::sdk::kEngineVersionPatch},
            requiredEngineVersion);
        if (!engineCompatible)
            throw std::invalid_argument("requiredEngineVersion is not a supported SemVer range");
        if (!*engineCompatible)
            throw std::invalid_argument(
                "extension requires engine '" + requiredEngineVersion +
                "' but this Player is " +
                std::string(::px::sdk::kEngineVersion));
        // apiVersion: the release line of the API it was written for
        // ("0.1"); a newer line than this Player's, or one before 0.1, is refused.
        if (const auto api = json.find("apiVersion"); api != json.end()) {
            const auto parsed = api->is_string() && std::ranges::count(api->get<std::string>(), '.') == 1
                                    ? semver::Parse(api->get<std::string>() + ".0")
                                    : std::nullopt;
            if (!parsed) throw std::invalid_argument("apiVersion must be a release line such as \"0.1\"");
            if (*parsed < semver::Version{0, 1, 0})
                throw std::invalid_argument("extension is written for API " + api->get<std::string>() +
                                            ", before the first line (0.1)");
            if (*parsed > semver::Version{::px::sdk::kEngineVersionMajor, ::px::sdk::kEngineVersionMinor, 0})
                throw std::invalid_argument("extension is written for API " + api->get<std::string>() +
                                            " but this Player is " + std::string(::px::sdk::kEngineVersion));
        }
        stagedExtensionId = id;
        m_impl->extensionId = id;

        const auto manifestSeparator = manifestPath.find_last_of('/');
        m_impl->moduleRoot = manifestSeparator == std::string::npos
                                 ? std::string{}
                                 : manifestPath.substr(0, manifestSeparator);
        const auto resolvedEntry = ManifestRelativePath(manifestPath, entry);
        if (!resolvedEntry)
            throw std::invalid_argument("extension entry cannot be resolved inside its package");
        std::vector<std::string> declaredModules{entry};
        const auto modules = json.find("modules");
        if (modules != json.end()) {
            if (!modules->is_array() || modules->size() > 1024)
                throw std::invalid_argument("extension modules must be a bounded array");
            for (const auto& module : *modules) {
                if (!module.is_string())
                    throw std::invalid_argument("extension module path must be a string");
                declaredModules.push_back(module.get<std::string>());
            }
        }
        std::unordered_set<std::string> uniqueModulePaths;
        std::size_t moduleBytes = 0;
        for (const auto& module : declaredModules) {
            if (!SafeRelativePath(module) || !module.ends_with(".js"))
                throw std::invalid_argument("extension module path is unsafe: " + module);
            const auto resolved = ManifestRelativePath(manifestPath, module);
            if (!resolved || !uniqueModulePaths.insert(*resolved).second) {
                if (resolved && *resolved == *resolvedEntry) continue;
                throw std::invalid_argument("extension module path is duplicated or cannot be resolved: " + module);
            }
            const auto moduleSource = m_impl->services.vfs->ReadText(*resolved);
            if (!moduleSource)
                throw std::invalid_argument("extension module is missing: " + module);
            if (moduleSource->size() > 4U * 1024U * 1024U ||
                moduleBytes > 16U * 1024U * 1024U - moduleSource->size())
                throw std::invalid_argument("extension module source budget was exceeded");
            moduleBytes += moduleSource->size();
            m_impl->moduleSources.emplace(*resolved, *moduleSource);
        }
        std::unordered_set<std::string> capabilities;
        for (const auto& capability : json.value("capabilities", nlohmann::json::array())) {
            if (!capability.is_string()) throw std::invalid_argument("capability must be a string");
            const auto name = capability.get<std::string>();
            if (!SupportedCapability(name) || !capabilities.insert(name).second)
                throw std::invalid_argument("unsupported or duplicate capability: " + name);
        }
        m_impl->capabilities = capabilities;
        // ctx.net.fetch goes only to the origins the manifest lists, and
        // only with the "net" capability; one without the other is an error.
        const auto net = json.find("net");
        if (capabilities.contains("net") != (net != json.end()))
            throw std::invalid_argument("the net capability and net.origins go together");
        if (net != json.end()) {
            const auto origins = net->is_object() ? net->find("origins") : net->end();
            if (origins == net->end() || !origins->is_array() || origins->empty() || origins->size() > 16)
                throw std::invalid_argument("net.origins must list 1 to 16 origins");
            for (const auto& origin : *origins) {
                const auto written = origin.is_string() ? origin.get<std::string>() : std::string{};
                const auto normalized = script::NetOrigin(written);
                // A whole origin: no path, query or fragment.
                if (!normalized || written.find_first_of("/?#", written.find("://") + 3) != std::string::npos)
                    throw std::invalid_argument("net.origins holds an invalid origin: " + written);
                m_impl->netOrigins.push_back(*normalized);
            }
        }
        // Only an extension that declares "native" may load its library; it
        // is verified and initialized before the entry script runs.
        if (capabilities.contains("native")) m_impl->LoadNative(json);

        std::vector<vn::CommandDescriptor> commands;
        std::unordered_set<std::string> commandIds;
        for (const auto& encoded : json.value("commands", nlohmann::json::array())) {
            if (!encoded.is_object()) throw std::invalid_argument("command descriptor must be an object");
            vn::CommandDescriptor descriptor;
            descriptor.id = encoded.at("id").get<std::string>();
            descriptor.displayName = encoded.value("displayName", descriptor.id);
            descriptor.description = encoded.value("description", std::string{});
            descriptor.category = encoded.value("category", std::string("Extension"));
            descriptor.allowAdditionalParameters = encoded.value("allowAdditionalParameters", false);
            descriptor.waitPolicy = encoded.value("await", false)
                                        ? vn::CommandWaitPolicy::Async
                                        : vn::CommandWaitPolicy::Immediate;
            const auto rollback = Lower(encoded.value("rollback", std::string("boundary")));
            if (rollback == "reversible") descriptor.rollbackPolicy = vn::RollbackPolicy::Reversible;
            else if (rollback == "boundary") descriptor.rollbackPolicy = vn::RollbackPolicy::Boundary;
            else if (rollback == "transient") descriptor.rollbackPolicy = vn::RollbackPolicy::Transient;
            else throw std::invalid_argument("invalid command rollback policy");
            const ManifestSafety safety = ReadManifestSafety(encoded, json);
            descriptor.previewSafe = safety.previewSafe;
            descriptor.deterministic = safety.deterministic;
            descriptor.seekSafe = safety.seekSafe;
            descriptor.rollbackSafe = safety.rollbackSafe;
            ReadManifestPreview(encoded, descriptor);
            std::unordered_set<std::string> commandCapabilities;
            for (const auto& capability :
                 encoded.value("capabilities", nlohmann::json::array())) {
                if (!capability.is_string())
                    throw std::invalid_argument(
                        "command capability must be a string");
                const auto name = capability.get<std::string>();
                if (!capabilities.contains(name) ||
                    !commandCapabilities.insert(name).second)
                    throw std::invalid_argument(
                        "command capability is undeclared or duplicated: " + name);
            }
            if (descriptor.id.empty() || !commandIds.insert(descriptor.id).second ||
                (m_impl->Commands().Find(descriptor.id) &&
                 m_impl->Commands().Find(descriptor.id)->sourceId != id))
                throw std::invalid_argument("empty, duplicate, or conflicting command id: " + descriptor.id);
            for (const auto& encodedParameter :
                 encoded.value("parameters", nlohmann::json::array())) {
                if (!encodedParameter.is_object())
                    throw std::invalid_argument("command parameter must be an object");
                const auto type = ManifestType(encodedParameter.at("type").get<std::string>());
                if (!type) throw std::invalid_argument("unsupported command parameter type");
                vn::CommandParameterDescriptor parameter;
                parameter.name = encodedParameter.at("name").get<std::string>();
                parameter.label = encodedParameter.value("displayName", parameter.name);
                parameter.description = encodedParameter.value("description", std::string{});
                parameter.type = *type;
                parameter.required = encodedParameter.value("required", false);
                parameter.resourceType = encodedParameter.value("resourceFilter", std::string{});
                if (encodedParameter.contains("default")) {
                    if (encodedParameter["default"].is_null()) {
                        if (*type == VariantType::Null) parameter.hasDefault = true;
                    } else {
                        const auto value = JsonVariant(encodedParameter["default"], *type);
                        if (!value) throw std::invalid_argument("command parameter default type mismatch");
                        parameter.defaultValue = value->Clone();
                        parameter.hasDefault = true;
                    }
                }
                const auto options = encodedParameter.contains("enum")
                                         ? encodedParameter["enum"]
                                         : nlohmann::json::array();
                if (!options.is_array()) throw std::invalid_argument("command enum must be an array");
                for (const auto& option : options) parameter.options.push_back(option.get<std::string>());
                if (const auto range = encodedParameter.find("range");
                    range != encodedParameter.end() && !range->is_null()) {
                    if (!range->is_object()) throw std::invalid_argument("command range must be an object");
                    parameter.minimum = FiniteNumber(*range, "minimum");
                    parameter.maximum = FiniteNumber(*range, "maximum");
                }
                const auto hint = ManifestCommandEditorHint(
                    encodedParameter.value("editorHint", std::string{}));
                if (!hint) throw std::invalid_argument("unknown command editor hint");
                parameter.widget = *hint;
                if (!parameter.options.empty() &&
                    parameter.widget == vn::CommandEditorWidget::Default)
                    parameter.widget = vn::CommandEditorWidget::Enum;
                if (parameter.type == VariantType::ResourceRef &&
                    parameter.widget == vn::CommandEditorWidget::Default)
                    parameter.widget = vn::CommandEditorWidget::Resource;
                descriptor.parameters.push_back(std::move(parameter));
            }
            commands.push_back(std::move(descriptor));
        }

        std::vector<ui::ActionDescriptor> actions;
        std::unordered_set<std::string> actionIds;
        for (const auto& encoded : json.value("actions", nlohmann::json::array())) {
            if (!encoded.is_object()) throw std::invalid_argument("action descriptor must be an object");
            ui::ActionDescriptor descriptor;
            descriptor.id = encoded.at("id").get<std::string>();
            descriptor.label = encoded.value("displayName", descriptor.id);
            descriptor.displayName = descriptor.label;
            descriptor.description = encoded.value("description", std::string{});
            descriptor.category = encoded.value("category", std::string("Extension"));
            descriptor.origin = ui::ActionOrigin::ScriptExtension;
            descriptor.sourceId = id;
            descriptor.providerId = "script";
            const ManifestSafety safety = ReadManifestSafety(encoded, json);
            descriptor.previewSafe = safety.previewSafe;
            descriptor.deterministic = safety.deterministic;
            descriptor.seekSafe = safety.seekSafe;
            descriptor.rollbackSafe = safety.rollbackSafe;
            descriptor.destructiveInPreview = !safety.previewSafe;
            descriptor.allowAdditionalArguments = false;
            const auto reentry = ui::ParseActionReentryPolicy(
                encoded.value("reentry", std::string("allow")));
            if (descriptor.id.empty() || !reentry || !actionIds.insert(descriptor.id).second)
                throw std::invalid_argument("empty, duplicate, or invalid action id: " + descriptor.id);
            descriptor.reentryPolicy = *reentry;
            std::unordered_set<std::string> actionCapabilities;
            for (const auto& capability :
                 encoded.value("capabilities", nlohmann::json::array())) {
                if (!capability.is_string())
                    throw std::invalid_argument("action capability must be a string");
                const auto name = capability.get<std::string>();
                if (!capabilities.contains(name) ||
                    !actionCapabilities.insert(name).second)
                    throw std::invalid_argument(
                        "action capability is undeclared or duplicated: " + name);
                descriptor.capabilities.push_back(name);
            }
            for (const auto& encodedParameter :
                 encoded.value("parameters", nlohmann::json::array())) {
                if (!encodedParameter.is_object())
                    throw std::invalid_argument("action parameter must be an object");
                const auto type = ManifestType(encodedParameter.at("type").get<std::string>());
                if (!type) throw std::invalid_argument("unsupported action parameter type");
                ui::ActionArgumentDescriptor parameter;
                parameter.name = encodedParameter.at("name").get<std::string>();
                parameter.displayName = encodedParameter.value("displayName", parameter.name);
                parameter.description = encodedParameter.value("description", std::string{});
                parameter.type = *type;
                parameter.required = encodedParameter.value("required", false);
                parameter.resourceType = encodedParameter.value("resourceFilter", std::string{});
                if (encodedParameter.contains("default") && !encodedParameter["default"].is_null()) {
                    const auto value = JsonVariant(encodedParameter["default"], *type);
                    if (!value) throw std::invalid_argument("action parameter default type mismatch");
                    parameter.defaultValue = value->Clone();
                }
                const auto options = encodedParameter.contains("enum")
                                         ? encodedParameter["enum"]
                                         : nlohmann::json::array();
                if (!options.is_array()) throw std::invalid_argument("action enum must be an array");
                for (const auto& option : options) parameter.enumValues.push_back(option.get<std::string>());
                if (const auto range = encodedParameter.find("range");
                    range != encodedParameter.end() && !range->is_null()) {
                    if (!range->is_object()) throw std::invalid_argument("action range must be an object");
                    parameter.minimum = FiniteNumber(*range, "minimum");
                    parameter.maximum = FiniteNumber(*range, "maximum");
                }
                const auto hint = ManifestActionEditorHint(
                    encodedParameter.value("editorHint", std::string{}));
                if (!hint) throw std::invalid_argument("unknown action editor hint");
                parameter.editorHint = *hint;
                if (!parameter.enumValues.empty() &&
                    parameter.editorHint == ui::ActionEditorHint::Default)
                    parameter.editorHint = ui::ActionEditorHint::Enum;
                if (parameter.type == VariantType::ResourceRef &&
                    parameter.editorHint == ui::ActionEditorHint::Default)
                    parameter.editorHint = ui::ActionEditorHint::Resource;
                if (!ActionHintMatchesType(parameter.editorHint, parameter.type,
                                           !parameter.enumValues.empty()))
                    throw std::invalid_argument(
                        "action editor hint does not match parameter type");
                if (!parameter.resourceType.empty() &&
                    parameter.type != VariantType::ResourceRef)
                    throw std::invalid_argument(
                        "action resource filter requires resource parameter type");
                descriptor.arguments.push_back(std::move(parameter));
            }
            actions.push_back(std::move(descriptor));
        }

        // Text tags that move or fade glyphs ([bounce]...[/bounce]),
        // checked and compiled the way the engine's own [wave] is.
        std::vector<text::GlyphEffectDefinition> textTags;
        if (const auto tags = json.find("textTags"); tags != json.end()) {
            if (!tags->is_array() || tags->size() > 64)
                throw std::invalid_argument("textTags must be an array of at most 64 tags");
            for (const auto& encoded : *tags) {
                if (!encoded.is_object()) throw std::invalid_argument("a text tag must be an object");
                text::GlyphEffectDefinition tag;
                tag.name = encoded.at("name").get<std::string>();
                tag.source = id;
                for (const auto& encodedParameter : encoded.value("parameters", nlohmann::json::array())) {
                    if (!encodedParameter.is_object())
                        throw std::invalid_argument("a text tag parameter must be an object");
                    text::GlyphEffectParameter parameter;
                    parameter.name = encodedParameter.at("name").get<std::string>();
                    parameter.defaultValue = encodedParameter.value("default", 0.0);
                    if (const auto range = encodedParameter.find("range");
                        range != encodedParameter.end() && range->is_object()) {
                        parameter.minimum = FiniteNumber(*range, "minimum");
                        parameter.maximum = FiniteNumber(*range, "maximum");
                    }
                    tag.parameters.push_back(std::move(parameter));
                }
                tag.x = encoded.value("x", std::string{});
                tag.y = encoded.value("y", std::string{});
                tag.alpha = encoded.value("alpha", std::string{});
                textTags.push_back(std::move(tag));
            }
        }

        // The UI data it publishes (uiData): each path is defined with its
        // type's empty value until the extension sets it, so a screen bound
        // to one shows that instead of failing (PXUI2116) when the extension
        // has nothing to publish yet, such as without its data file.
        std::vector<std::pair<std::string, Variant>> uiDataDefaults;
        if (const auto uiData = json.find("uiData"); uiData != json.end() && uiData->is_object()) {
            for (const auto& [path, declared] : uiData->items()) {
                if (!path.starts_with("ext.") || path.size() <= 4 || path.size() > 256 || !declared.is_object())
                    continue;
                uiDataDefaults.emplace_back(path, UiDataDefault(declared.value("type", std::string{})));
            }
        }
        // The data files it reads (data[]) that the game lacks: it reads the
        // declared default instead and carries on, with one warning each.
        std::unordered_map<std::string, std::string> dataDefaults;
        if (const auto data = json.find("data"); data != json.end() && data->is_array()) {
            for (const auto& file : *data) {
                if (!file.is_object() || !file.contains("default")) continue;
                const auto path = file.value("path", std::string{});
                if (path.empty() || !SafeRelativePath(path) || m_impl->services.vfs->Exists(path)) continue;
                dataDefaults.emplace(path, file.at("default").dump());
            }
        }

        vn::CommandRegistry stagedCommands;
        for (const auto& descriptor : commands) {
            const Status status = stagedCommands.Register(descriptor);
            if (!status) throw std::invalid_argument(
                "command descriptor failed schema validation: " + descriptor.id);
        }
        ui::ActionCatalog stagedActions;
        for (const auto& descriptor : actions) {
            const Status status = stagedActions.Register(descriptor);
            if (!status) throw std::invalid_argument(
                "action descriptor failed schema validation: " + descriptor.id);
        }
        for (const auto& command : commandIds)
            if (m_impl->commands.contains(command))
                throw std::invalid_argument("command callback already exists: " + command);
        for (const auto& action : actionIds)
            if (m_impl->actions.contains(action))
                throw std::invalid_argument("action callback already exists: " + action);
        for (const auto& descriptor : actions) {
            if (const auto* current = ui::ActionCatalog::Global().Find(descriptor.id);
                current && !(current->origin == ui::ActionOrigin::ScriptExtension &&
                             current->sourceId == id))
                throw std::invalid_argument("action id conflicts with another source: " + descriptor.id);
        }

        stagedCommandIds = commandIds;
        stagedActionIds = actionIds;
        m_impl->declaredCommands.insert(commandIds.begin(), commandIds.end());
        m_impl->declaredActions.insert(actionIds.begin(), actionIds.end());
        for (const auto& [path, document] : dataDefaults) {
            auto warning = ScriptDiagnostic(
                "PXJS7002", "extension data file is missing: " + path,
                id + " reads " + path + ", which this game does not have; it carries on with the file's "
                "declared default. Write the file (prismatix extension data --init) and ship its folder "
                "(resourceIncludes)",
                manifestPath);
            warning.severity = diag::Severity::Warning;
            diag::Emit(std::move(warning));
            m_impl->dataDefaults.insert_or_assign(path, document);
        }
        m_impl->activeExtension = id;
        const std::string scriptPath = *resolvedEntry;
        const bool loaded = RunModuleFile(scriptPath);
        m_impl->activeExtension.clear();
        if (!loaded) throw std::runtime_error("JavaScript extension entry failed");
        for (const auto& command : commandIds)
            if (!m_impl->commands.contains(command))
                throw std::invalid_argument("command has no Engine.RegisterCommand callback: " + command);
        for (const auto& action : actionIds)
            if (!m_impl->actions.contains(action))
                throw std::invalid_argument("action has no Engine.RegisterAction callback: " + action);
        const Status actionStatus = ui::ActionCatalog::Global().ReplaceSource(
            ui::ActionOrigin::ScriptExtension, id, std::move(actions));
        if (!actionStatus) throw std::invalid_argument("action catalog rejected extension descriptors");
        stagedActionSource = true;
        m_impl->loadedActionSources.insert(id);
        const Status commandStatus =
            m_impl->Commands().ReplaceSource(id, std::move(commands));
        if (!commandStatus)
            throw std::invalid_argument("command registry rejected extension descriptors");
        stagedCommandSource = true;
        m_impl->loadedCommandSources.insert(id);
        if (const Status tagged = text::GlyphEffectRegistry::Global().ReplaceSource(id, std::move(textTags));
            !tagged)
            throw std::invalid_argument(diag::Describe(tagged.Diagnostics().front()));
        if (m_impl->services.setUiData) {
            for (const auto& [path, value] : uiDataDefaults) {
                if (m_impl->services.readUiData && m_impl->services.readUiData(path)) continue;
                (void)m_impl->services.setUiData(path, value);
            }
        }
        return true;
    } catch (const std::exception& error) {
        m_impl->activeExtension.clear();
        discardStagedCallbacks();
        m_impl->Error(manifestPath, error.what());
        return false;
    }
}

bool ScriptHost::LoadExtensionIndex(const std::string& indexPath) {
    if (!m_impl->services.vfs) return false;
    const auto text = m_impl->services.vfs->ReadText(indexPath);
    if (!text) return false;
    const auto json = nlohmann::json::parse(*text, nullptr, false);
    if (!json.is_array()) {
        m_impl->Error(indexPath, "extension index must be an array of manifest paths");
        return false;
    }
    struct Entry {
        int order = 0;
        std::string id;
        std::string path;
    };
    std::vector<Entry> entries;
    for (const auto& item : json) {
        if (!item.is_string()) {
            m_impl->Error(indexPath, "extension index contains a non-string path");
            return false;
        }
        const auto path = item.get<std::string>();
        const auto manifest = m_impl->services.vfs->ReadText(path);
        if (!manifest) return false;
        const auto decoded = nlohmann::json::parse(*manifest, nullptr, false);
        if (!decoded.is_object()) return false;
        entries.push_back({decoded.value("order", 0),
                           decoded.value("id", std::string{}), path});
    }
    std::ranges::sort(entries, {}, [](const Entry& entry) {
        return std::tie(entry.order, entry.id, entry.path);
    });
    return std::ranges::all_of(entries, [this](const Entry& entry) {
        return LoadExtensionManifest(entry.path);
    });
}

}  // namespace px::script
