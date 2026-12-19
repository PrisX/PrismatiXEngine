#include "Engine/UI/StoryVariableData.h"

#include "Engine/Text/LanguageTag.h"
#include "Engine/UI/Binding.h"
#include "Engine/UI/GalgameUI.h"
#include "Engine/VN/GameCatalog.h"
#include "Engine/VN/Runtime/VariableStore.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>
#include <type_traits>
#include <variant>
#include <utility>

namespace px::ui {
namespace {

bool IsCollection(const Variant& value) { return value.AsArray() || value.AsObject(); }

// Text in the player's language: the locale, its language, any language,
// English, else the first given.
std::string Pick(const sdk::GameCatalogText& texts, const std::string& locale) {
    if (texts.empty()) return {};
    const std::string tag = language::Lower(locale);
    const std::string base = tag.substr(0, tag.find('-'));
    for (const std::string& wanted : {tag, base, std::string{}, std::string("en")})
        for (const auto& [key, text] : texts)
            if (language::Lower(key) == wanted) return text;
    for (const auto& [key, text] : texts)
        if (language::Lower(key).substr(0, language::Lower(key).find('-')) == base) return text;
    return texts.front().second;
}

const sdk::GameCatalogRecord* Record(const sdk::GameCatalogTable* catalog, const Variant& id) {
    if (!catalog) return nullptr;
    std::string key;
    if (const auto* text = id.TryGet<std::string>()) key = *text;
    else if (const auto* integer = id.TryGet<std::int64_t>()) key = std::to_string(*integer);
    else return nullptr;
    for (const auto& record : catalog->records)
        if (record.id == key) return &record;
    return nullptr;
}

// An item's catalogue record as a list item carries it: id, name,
// description, picture (and hasPicture) and its free fields under `fields`.
void AddRecord(VariantObject& item, const sdk::GameCatalogRecord* record, const std::string& id,
               const std::string& locale) {
    item.insert_or_assign("id", Variant(id));
    const std::string name = record ? Pick(record->name, locale) : std::string{};
    item.insert_or_assign("name", Variant(name.empty() ? id : name));
    item.insert_or_assign("description", Variant(record ? Pick(record->description, locale) : std::string{}));
    item.insert_or_assign("picture", Variant(record ? record->picture : std::string{}));
    item.insert_or_assign("hasPicture", Variant(record && !record->picture.empty()));
    item.insert_or_assign("known", Variant(record != nullptr));
    VariantObject fields;
    if (record)
        for (const auto& field : record->fields)
            fields.insert_or_assign(field.name, std::visit([&locale](const auto& value) -> Variant {
                using T = std::decay_t<decltype(value)>;
                if constexpr (std::is_same_v<T, sdk::GameCatalogText>) return Variant(Pick(value, locale));
                else return Variant(value);
            }, field.value));
    item.insert_or_assign("fields", Variant(std::move(fields)));
}

std::string ItemId(const Variant& value) {
    if (const auto* text = value.TryGet<std::string>()) return *text;
    if (const auto* integer = value.TryGet<std::int64_t>()) return std::to_string(*integer);
    return vn::VariableStore::CollectionText(Variant(VariantArray{value.Clone()}));
}

// What a screen binds for a Story list or table: `items` (each with `key`,
// `text` and `value`, for an ItemsPlaced/list control); with a catalogue,
// each also carries its record and `text` is its name.
Variant CollectionItems(const Variant& value, const sdk::GameCatalogTable* catalog, const std::string& locale) {
    VariantArray items;
    if (const auto* list = value.AsArray()) {
        for (std::size_t index = 0; index < list->size(); ++index) {
            VariantObject item{{"key", Variant(static_cast<std::int64_t>(index + 1))},
                               {"text", Variant(vn::VariableStore::CollectionText(
                                            Variant(VariantArray{(*list)[index].Clone()})))},
                               {"value", (*list)[index].Clone()}};
            if (catalog) {
                const std::string id = ItemId((*list)[index]);
                AddRecord(item, Record(catalog, (*list)[index]), id, locale);
                item.insert_or_assign("text", item.at("name").Clone());
            }
            items.push_back(Variant(std::move(item)));
        }
    } else if (const auto* table = value.AsObject()) {
        for (const auto& [key, entry] : *table) {
            VariantObject item{{"key", Variant(key)}, {"text", Variant(key)}, {"value", entry.Clone()}};
            if (catalog) {
                AddRecord(item, Record(catalog, Variant(key)), key, locale);
                item.insert_or_assign("text", item.at("name").Clone());
            }
            items.push_back(Variant(std::move(item)));
        }
    }
    return Variant(std::move(items));
}

// A catalogued list or table as text: its items' names (a table's
// "name: value"), joined as the language joins a list.
std::string CatalogText(const Variant& value, const sdk::GameCatalogTable& catalog, const std::string& locale,
                        const vn::VariableStore& store) {
    const std::string separator(vn::VariableStore::ListSeparatorFor(locale));
    std::string text;
    const auto add = [&](const std::string& part) {
        if (!text.empty()) text += separator;
        text += part;
    };
    const auto nameOf = [&](const Variant& id) {
        const auto* record = Record(&catalog, id);
        const std::string name = record ? Pick(record->name, locale) : std::string{};
        return name.empty() ? ItemId(id) : name;
    };
    if (const auto* list = value.AsArray())
        for (const auto& entry : *list) add(nameOf(entry));
    else if (const auto* table = value.AsObject())
        for (const auto& [key, entry] : *table) add(nameOf(Variant(key)) + ": " + store.ValueText(entry));
    return text;
}

std::optional<double> Number(const Variant& value) {
    if (const auto* number = value.TryGet<double>()) return *number;
    if (const auto* integer = value.TryGet<std::int64_t>()) return static_cast<double>(*integer);
    if (const auto* flag = value.TryGet<bool>()) return *flag ? 1.0 : 0.0;
    return std::nullopt;
}

// A scalar as a screen binds it: every number a Number, so a ProgressBar
// and a formatter take it whether the Story holds 3 or 3.5.
Variant ScalarData(const Variant& value) {
    if (const auto* integer = value.TryGet<std::int64_t>()) return Variant(static_cast<double>(*integer));
    return value.Clone();
}

void PutData(GalgameUI& ui, const std::string& path, const Variant& value) {
    if (!ui.HasUiData(path)) (void)ui.DefineUiData(path, value.Clone());
    else (void)ui.UpdateUiData(path, value);
}

std::string ChangeText(const Variant& before, const Variant& after) {
    const auto from = Number(before);
    const auto to = Number(after);
    if (!from || !to || before.TryGet<bool>()) return {};
    const double delta = *to - *from;
    std::string text = std::floor(delta) == delta && std::abs(delta) < 9.0e15
                           ? std::to_string(static_cast<std::int64_t>(delta))
                           : std::to_string(delta);
    return delta > 0 ? "+" + text : text;
}

void ReplaceAll(std::string& text, const std::string_view from, const std::string& to) {
    for (std::size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size()))
        text.replace(at, from.size(), to);
}

}  // namespace

bool StoryVariableData::ConfigureNotices(const nlohmann::json& settings, std::string& error) {
    m_notices.clear();
    const auto found = settings.find("player.variableNotices");
    if (found == settings.end()) return true;
    if (!found->is_object()) {
        error = "player.variableNotices must map variable names to a notice";
        return false;
    }
    for (auto entry = found->begin(); entry != found->end(); ++entry) {
        Notice notice;
        const nlohmann::json& spec = entry.value();
        const nlohmann::json* text = &spec;
        if (spec.is_object() && spec.contains("text")) {
            text = &spec["text"];
            const std::string when = spec.value("when", std::string("change"));
            if (when == "increase") notice.when = Notice::When::Increase;
            else if (when == "decrease") notice.when = Notice::When::Decrease;
            else if (when != "change") {
                error = "player.variableNotices." + entry.key() + ".when must be change, increase or decrease";
                return false;
            }
        }
        if (text->is_string()) notice.text.emplace("", text->get<std::string>());
        else if (text->is_object()) {
            for (auto localized = text->begin(); localized != text->end(); ++localized)
                if (localized.value().is_string())
                    notice.text.emplace(language::Lower(localized.key()), localized.value().get<std::string>());
        }
        if (notice.text.empty()) {
            error = "player.variableNotices." + entry.key() + " needs a text (a string, or one per language)";
            return false;
        }
        m_notices.insert_or_assign(entry.key(), std::move(notice));
    }
    return true;
}

void StoryVariableData::Publish(GalgameUI& ui, const std::vector<vn::CatalogVariable>& variables,
                                const vn::VariableStore* running, const std::string& locale,
                                const bool define, const bool quiet) {
    PublishTo([&ui](const std::string& path, const Variant& value) { PutData(ui, path, value); },
              [&ui](const std::string& text) { ui.ShowNotice(text, 2.5f); }, variables, running, locale, define,
              quiet);
}

void StoryVariableData::Publish(ObservableViewModel& model, const std::vector<vn::CatalogVariable>& variables,
                                const vn::VariableStore* running, const std::string& locale, const bool define) {
    PublishTo(
        [&model](const std::string& path, const Variant& value) {
            if (model.Describe(path)) (void)model.Write(path, value);
            else (void)model.Define(path, value.Clone(), true);
        },
        [](const std::string&) {}, variables, running, locale, define, true);
}

void StoryVariableData::PublishTo(const Put& put, const std::function<void(const std::string& text)>& notify,
                                  const std::vector<vn::CatalogVariable>& variables,
                                  const vn::VariableStore* running, const std::string& locale,
                                  const bool define, const bool quiet) {
    static const vn::VariableStore defaults;
    const vn::VariableStore& store = running ? *running : defaults;
    // A new language names catalogued items anew.
    const bool relabel = locale != m_locale;
    m_locale = locale;
    for (const auto& variable : variables) {
        const Variant* current = running ? store.GetValue(variable.name) : nullptr;
        const Variant& value = current ? *current : variable.typedDefault;
        const auto previous = m_published.find(variable.name);
        const bool known = previous != m_published.end();
        if (!define && known && previous->second == value && !(relabel && variable.catalog)) continue;
        const std::string root = "vars." + variable.name;
        if (!IsValidPropertyPath(root)) continue;
        if (IsCollection(value)) {
            const std::size_t count = value.AsArray() ? value.AsArray()->size() : value.AsObject()->size();
            put(root + ".items", CollectionItems(value, variable.catalog.get(), locale));
            put(root + ".count", Variant(static_cast<std::int64_t>(count)));
            put(root + ".empty", Variant(count == 0));
        } else if (value.Type() != VariantType::Null) {
            put(root, ScalarData(value));
            // A declared range: its ends, and where the value sits in it
            // (0 at the minimum, 1 at the maximum, kept inside) for a meter.
            if (variable.minimum && variable.maximum) {
                put(root + ".minimum", Variant(*variable.minimum));
                put(root + ".maximum", Variant(*variable.maximum));
                const double span = *variable.maximum - *variable.minimum;
                const auto number = Number(value);
                const double share =
                    span > 0.0 && number ? std::clamp((*number - *variable.minimum) / span, 0.0, 1.0) : 0.0;
                put(root + ".percent", Variant(share));
            }
            // Text that says nothing yet: visibleWhen="!vars.<name>.empty".
            if (const auto* text = value.TryGet<std::string>()) put(root + ".empty", Variant(text->empty()));
        }
        put(root + ".text", Variant(variable.catalog && IsCollection(value)
                                            ? CatalogText(value, *variable.catalog, locale, store)
                                            : store.ValueText(value)));

        // A notice for a change the Story made, not one a load brought.
        if (!quiet && known && !define) {
            if (const auto notice = m_notices.find(variable.name); notice != m_notices.end()) {
                const auto before = Number(previous->second);
                const auto after = Number(value);
                const bool show =
                    notice->second.when == Notice::When::Change ||
                    (before && after &&
                     (notice->second.when == Notice::When::Increase ? *after > *before : *after < *before));
                if (show) {
                    // The text in the player's language: the locale, its
                    // language, else the text given for any language.
                    const std::string tag = language::Lower(locale);
                    const std::string base = tag.substr(0, tag.find('-'));
                    const auto& texts = notice->second.text;
                    auto chosen = texts.find(tag);
                    if (chosen == texts.end()) chosen = texts.find(base);
                    if (chosen == texts.end()) chosen = texts.find("");
                    if (chosen == texts.end()) chosen = texts.find("en");
                    if (chosen == texts.end()) chosen = texts.begin();
                    std::string text = chosen->second;
                    ReplaceAll(text, "{value}", store.ValueText(value));
                    ReplaceAll(text, "{old}", store.ValueText(previous->second));
                    ReplaceAll(text, "{change}", ChangeText(previous->second, value));
                    notify(store.Substitute(text));
                }
            }
        }
        m_published.insert_or_assign(variable.name, value.Clone());
    }
}

}  // namespace px::ui
