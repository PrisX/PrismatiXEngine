#include "Engine/VN/GameCatalog.h"

#include "Engine/Diagnostics/Diagnostic.h"

#include <unordered_map>
#include <unordered_set>

namespace px::vn {
namespace {
diag::Diagnostic CatalogError(std::string code,std::string message,const std::string& path={}){
    diag::Diagnostic d{.severity = diag::Severity::Error,
                       .code = std::move(code),
                       .category = "VN.GameCatalog",
                       .message = std::move(message)};
    d.source.path = path;
    diag::Emit(d);
    return d;
}
Value CatalogScalar(const sdk::GameCatalogVariable& variable) {
    const auto item = [](const sdk::GameCatalogVariable::Item& value) {
        return std::visit([](const auto& entry) -> Value { return Value(entry); }, value);
    };
    if (variable.type == sdk::GameCatalogVariable::Type::List) {
        VariantArray list;
        for (const auto& entry : variable.listDefault) list.push_back(item(entry));
        return Value(std::move(list));
    }
    if (variable.type == sdk::GameCatalogVariable::Type::Table) {
        VariantObject table;
        for (const auto& [key, entry] : variable.tableDefault) table.emplace(key, item(entry));
        return Value(std::move(table));
    }
    return std::visit([](const auto& value) -> Value { return Value(value); },
                      variable.typedDefault);
}
}

Status GameCatalog::LoadCanonical(
    const std::string_view json, const std::string_view projectManifest,
    const sdk::GameCatalogResourceExists& exists,
    const std::string& sourcePath) {
    auto loaded = sdk::LoadCanonicalGameCatalogResources(json, sourcePath);
    if (loaded.Valid() && !loaded.document.gallery.empty()) {
        loaded = sdk::ResolveGameCatalogGalleryResources(
            std::move(loaded.document), projectManifest, exists, sourcePath);
    }
    if (!loaded.Valid()) {
        std::vector<diag::Diagnostic> diagnostics;
        for (const auto& source : loaded.diagnostics) {
            diag::Diagnostic diagnostic{.severity = diag::Severity::Error,
                                        .code = source.code,
                                        .category = "VN.GameCatalogResources",
                                        .message = source.message};
            diagnostic.source.path = source.path;
            diagnostic.source.nodeId = source.nodeId;
            diagnostic.source.property = source.property;
            diag::Emit(diagnostic);
            diagnostics.push_back(std::move(diagnostic));
        }
        return Status::Fail(std::move(diagnostics));
    }
    std::unordered_map<std::string, std::shared_ptr<const sdk::GameCatalogTable>> catalogs;
    for (auto& table : loaded.document.catalogs)
        catalogs.emplace(table.id, std::make_shared<const sdk::GameCatalogTable>(table));
    std::vector<CatalogVariable> variables;
    for (const auto& source : loaded.document.variables) {
        variables.push_back({
            source.name, source.defaultValue, CatalogScalar(source),
            source.scope == sdk::GameCatalogVariable::Scope::Profile
                ? CatalogVariable::Scope::Profile
                : CatalogVariable::Scope::Session,
            source.minimum, source.maximum, source.clamp,
            source.catalog.empty() ? nullptr : catalogs[source.catalog]});
    }
    std::vector<CatalogGalleryItem> gallery;
    for (const auto& source : loaded.document.gallery) {
        const auto imageId = Uuid::Parse(source.image.assetId);
        if (!imageId) return Status::Fail(CatalogError("PXCAT1099", "Gallery image UUID is invalid", sourcePath));
        CatalogGalleryItem item{.id = source.id, .title = source.title,
                                .image = source.image.assetPath,
                                .imageReference = {*imageId, source.image.assetPath}};
        if (source.thumbnail) {
            const auto thumbnailId = Uuid::Parse(source.thumbnail->assetId);
            if (!thumbnailId) return Status::Fail(CatalogError("PXCAT1099", "Gallery thumbnail UUID is invalid", sourcePath));
            item.thumbnail = source.thumbnail->assetPath;
            item.thumbnailReference = ResourceRefValue{*thumbnailId, source.thumbnail->assetPath};
        }
        gallery.push_back(std::move(item));
    }
    m_variables = std::move(variables);
    m_gallery = std::move(gallery);
    m_inputActions.clear();
    for (const auto& source : loaded.document.inputActions)
        m_inputActions.push_back({source.id, source.context, source.keys,
                                  source.keysSpecified, source.route,
                                  source.wheelDirection, source.wheelThreshold,
                                  source.uiCommand, source.uiArgument});
    return Status::Ok();
}

Status GameCatalog::LoadCharacterResources(
    const std::string_view projectManifest,
    const sdk::CharacterResourceReadText& readText,
    const sdk::CharacterResourceExists& exists,
    bool& declared) {
    const auto loaded =
        sdk::LoadCharacterResources(projectManifest, readText, exists);
    declared = loaded.declared;
    if (!loaded.diagnostics.empty()) {
        std::vector<diag::Diagnostic> diagnostics;
        diagnostics.reserve(loaded.diagnostics.size());
        for (const auto& source : loaded.diagnostics) {
            diag::Diagnostic diagnostic{
                .severity = diag::Severity::Error,
                .code = source.code,
                .category = "VN.CharacterResources",
                .message = source.message};
            diagnostic.source.path = source.path;
            diagnostic.source.nodeId = source.characterId;
            diagnostic.source.property = source.expressionId;
            diag::Emit(diagnostic);
            diagnostics.push_back(std::move(diagnostic));
        }
        return Status::Fail(std::move(diagnostics));
    }
    if (!declared) return Status::Ok();

    std::vector<CatalogCharacter> characters;
    characters.reserve(loaded.document.characters.size());
    for (const auto& source : loaded.document.characters) {
        CatalogCharacter character;
        character.id = source.id;
        character.name = source.displayName;
        character.displayNames = source.displayNames;
        character.nameColor = source.nameColor;
        character.nameStyle = source.nameStyle;
        character.aliases = source.aliases;
        character.voiceDirectory = source.voiceDirectory;
        character.defaultExpression =
            source.defaultExpressionId.value_or(std::string{});
        character.expressions.reserve(source.expressions.size());
        for (const auto& expression : source.expressions) {
            const auto assetId = Uuid::Parse(expression.assetId);
            if (!assetId) {
                return Status::Fail(CatalogError(
                    "PXCHAR1099",
                    "validated characterResources asset UUID could not be converted",
                    expression.assetPath));
            }
            character.expressions.push_back(
                {.id = expression.id,
                 .name = expression.name,
                 .aliases = expression.aliases,
                 .image = ResourceRefValue{*assetId, expression.assetPath},
                 .facePath = expression.faceAssetPath.value_or(std::string{})});
        }
        characters.push_back(std::move(character));
    }
    m_characters = std::move(characters);
    return Status::Ok();
}

const CatalogCharacter* GameCatalog::FindCharacter(const std::string_view idOrName) const{
    for(const auto& character:m_characters) {
        if(character.id==idOrName||character.name==idOrName)return &character;
        for(const auto& alias:character.aliases)if(alias==idOrName)return &character;
    }
    return nullptr;
}

const CatalogCharacterExpression* GameCatalog::FindExpression(
    const CatalogCharacter& character,const std::string_view idOrName) const{
    for(const auto& expression:character.expressions) {
        if(expression.id==idOrName||expression.name==idOrName)return &expression;
        for(const auto& alias:expression.aliases)if(alias==idOrName)return &expression;
    }
    return nullptr;
}

std::optional<ResourceRefValue> GameCatalog::ResolveCharacterImage(
    const std::string_view characterId,const std::string_view expressionId) const{
    const auto* character=FindCharacter(characterId);if(!character)return std::nullopt;
    const std::string_view selected=expressionId.empty()?std::string_view(character->defaultExpression):expressionId;
    const auto* expression=FindExpression(*character,selected);if(!expression)return std::nullopt;
    return expression->image;
}

std::string GameCatalog::CharacterDisplayName(const std::string_view characterId,
                                              const std::string_view locale) const {
    const auto* character = FindCharacter(characterId);
    if (!character) return std::string(characterId);
    if (!locale.empty()) {
        const auto localized = character->displayNames.find(std::string(locale));
        if (localized != character->displayNames.end()) return localized->second;
    }
    return character->name.empty() ? character->id : character->name;
}

}  // namespace px::vn
