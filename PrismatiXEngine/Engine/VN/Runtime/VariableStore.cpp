#include "Engine/VN/Runtime/VariableStore.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <sstream>
#include <vector>
#include <string>

namespace px::vn {

void VariableStore::SetValue(const std::string& name, Value value, VariableScope scope) {
    if (name.empty()) return;
    // A local of the running subroutine (a parameter or [local]).
    if (!m_locals.empty() && (scope == VariableScope::Local || m_locals.back().contains(name))) {
        m_locals.back().insert_or_assign(name, std::move(value));
        return;
    }
    // Outside any call there is no frame: such a variable is the session's,
    // saved and rolled back like any other.
    if (scope == VariableScope::Local) scope = VariableScope::Session;
    if (const auto range = m_clamps.find(name); range != m_clamps.end())
        value = Clamped(std::move(value), range->second);
    auto& entry = m_typedValues[name];
    entry.value = std::move(value);
    entry.scope = scope;
    if (scope == VariableScope::Profile) m_profileKeys.insert(name);
    else m_profileKeys.erase(name);
    if (scope == VariableScope::Profile && m_profileWrite) m_profileWrite(name, entry.value);
}

bool VariableStore::AppendToList(const std::string& name, Value&& item, const std::size_t limit) {
    Value* held = nullptr;
    bool profile = false;
    if (!m_locals.empty())
        if (const auto local = m_locals.back().find(name); local != m_locals.back().end())
            held = &local->second;
    if (!held)
        if (const auto found = m_typedValues.find(name); found != m_typedValues.end()) {
            held = &found->second.value;
            profile = found->second.scope == VariableScope::Profile;
        }
    auto* list = held ? held->AsArray() : nullptr;
    if (!list || list->size() >= limit) return false;
    list->push_back(std::move(item));
    if (profile && m_profileWrite) m_profileWrite(name, *held);
    return true;
}

Value VariableStore::Clamped(Value value, const Range& range) {
    if (const auto* integer = value.TryGet<std::int64_t>()) {
        std::int64_t kept = *integer;
        // Whole bounds for a whole number: min=0.5 keeps it at 1 or more.
        if (range.minimum && static_cast<double>(kept) < *range.minimum)
            kept = static_cast<std::int64_t>(std::ceil(*range.minimum));
        if (range.maximum && static_cast<double>(kept) > *range.maximum)
            kept = static_cast<std::int64_t>(std::floor(*range.maximum));
        return Value(kept);
    }
    if (const auto* number = value.TryGet<double>()) {
        double kept = *number;
        if (range.minimum) kept = std::max(kept, *range.minimum);
        if (range.maximum) kept = std::min(kept, *range.maximum);
        return Value(kept);
    }
    return value;
}

const Value* VariableStore::GetValue(const std::string_view name) const {
    const std::string key(name);
    if (!m_locals.empty())
        if (const auto local = m_locals.back().find(key); local != m_locals.back().end())
            return &local->second;
    const auto found = m_typedValues.find(key);
    return found == m_typedValues.end() ? nullptr : &found->second.value;
}

Result<Value> VariableStore::Evaluate(const Expression& expression,
                                      const ExpressionFunctions* functions) const {
    // Variables are read where they are kept: a list is not copied to be
    // counted or indexed.
    return EvaluateExpression(expression, [this](const std::string_view name) { return GetValue(name); },
                              functions);
}

void VariableStore::Set(const std::string& name, const int value,
                        const VariableScope scope) {
    SetValue(name, Value(value), scope);
}

void VariableStore::Add(const std::string& name, const int delta,
                        const VariableScope scope) {
    Set(name, Get(name) + delta,
        m_profileKeys.contains(name) ? VariableScope::Profile : scope);
}

int VariableStore::Get(const std::string& name) const {
    const Value* value = GetValue(name);
    if (!value) return 0;
    if (const auto* integer = value->TryGet<std::int64_t>()) return static_cast<int>(*integer);
    if (const auto* boolean = value->TryGet<bool>()) return *boolean ? 1 : 0;
    if (const auto* number = value->TryGet<double>()) return static_cast<int>(*number);
    return 0;
}

bool VariableStore::Has(const std::string& name) const {
    return m_typedValues.contains(name);
}

bool VariableStore::Evaluate(const std::string& name, const std::string& op, int rhs) const {
    const int lhs = Get(name);
    if (op.empty()) {
        return lhs != 0;
    }
    if (op == "==") return lhs == rhs;
    if (op == "!=") return lhs != rhs;
    if (op == ">") return lhs > rhs;
    if (op == "<") return lhs < rhs;
    if (op == ">=") return lhs >= rhs;
    if (op == "<=") return lhs <= rhs;
    return false;
}

namespace {
std::string ItemText(const Value& value) {
    if (const auto* integer = value.TryGet<std::int64_t>()) return std::to_string(*integer);
    if (const auto* number = value.TryGet<double>()) {
        std::ostringstream stream;
        stream << *number;
        return stream.str();
    }
    if (const auto* boolean = value.TryGet<bool>()) return *boolean ? "true" : "false";
    if (const auto* string = value.TryGet<std::string>()) return *string;
    return {};
}
}  // namespace

std::string_view VariableStore::ListSeparatorFor(const std::string_view locale) {
    // Japanese and Chinese list items with the ideographic comma; every other
    // language (Korean too, in modern text) with a comma and a space.
    const auto language = locale.substr(0, std::min(locale.find_first_of("-_"), locale.size()));
    const auto is = [&language](const std::string_view code) {
        return language.size() == code.size() &&
               std::equal(language.begin(), language.end(), code.begin(), [](const char a, const char b) {
                   return (a >= 'A' && a <= 'Z' ? static_cast<char>(a - 'A' + 'a') : a) == b;
               });
    };
    return is("ja") || is("zh") ? std::string_view("、") : std::string_view(", ");
}

std::string VariableStore::CollectionText(const Value& value, const std::string_view separator) {
    // A list shows its items, a table its `key: value` entries.
    std::string out;
    bool first = true;
    const auto add = [&](const std::string& part) {
        if (!first) out += separator;
        first = false;
        out += part;
    };
    if (const auto* list = value.AsArray())
        for (const auto& item : *list) add(ItemText(item));
    else if (const auto* table = value.AsObject())
        for (const auto& [key, item] : *table) add(key + ": " + ItemText(item));
    return out;
}

std::string VariableStore::ValueText(const Value& value) const {
    if (value.AsArray() || value.AsObject()) return CollectionText(value, ListSeparatorFor(m_textLocale));
    return ItemText(value);
}

std::string VariableStore::Substitute(const std::string_view text, const ComputedValue& computed,
                                     bool* missing) const {
    // An ASCII word, or a Story name in any script (any byte of a multi-byte
    // UTF-8 character counts; the compiler has checked the name).
    const auto isIdentifier = [](std::string_view key) {
        if (key.empty()) return false;
        for (const char c : key) {
            const auto byte = static_cast<unsigned char>(c);
            const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                            (c >= '0' && c <= '9') || c == '_' || byte >= 0x80;
            if (!ok) return false;
        }
        return true;
    };

    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size();) {
        // `{{` is a brace shown as text.
        if (text[i] == '{' && i + 1 < text.size() && text[i + 1] == '{') {
            out += '{';
            i += 2;
            continue;
        }
        if (text[i] == '{') {
            const std::size_t close = text.find('}', i);
            if (close != std::string_view::npos) {
                const std::string_view key = text.substr(i + 1, close - i - 1);
                // {=N}: the line's N-th calculation.
                if (key.size() > 1 && key[0] == '=' && computed) {
                    std::size_t index = 0;
                    const auto parsed = std::from_chars(key.data() + 1, key.data() + key.size(), index);
                    if (parsed.ec == std::errc{} && parsed.ptr == key.data() + key.size()) {
                        if (const auto value = computed(index)) {
                            out += ValueText(*value);
                            i = close + 1;
                            continue;
                        }
                        if (missing) *missing = true;
                    }
                }
                // {name}: a variable. Anything else (an inline tag such as
                // {w=300}, a name no variable has) stays as written.
                if (isIdentifier(key)) {
                    if (const Value* value = GetValue(key)) {
                        out += ValueText(*value);
                        i = close + 1;
                        continue;
                    }
                    if (missing) *missing = true;
                }
            }
        }
        out += text[i++];
    }
    return out;
}

void VariableStore::Reset(bool keepPersistent) {
    m_locals.clear();
    if (!keepPersistent) {
        m_typedValues.clear();
        m_profileKeys.clear();
        return;
    }
    std::unordered_map<std::string, VariableEntry> typedKept;
    for (const std::string& key : m_profileKeys) {
        if (auto it = m_typedValues.find(key); it != m_typedValues.end()) {
            typedKept.emplace(key, VariableEntry{it->second.value.Clone(), VariableScope::Profile});
        }
    }
    m_typedValues = std::move(typedKept);
}

}
