#pragma once

#include "Engine/Core/Result.h"
#include "Engine/Resources/ResourceRef.h"
#include "Engine/SDK/CharacterResources.h"
#include "Engine/SDK/GameCatalogResources.h"
#include "Engine/VN/Expression/Expression.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace px::vn {

struct CatalogVariable {
    enum class Scope : std::uint8_t { Session, Profile };
    std::string name;
    int defaultValue = 0;
    Value typedDefault;
    Scope scope = Scope::Session;
    // A number's declared range (vars.<name>.percent, a meter's ends); with
    // `clamp` the Story never sets it outside.
    std::optional<double> minimum;
    std::optional<double> maximum;
    bool clamp = false;
    // The catalogue a list's items (a table's keys) are ids in.
    std::shared_ptr<const sdk::GameCatalogTable> catalog;
};
struct CatalogCharacterExpression {
    std::string id;
    std::string name;
    std::vector<std::string> aliases;
    ResourceRefValue image;
    // Message-window face; empty when the expression has none.
    std::string facePath;
};
struct CatalogCharacter {
    std::string id;
    std::string name;
    std::unordered_map<std::string, std::string> displayNames;
    std::string nameColor;
    std::optional<sdk::CharacterNameStyle> nameStyle;
    std::vector<std::string> aliases;
    std::string voiceDirectory;
    std::string defaultExpression;
    std::vector<CatalogCharacterExpression> expressions;
};
struct CatalogGalleryItem {
    std::string id;
    std::string title;
    // Resolved paths for presentation; identity is carried separately and
    // always comes from the manifest UUID.
    std::string image;
    std::string thumbnail{};
    ResourceRefValue imageReference;
    std::optional<ResourceRefValue> thumbnailReference{};
};
struct CatalogInputAction {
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
class GameCatalog {
public:
    Status LoadCanonical(
        std::string_view json,
        std::string_view projectManifest,
        const sdk::GameCatalogResourceExists& exists,
        const std::string& sourcePath = "Content/game.pxgame");
    // Replaces only Character semantics from the public characterResources
    // contract. Variables, gallery items, and input bindings stay as they are.
    Status LoadCharacterResources(
        std::string_view projectManifest,
        const sdk::CharacterResourceReadText& readText,
        const sdk::CharacterResourceExists& exists,
        bool& declared);
    [[nodiscard]] const std::vector<CatalogVariable>& Variables() const { return m_variables; }
    [[nodiscard]] const std::vector<CatalogCharacter>& Characters() const { return m_characters; }
    [[nodiscard]] const std::vector<CatalogGalleryItem>& Gallery() const { return m_gallery; }
    [[nodiscard]] const std::vector<CatalogInputAction>& InputActions() const { return m_inputActions; }
    [[nodiscard]] const CatalogCharacter* FindCharacter(std::string_view idOrName) const;
    [[nodiscard]] const CatalogCharacterExpression* FindExpression(
        const CatalogCharacter& character, std::string_view idOrName) const;
    [[nodiscard]] std::optional<ResourceRefValue> ResolveCharacterImage(
        std::string_view character, std::string_view expression = {}) const;
    [[nodiscard]] std::string CharacterDisplayName(
        std::string_view character, std::string_view locale = {}) const;
private:
    std::vector<CatalogVariable> m_variables;
    std::vector<CatalogCharacter> m_characters;
    std::vector<CatalogGalleryItem> m_gallery;
    std::vector<CatalogInputAction> m_inputActions;
};

}  // namespace px::vn
