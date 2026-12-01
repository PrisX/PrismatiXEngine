#include "Engine/VN/Runtime/VariableStore.h"

#include <algorithm>
#include <sstream>
#include <vector>
#include <string>

namespace px::vn {

void VariableStore::SetValue(const std::string& name, Value value, const VariableScope scope) {
    if (name.empty()) return;
    // A local of the running subroutine (a parameter or [local]).
    if (!m_locals.empty() && (scope == VariableScope::Local || m_locals.back().contains(name))) {
        m_locals.back().insert_or_assign(name, std::move(value));
        return;
    }
    m_typedValues[name] = {value.Clone(), scope};
    if (scope == VariableScope::Profile) m_profileKeys.insert(name);
    else m_profileKeys.erase(name);
    if (scope == VariableScope::Profile && m_profileWrite)
        m_profileWrite(name, m_typedValues.at(name).value);
}

const Value* VariableStore::GetValue(const std::string_view name) const {
    if (!m_locals.empty())
        if (const auto local = m_locals.back().find(std::string(name)); local != m_locals.back().end())
            return &local->second;
    const auto found = m_typedValues.find(std::string(name));
    return found == m_typedValues.end() ? nullptr : &found->second.value;
}

Result<Value> VariableStore::Evaluate(const Expression& expression,
                                      const ExpressionFunctions* functions) const {
    return EvaluateExpression(expression, [this](const std::string_view name) -> std::optional<Value> {
        const Value* value = GetValue(name);
        return value ? std::optional<Value>(value->Clone()) : std::nullopt;
    }, functions);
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

std::string VariableStore::CollectionText(const Value& value) {
    // A list shows its items, a table its `key: value` entries, joined by
    // ", " or by "、" when an item is written in a non-Latin script.
    std::vector<std::string> parts;
    if (const auto* list = value.AsArray())
        for (const auto& item : *list) parts.push_back(ItemText(item));
    else if (const auto* table = value.AsObject())
        for (const auto& [key, item] : *table) parts.push_back(key + ": " + ItemText(item));
    const bool wide = std::ranges::any_of(parts, [](const std::string& part) {
        return std::ranges::any_of(part, [](const char c) { return static_cast<unsigned char>(c) >= 0xE0; });
    });
    std::string out;
    for (std::size_t index = 0; index < parts.size(); ++index) {
        if (index > 0) out += wide ? "、" : ", ";
        out += parts[index];
    }
    return out;
}

std::string VariableStore::Substitute(std::string_view text) const {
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
    const auto isAscii = [](std::string_view key) {
        for (const char c : key)
            if (static_cast<unsigned char>(c) >= 0x80) return false;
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
                const std::string key(text.substr(i + 1, close - i - 1));
                // {list.count}: how many items a list or table holds.
                if (key.ends_with(".count") && !GetValue(key)) {
                    const Value* collection = GetValue(std::string_view(key).substr(0, key.size() - 6));
                    if (collection && (collection->AsArray() || collection->AsObject())) {
                        out += std::to_string(collection->AsArray() ? collection->AsArray()->size()
                                                                    : collection->AsObject()->size());
                        i = close + 1;
                        continue;
                    }
                }
                // Only substitute identifier-like keys; anything else (inline
                // tags like {w=300}, literal braces) passes through untouched.
                // A name in another script that no variable has stays text
                // (`{笑}`); an unknown ASCII name shows nothing, as before.
                if (isIdentifier(key) && (isAscii(key) || GetValue(key))) {
                    if (const Value* value = GetValue(key)) {
                        if (const auto* integer = value->TryGet<std::int64_t>()) {
                            out += std::to_string(*integer);
                        } else if (const auto* number = value->TryGet<double>()) {
                            std::ostringstream stream;
                            stream << *number;
                            out += stream.str();
                        } else if (const auto* boolean = value->TryGet<bool>()) {
                            out += *boolean ? "true" : "false";
                        } else if (const auto* string = value->TryGet<std::string>()) {
                            out += *string;
                        } else if (value->AsArray() || value->AsObject()) {
                            out += CollectionText(*value);
                        }
                    }
                    i = close + 1;
                    continue;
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
