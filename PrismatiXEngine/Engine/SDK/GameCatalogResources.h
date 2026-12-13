#pragma once

#include "Engine/SDK/ContractVersions.h"

#include <functional>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include <variant>

namespace px::sdk {

struct GameCatalogResourceDiagnostic {
    std::string code;
    std::string message;
    std::string path;
    std::string nodeId;
    std::string property;
    int line = 0;
};

struct GameCatalogVariable {
    std::string nodeId;
    std::string name;
    int defaultValue = 0;
    bool persistent = false;
    // List and Table: Story [var x=[]] and [var x={}].
    enum class Type : std::uint8_t { Boolean, Integer, Number, String, List, Table };
    enum class Scope : std::uint8_t { Session, Profile };
    Type type = Type::Integer;
    Scope scope = Scope::Session;
    std::variant<bool, std::int64_t, double, std::string> typedDefault =
        std::int64_t{0};
    // A list's items or a table's entries (by key), each text or a number.
    using Item = std::variant<std::int64_t, double, std::string>;
    std::vector<Item> listDefault;
    std::vector<std::pair<std::string, Item>> tableDefault;
    // A number's declared range ([var hp=50 min=0 max=100]): a meter's ends
    // and vars.<name>.percent; with `clamp` every value set is kept inside.
    std::optional<double> minimum;
    std::optional<double> maximum;
    bool clamp = false;
    // A list or table of a catalogue's item ids ([var bag=[] catalog=items]):
    // screens show each item's catalogue record.
    std::string catalog;
};

// Text in one language or one per language: locale ("" for any) -> text.
using GameCatalogText = std::vector<std::pair<std::string, std::string>>;

// One record of a project catalogue (game.pxgame `catalogs`): an item, a
// place, a person. Free fields are text, a number, a flag or text per language.
struct GameCatalogField {
    std::string name;
    std::variant<bool, double, std::string, GameCatalogText> value;
};
struct GameCatalogRecord {
    std::string id;
    GameCatalogText name;
    GameCatalogText description;
    std::string picture;  // a project picture path, shipped with the game
    std::vector<GameCatalogField> fields;
};
struct GameCatalogTable {
    std::string id;
    std::vector<GameCatalogRecord> records;
};

struct GameCatalogAssetReference {
    std::string assetId;
    std::string assetPath;
};

struct GameCatalogGalleryItem {
    std::string nodeId;
    std::string id;
    std::string title;
    GameCatalogAssetReference image;
    std::optional<GameCatalogAssetReference> thumbnail;
    int sourceLine = 0;
};

struct GameCatalogInputAction {
    std::string id;
    std::string context;
    std::vector<std::string> keys;
    bool keysSpecified = false;
    std::string route;
    std::string wheelDirection;
    float wheelThreshold = 0.0f;
    std::string uiCommand;
    std::string uiArgument;
};

struct GameCatalogUnlockable {
    std::string id;
    std::string kind;
    std::string condition;
    std::string payloadJson;
};

struct GameCatalogResourcesDocument {
    std::string documentId;
    std::vector<GameCatalogVariable> variables;
    std::vector<GameCatalogGalleryItem> gallery;
    std::vector<GameCatalogInputAction> inputActions;
    std::vector<std::string> progressionFlags;
    std::vector<GameCatalogUnlockable> unlockables;
    std::vector<GameCatalogTable> catalogs;
};

struct GameCatalogResourcesLoadResult {
    GameCatalogResourcesDocument document;
    std::vector<GameCatalogResourceDiagnostic> diagnostics;

    [[nodiscard]] bool Valid() const { return diagnostics.empty(); }
};

using GameCatalogResourceExists =
    std::function<bool(std::string_view uri)>;

// Loads the canonical PrismatiXGame JSON document used by packages.
[[nodiscard]] GameCatalogResourcesLoadResult LoadCanonicalGameCatalogResources(
    std::string_view json,
    std::string path = "Content/game.pxgame");

// Resolves UUID-authoritative GalleryItem references through the project
// manifest and validates image kind and file availability. The manifest path
// replaces the serialized path hint after relocation; callers never trust the
// hint as identity. PreviewHost, Player, and Packager share this boundary.
[[nodiscard]] GameCatalogResourcesLoadResult ResolveGameCatalogGalleryResources(
    GameCatalogResourcesDocument document,
    std::string_view projectManifest,
    const GameCatalogResourceExists& exists,
    std::string path = "Content/game.pxgame");

}  // namespace px::sdk
