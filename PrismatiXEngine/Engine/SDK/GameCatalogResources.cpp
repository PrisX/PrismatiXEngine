#include "Engine/SDK/GameCatalogResources.h"
#include "Engine/SDK/ResourceRules.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace px::sdk {
namespace {

constexpr std::size_t kMaxCatalogBytes = 16 * 1024 * 1024;
constexpr std::size_t kMaxEntries = 1'000'000;

using Json = nlohmann::json;

struct ProjectAsset {
    std::string id;
    std::string source;
    std::string kind;
};

void Add(GameCatalogResourcesLoadResult& result, std::string code, std::string message, const std::string& path,
         const int line = 0, std::string nodeId = {}, std::string property = {}) {
    result.diagnostics.push_back({.code = std::move(code),
                                  .message = std::move(message),
                                  .path = path,
                                  .nodeId = std::move(nodeId),
                                  .property = std::move(property),
                                  .line = line});
}

// Keys are bound by inputActions only. The message shows a catalogue that
// still has inputBindings the same keys as input actions: screen.open opens
// a screen by route, any other command is a UI command.
std::string InputBindingsMessage(const Json& bindings) {
    std::string entries;
    if (bindings.is_array()) {
        for (const auto& binding : bindings) {
            if (!binding.is_object() || entries.size() > 2048) continue;
            const auto text = [&binding](const char* key, const char* fallback) {
                const auto found = binding.find(key);
                return found != binding.end() && found->is_string() ? found->get<std::string>()
                                                                    : std::string(fallback);
            };
            const std::string command = text("command", "<command>");
            const bool hasArgument = binding.contains("argument") && binding["argument"].is_string();
            Json entry{{"context", "game"}, {"keys", Json::array({text("key", "<key>")})}};
            if (command == "screen.open" && hasArgument) {
                entry["id"] = "screen.open." + binding["argument"].get<std::string>();
                entry["route"] = binding["argument"];
            } else {
                // A UI command's action is named after the command (and its argument).
                entry["id"] = hasArgument ? command + "." + binding["argument"].get<std::string>() : command;
                entry["uiAction"] = {{"command", command}};
                if (hasArgument) entry["uiAction"]["argument"] = binding["argument"];
            }
            entries += (entries.empty() ? "" : ", ") + entry.dump();
        }
    }
    if (entries.empty())
        entries = R"({"context":"game","id":"screen.open.settings","keys":["Escape"],"route":"settings"})";
    return "inputBindings is not a GameCatalog field; keys are bound by inputActions: write \"inputActions\": [" +
           entries + "]";
}

bool ImageKind(const std::string_view kind) {
    return kind == "background" || kind == "character" || kind == "cg" ||
           kind == "uiImage";
}

bool JsonRevisionOne(const Json& manifest) {
    const auto revision = manifest.find("schemaRevision");
    if (revision == manifest.end()) return false;
    if (revision->is_number_unsigned()) {
        return revision->get<std::uint64_t>() == 1;
    }
    return revision->is_number_integer() &&
           revision->get<std::int64_t>() == 1;
}

std::optional<std::unordered_map<std::string, ProjectAsset>> ParseProjectAssets(
    GameCatalogResourcesLoadResult& result,
    const std::string_view projectManifest) {
    if (projectManifest.empty() ||
        projectManifest.size() > rules::kMaxProjectManifestBytes) {
        Add(result, "PXCAT1020",
            "Gallery ResourceRefs require a bounded project.pxproject manifest",
            "project.pxproject");
        return std::nullopt;
    }
    const Json manifest = Json::parse(projectManifest, nullptr, false);
    const auto format = manifest.is_object() ? manifest.find("format")
                                             : manifest.end();
    if (manifest.is_discarded() || !manifest.is_object() ||
        format == manifest.end() || !format->is_string() ||
        format->get_ref<const std::string&>() != "PrismatiXProject" ||
        !JsonRevisionOne(manifest)) {
        Add(result, "PXCAT1020",
            "project.pxproject must be PrismatiXProject schema revision 1",
            "project.pxproject");
        return std::nullopt;
    }
    const auto descriptors = manifest.find("assets");
    if (descriptors == manifest.end() || !descriptors->is_array() ||
        descriptors->size() > rules::kMaxProjectAssets) {
        Add(result, "PXCAT1021",
            "project.pxproject assets must be an array within the contract limit",
            "project.pxproject");
        return std::nullopt;
    }

    std::unordered_map<std::string, ProjectAsset> assets;
    std::unordered_set<std::string> sources;
    for (const auto& descriptor : *descriptors) {
        const auto id = descriptor.is_object() ? descriptor.find("id")
                                               : descriptor.end();
        const auto source = descriptor.is_object()
                                ? descriptor.find("source")
                                : descriptor.end();
        const auto kind = descriptor.is_object() ? descriptor.find("kind")
                                                 : descriptor.end();
        if (!descriptor.is_object() || id == descriptor.end() ||
            !id->is_string() || !rules::IsUuidText(id->get_ref<const std::string&>()) ||
            source == descriptor.end() || !source->is_string() ||
            !rules::IsSafeRelativeUri(source->get_ref<const std::string&>()) ||
            kind == descriptor.end() || !kind->is_string() || kind->empty()) {
            Add(result, "PXCAT1022",
                "project asset descriptors require UUID id, safe source, and kind",
                "project.pxproject");
            continue;
        }
        ProjectAsset asset{id->get<std::string>(), source->get<std::string>(),
                           kind->get<std::string>()};
        if (!sources.insert(asset.source).second) {
            Add(result, "PXCAT1023",
                "duplicate project asset source: " + asset.source,
                "project.pxproject", 0, {}, "assets");
        }
        if (!assets.emplace(asset.id, std::move(asset)).second) {
            Add(result, "PXCAT1023",
                "duplicate project asset UUID: " + id->get<std::string>(),
                "project.pxproject", 0, {}, "assets");
        }
    }
    if (!result.diagnostics.empty()) return std::nullopt;
    return assets;
}

bool ResolveGalleryReference(
    GameCatalogResourcesLoadResult& result,
    GameCatalogAssetReference& reference,
    const std::unordered_map<std::string, ProjectAsset>& assets,
    const GameCatalogResourceExists& exists, const std::string& path,
    const GameCatalogGalleryItem& item, const char* property) {
    const auto found = assets.find(reference.assetId);
    if (found == assets.end()) {
        Add(result, "PXCAT1024",
            "GalleryItem references an unknown asset UUID: " +
                reference.assetId,
            path, item.sourceLine, item.nodeId, property);
        return false;
    }
    if (!ImageKind(found->second.kind)) {
        Add(result, "PXCAT1025",
            "GalleryItem asset " + reference.assetId +
                " has incompatible kind '" + found->second.kind + "'",
            path, item.sourceLine, item.nodeId, property);
        return false;
    }
    if (!exists || !exists(found->second.source)) {
        Add(result, "PXCAT1026",
            "GalleryItem asset file is missing: " + found->second.source,
            path, item.sourceLine, item.nodeId, property);
        return false;
    }
    reference.assetPath = found->second.source;
    return true;
}

}  // namespace

GameCatalogResourcesLoadResult LoadCanonicalGameCatalogResources(
    const std::string_view text, std::string path) {
    GameCatalogResourcesLoadResult result;
    if (text.empty() || text.size() > kMaxCatalogBytes) {
        Add(result, "PXCAT1100", "Canonical GameCatalog is empty or exceeds 16 MiB", path);
        return result;
    }
    const Json root = Json::parse(text, nullptr, false);
    if (root.is_discarded() || !root.is_object()) {
        Add(result, "PXCAT1101", "Canonical GameCatalog must be a JSON object", path);
        return result;
    }
    static const std::unordered_set<std::string> allowed{
        "format", "schemaRevision", "variables", "progressionFlags", "gallery",
        "unlockables", "inputActions", "extensions", "catalogs"};
    for (auto item = root.begin(); item != root.end(); ++item) {
        if (item.key() == "inputBindings")
            Add(result, "PXCAT1116", InputBindingsMessage(item.value()), path, 0, {}, "inputBindings");
        else if (!allowed.contains(item.key()))
            Add(result, "PXCAT1102", "Unknown canonical GameCatalog field: " + item.key(), path);
    }
    try {
        const int revision = root.value("schemaRevision", 0);
        if (root.value("format", std::string{}) != "PrismatiXGame" ||
            revision != 1) {
            Add(result, "PXCAT1103", "Canonical GameCatalog format or revision is unsupported", path);
            return result;
        }
        const auto variables = root.find("variables");
        const auto gallery = root.find("gallery");
        const auto unlockables = root.find("unlockables");
        if (variables == root.end() || !variables->is_array() ||
            gallery == root.end() || !gallery->is_array() ||
            unlockables == root.end() || !unlockables->is_array() ||
            variables->size() > kMaxEntries || gallery->size() > kMaxEntries ||
            unlockables->size() > kMaxEntries) {
            Add(result, "PXCAT1104", "Canonical variables, gallery, and unlockables must be bounded arrays", path);
            return result;
        }
        std::unordered_set<std::string> variableNames;
        for (const auto& source : *variables) {
            if (!source.is_object()) {
                Add(result, "PXCAT1105", "Canonical variable must be an object", path);
                continue;
            }
            GameCatalogVariable variable;
            variable.name = source.value("name", std::string{});
            const std::string type = source.value("type", std::string{});
            const std::string scope = source.value("scope", std::string{});
            if (variable.name.empty() || !variableNames.insert(variable.name).second ||
                !source.contains("default")) {
                Add(result, "PXCAT1106", "Canonical variable identity/default is missing or duplicated", path, 0, variable.name);
                continue;
            }
            const auto& value = source["default"];
            bool valid = true;
            if (type == "boolean" && value.is_boolean()) {
                variable.type = GameCatalogVariable::Type::Boolean;
                variable.typedDefault = value.get<bool>();
                variable.defaultValue = value.get<bool>() ? 1 : 0;
            } else if (type == "integer" && value.is_number_integer()) {
                const auto integer = value.get<std::int64_t>();
                variable.type = GameCatalogVariable::Type::Integer;
                variable.typedDefault = integer;
                if (integer >= (std::numeric_limits<int>::min)() &&
                    integer <= (std::numeric_limits<int>::max)())
                    variable.defaultValue = static_cast<int>(integer);
            } else if (type == "number" && value.is_number()) {
                variable.type = GameCatalogVariable::Type::Number;
                variable.typedDefault = value.get<double>();
                variable.defaultValue = static_cast<int>(value.get<double>());
            } else if (type == "string" && value.is_string()) {
                variable.type = GameCatalogVariable::Type::String;
                variable.typedDefault = value.get<std::string>();
            } else if ((type == "list" && value.is_array()) || (type == "table" && value.is_object())) {
                // Items and values are text or numbers; at most 10000.
                const auto item = [](const Json& entry) -> std::optional<GameCatalogVariable::Item> {
                    if (entry.is_number_integer()) return entry.get<std::int64_t>();
                    if (entry.is_number()) return entry.get<double>();
                    if (entry.is_string()) return entry.get<std::string>();
                    return std::nullopt;
                };
                variable.type = type == "list" ? GameCatalogVariable::Type::List : GameCatalogVariable::Type::Table;
                valid = value.size() <= 10'000;
                for (auto entry = value.begin(); valid && entry != value.end(); ++entry) {
                    const auto converted = item(*entry);
                    if (!converted) valid = false;
                    else if (type == "list") variable.listDefault.push_back(*converted);
                    else variable.tableDefault.emplace_back(entry.key(), *converted);
                }
            } else {
                valid = false;
            }
            if (scope == "session") {
                variable.scope = GameCatalogVariable::Scope::Session;
                variable.persistent = false;
            } else if (scope == "profile") {
                variable.scope = GameCatalogVariable::Scope::Profile;
                variable.persistent = true;
            } else {
                valid = false;
            }
            // A range belongs to a number: both ends finite, minimum <= maximum,
            // and a clamped variable starts inside it.
            const bool numeric = variable.type == GameCatalogVariable::Type::Integer ||
                                 variable.type == GameCatalogVariable::Type::Number;
            const auto bound = [&](const char* key, std::optional<double>& into) {
                const auto found = source.find(key);
                if (found == source.end()) return true;
                if (!numeric || !found->is_number() || !std::isfinite(found->get<double>())) return false;
                into = found->get<double>();
                return true;
            };
            bool ranged = bound("minimum", variable.minimum) && bound("maximum", variable.maximum);
            if (const auto clamp = source.find("clamp"); clamp != source.end()) {
                if (!clamp->is_boolean() || !numeric) ranged = false;
                else variable.clamp = clamp->get<bool>();
            }
            if (variable.minimum && variable.maximum && *variable.minimum > *variable.maximum) ranged = false;
            if (const auto catalog = source.find("catalog"); catalog != source.end()) {
                if (!catalog->is_string() || catalog->get_ref<const std::string&>().empty() ||
                    (variable.type != GameCatalogVariable::Type::List &&
                     variable.type != GameCatalogVariable::Type::Table)) {
                    Add(result, "PXCAT1125", "Canonical variable catalog names a catalogue for a list or table",
                        path, 0, variable.name);
                    continue;
                }
                variable.catalog = catalog->get<std::string>();
            }
            if (variable.clamp && !variable.minimum && !variable.maximum) ranged = false;
            if (!ranged) {
                Add(result, "PXCAT1124",
                    "Canonical variable range needs a number with minimum <= maximum (clamp needs a bound)",
                    path, 0, variable.name);
                continue;
            }
            if (!valid) {
                Add(result, "PXCAT1107", "Canonical variable default does not match type or scope", path, 0, variable.name);
                continue;
            }
            result.document.variables.push_back(std::move(variable));
        }
        // Catalogues: id -> {records: [{id, name, description, picture, fields}]}.
        if (const auto catalogs = root.find("catalogs"); catalogs != root.end()) {
            const auto readText = [](const Json& value, GameCatalogText& into) {
                if (value.is_string()) {
                    into.emplace_back("", value.get<std::string>());
                    return true;
                }
                if (!value.is_object() || value.empty()) return false;
                for (auto entry = value.begin(); entry != value.end(); ++entry) {
                    if (!entry.value().is_string()) return false;
                    into.emplace_back(entry.key(), entry.value().get<std::string>());
                }
                return true;
            };
            bool valid = catalogs->is_object() && catalogs->size() <= 256;
            for (auto table = valid ? catalogs->begin() : catalogs->end(); valid && table != catalogs->end(); ++table) {
                const auto records = table->is_object() ? table->find("records") : table->end();
                if (!table->is_object() || records == table->end() || !records->is_array() ||
                    records->size() > kMaxEntries) {
                    valid = false;
                    break;
                }
                GameCatalogTable catalog{.id = table.key()};
                std::unordered_set<std::string> ids;
                for (const auto& source : *records) {
                    GameCatalogRecord record;
                    record.id = source.is_object() ? source.value("id", std::string{}) : std::string{};
                    if (record.id.empty() || !ids.insert(record.id).second) {
                        valid = false;
                        break;
                    }
                    if (const auto name = source.find("name"); name != source.end() && !readText(*name, record.name))
                        valid = false;
                    if (const auto about = source.find("description");
                        about != source.end() && !readText(*about, record.description))
                        valid = false;
                    if (const auto picture = source.find("picture"); picture != source.end()) {
                        if (!picture->is_string()) valid = false;
                        else record.picture = picture->get<std::string>();
                    }
                    if (const auto fields = source.find("fields"); fields != source.end()) {
                        if (!fields->is_object() || fields->size() > 64) valid = false;
                        for (auto field = fields->is_object() ? fields->begin() : fields->end();
                             valid && field != fields->end(); ++field) {
                            const auto& value = field.value();
                            GameCatalogField entry{.name = field.key(), .value = false};
                            if (value.is_boolean()) entry.value = value.get<bool>();
                            else if (value.is_number()) entry.value = value.get<double>();
                            else if (value.is_string()) entry.value = value.get<std::string>();
                            else {
                                GameCatalogText localised;
                                if (!readText(value, localised)) valid = false;
                                entry.value = std::move(localised);
                            }
                            record.fields.push_back(std::move(entry));
                        }
                    }
                    if (!valid) break;
                    catalog.records.push_back(std::move(record));
                }
                result.document.catalogs.push_back(std::move(catalog));
            }
            if (!valid)
                Add(result, "PXCAT1126",
                    "Canonical catalogs map ids to {records}: each record a unique id, its name and description "
                    "text or text per language, a picture path and free fields",
                    path);
        }
        for (const auto& variable : result.document.variables)
            if (!variable.catalog.empty() &&
                std::none_of(result.document.catalogs.begin(), result.document.catalogs.end(),
                             [&variable](const GameCatalogTable& table) { return table.id == variable.catalog; }))
                Add(result, "PXCAT1125", "Canonical variable names a catalogue the game does not have: " +
                    variable.catalog, path, 0, variable.name);
        const auto readReference = [&](const Json& source,
                                       GameCatalogAssetReference& reference,
                                       const std::string& itemId,
                                       const char* property) {
            if (!source.is_object() || !source.contains("id") ||
                !source["id"].is_string()) {
                Add(result, "PXCAT1108", "Canonical gallery reference requires a stable asset id", path, 0, itemId, property);
                return false;
            }
            reference.assetId = source["id"].get<std::string>();
            reference.assetPath = source.value("path", std::string{});
            if (!rules::IsUuidText(reference.assetId) ||
                (!reference.assetPath.empty() && !rules::IsSafeRelativeUri(reference.assetPath))) {
                Add(result, "PXCAT1108", "Canonical gallery reference identity/path is invalid", path, 0, itemId, property);
                return false;
            }
            return true;
        };
        std::unordered_set<std::string> galleryIds;
        for (const auto& source : *gallery) {
            if (!source.is_object()) {
                Add(result, "PXCAT1109", "Canonical gallery item must be an object", path);
                continue;
            }
            GameCatalogGalleryItem item;
            item.id = source.value("id", std::string{});
            item.title = source.value("title", std::string{});
            if (item.id.empty() || !galleryIds.insert(item.id).second ||
                !source.contains("image") ||
                !readReference(source["image"], item.image, item.id, "image")) {
                Add(result, "PXCAT1110", "Canonical gallery identity/image is missing or duplicated", path, 0, item.id);
                continue;
            }
            if (source.contains("thumbnail")) {
                GameCatalogAssetReference thumbnail;
                if (!readReference(source["thumbnail"], thumbnail, item.id, "thumbnail")) continue;
                item.thumbnail = std::move(thumbnail);
            }
            result.document.gallery.push_back(std::move(item));
        }
        if (const auto flags = root.find("progressionFlags"); flags != root.end()) {
            if (!flags->is_array() || flags->size() > kMaxEntries) {
                Add(result, "PXCAT1111", "progressionFlags must be a bounded array", path);
            } else {
                std::unordered_set<std::string> identities;
                for (const auto& flag : *flags) {
                    if (!flag.is_string() || flag.get<std::string>().empty() ||
                        !identities.insert(flag.get<std::string>()).second) {
                        Add(result, "PXCAT1111", "progressionFlags contains an invalid or duplicate identity", path);
                        continue;
                    }
                    result.document.progressionFlags.push_back(flag.get<std::string>());
                }
            }
        }
        std::unordered_set<std::string> unlockIds;
        for (const auto& source : *unlockables) {
            if (!source.is_object()) {
                Add(result, "PXCAT1112", "Canonical unlockable must be an object", path);
                continue;
            }
            GameCatalogUnlockable unlockable;
            unlockable.id = source.value("id", std::string{});
            unlockable.kind = source.value("kind", std::string{});
            unlockable.condition = source.value("condition", std::string{});
            unlockable.payloadJson = source.contains("payload") ? source["payload"].dump() : "null";
            if (unlockable.id.empty() || unlockable.kind.empty() ||
                unlockable.condition.empty() || !unlockIds.insert(unlockable.id).second) {
                Add(result, "PXCAT1113", "Canonical unlockable is invalid or duplicated", path, 0, unlockable.id);
                continue;
            }
            result.document.unlockables.push_back(std::move(unlockable));
        }
        if (const auto actions = root.find("inputActions"); actions != root.end()) {
            if (!actions->is_array() || actions->size() > 1024) {
                Add(result, "PXCAT1118", "inputActions must be an array of at most 1024 actions", path);
            } else {
                const auto identifier = [](const std::string_view value, const std::size_t limit) {
                    if (value.empty() || value.size() > limit) return false;
                    for (std::size_t index = 0; index < value.size(); ++index) {
                        const char ch = value[index];
                        const bool alphaNumeric = (ch >= 'A' && ch <= 'Z') ||
                            (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9');
                        if (!alphaNumeric && (index == 0 || (ch != '.' && ch != '_' && ch != '-')))
                            return false;
                    }
                    return true;
                };
                std::unordered_set<std::string> ids;
                for (const auto& source : *actions) {
                    if (!source.is_object()) {
                        Add(result, "PXCAT1118", "input action must be an object", path);
                        continue;
                    }
                    static const std::unordered_set<std::string> actionFields{
                        "id", "context", "keys", "wheel", "route", "uiAction"};
                    std::string unknownField;
                    for (auto field = source.begin(); field != source.end(); ++field)
                        if (!actionFields.contains(field.key())) {
                            unknownField = field.key();
                            break;
                        }
                    if (!unknownField.empty()) {
                        Add(result, "PXCAT1122", "Unknown input action field: " + unknownField, path);
                        continue;
                    }
                    GameCatalogInputAction action;
                    action.id = source.value("id", std::string{});
                    action.context = source.value("context", std::string{});
                    action.route = source.value("route", std::string{});
                    if (!identifier(action.id, 256) || !identifier(action.context, 128) ||
                        (source.contains("route") && !identifier(action.route, 256)) ||
                        (!action.route.empty() && action.context != "game") ||
                        !ids.insert(action.id).second) {
                        Add(result, "PXCAT1119", "input action has an invalid or duplicate id, context, or route", path, 0, action.id);
                        continue;
                    }
                    if (const auto uiAction = source.find("uiAction"); uiAction != source.end()) {
                        if (!uiAction->is_object() ||
                            !uiAction->contains("command") ||
                            !(*uiAction)["command"].is_string() ||
                            (uiAction->size() != 1 && uiAction->size() != 2) ||
                            (uiAction->size() == 2 && !uiAction->contains("argument"))) {
                            Add(result, "PXCAT1123", "UI action requires a command", path, 0, action.id);
                            continue;
                        }
                        action.uiCommand = (*uiAction)["command"].get<std::string>();
                        if (!identifier(action.uiCommand, 256) || !action.route.empty() ||
                            (uiAction->contains("argument") &&
                             (!(*uiAction)["argument"].is_string() ||
                              (*uiAction)["argument"].get_ref<const std::string&>().size() > 4096))) {
                            Add(result, "PXCAT1123", "UI action command or argument is invalid or conflicts with route", path, 0, action.id);
                            continue;
                        }
                        if (uiAction->contains("argument"))
                            action.uiArgument = (*uiAction)["argument"].get<std::string>();
                    }
                    if (const auto keys = source.find("keys"); keys != source.end()) {
                        if (!keys->is_array() || keys->size() > 32) {
                            Add(result, "PXCAT1120", "input action keys must contain 0 to 32 names", path, 0, action.id);
                            continue;
                        }
                        action.keysSpecified = true;
                        std::unordered_set<std::string> names;
                        bool valid = true;
                        for (const auto& key : *keys) {
                            if (!key.is_string()) { valid = false; break; }
                            auto name = key.get<std::string>();
                            if (name.empty() || name.size() > 128 || !names.insert(name).second) {
                                valid = false;
                                break;
                            }
                            action.keys.push_back(std::move(name));
                        }
                        if (!valid) {
                            Add(result, "PXCAT1120", "input action contains an invalid or duplicate key name", path, 0, action.id);
                            continue;
                        }
                    }
                    if (const auto wheel = source.find("wheel"); wheel != source.end()) {
                        if (!wheel->is_object() || !wheel->contains("direction") ||
                            !(*wheel)["direction"].is_string() ||
                            wheel->size() > (wheel->contains("threshold") ? 2 : 1)) {
                            Add(result, "PXCAT1121", "input action wheel must declare a direction and optional threshold", path, 0, action.id);
                            continue;
                        }
                        action.wheelDirection = (*wheel)["direction"].get<std::string>();
                        if (action.wheelDirection != "up" && action.wheelDirection != "down" &&
                            action.wheelDirection != "none") {
                            Add(result, "PXCAT1121", "input action wheel direction must be up, down, or none", path, 0, action.id);
                            continue;
                        }
                        if (const auto threshold = wheel->find("threshold");
                            threshold != wheel->end()) {
                            if (!threshold->is_number() ||
                                threshold->get<double>() < 0.0 ||
                                threshold->get<double>() > 100.0 ||
                                action.wheelDirection == "none") {
                                Add(result, "PXCAT1121", "input action wheel threshold must be 0..100 for up or down", path, 0, action.id);
                                continue;
                            }
                            action.wheelThreshold = threshold->get<float>();
                        }
                    }
                    result.document.inputActions.push_back(std::move(action));
                }
            }
        }
    } catch (const Json::exception& error) {
        Add(result, "PXCAT1114", std::string("Canonical GameCatalog field has the wrong type: ") + error.what(), path);
    }
    return result;
}

GameCatalogResourcesLoadResult ResolveGameCatalogGalleryResources(
    GameCatalogResourcesDocument document,
    const std::string_view projectManifest,
    const GameCatalogResourceExists& exists, std::string path) {
    GameCatalogResourcesLoadResult result;
    result.document = std::move(document);
    auto assets = ParseProjectAssets(result, projectManifest);
    if (!assets) return result;
    for (auto& item : result.document.gallery) {
        (void)ResolveGalleryReference(result, item.image, *assets, exists, path,
                                      item, "image");
        if (item.thumbnail) {
            (void)ResolveGalleryReference(result, *item.thumbnail, *assets,
                                          exists, path, item, "thumbnail");
        }
    }
    return result;
}

}  // namespace px::sdk
