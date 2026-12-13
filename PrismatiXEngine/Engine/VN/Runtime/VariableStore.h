#pragma once

#include "Engine/VN/Expression/Expression.h"

#include <optional>
#include <functional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace px::vn {

// Local: a subroutine's parameter or [local] variable, in the innermost call.
enum class VariableScope : std::uint8_t { Profile, Session, Temporary, Local };

struct VariableEntry {
    Value value;
    VariableScope scope = VariableScope::Session;
};

class VariableStore {
public:
    using ProfileWriteHandler =
        std::function<void(std::string_view name, const Value& value)>;

    void SetProfileWriteHandler(ProfileWriteHandler handler) {
        m_profileWrite = std::move(handler);
    }
    void SetValue(const std::string& name, Value value,
                  VariableScope scope = VariableScope::Session);
    [[nodiscard]] const Value* GetValue(std::string_view name) const;
    // [list.add name item] in place: appends to the list `name` holds
    // (a local of the running call, else a global) without copying it, so
    // building a list is linear. False when `name` holds no list or the list
    // is full (`limit` items); `item` is then left as it was, for the
    // caller's general list.add path.
    bool AppendToList(const std::string& name, Value&& item, std::size_t limit);
    // `functions` supplies random() and chance(); without it they fail.
    [[nodiscard]] Result<Value> Evaluate(const Expression& expression,
                                         const ExpressionFunctions* functions = nullptr) const;

    void Set(const std::string& name, int value,
             VariableScope scope = VariableScope::Session);
    void Add(const std::string& name, int delta,
             VariableScope scope = VariableScope::Session);
    [[nodiscard]] int Get(const std::string& name) const;
    [[nodiscard]] bool Has(const std::string& name) const;

    [[nodiscard]] bool Evaluate(const std::string& name, const std::string& op, int rhs) const;

    // `{=N}` in a line: the value of the line's N-th interpolation, or none
    // when it has no such entry (or it failed; the caller reports why).
    using ComputedValue = std::function<std::optional<Value>(std::size_t index)>;
    // Text with `{name}` (a local of the running call, else a global) and
    // `{=N}` (from `computed`) filled in; `{{` is a `{` shown as text. A name
    // no variable has, an N without a value, and anything else in braces
    // (`{w=300}`) stay as written.
    // `missing`, when given, is set when a `{name}` or `{=N}` had no value.
    [[nodiscard]] std::string Substitute(std::string_view text,
                                         const ComputedValue& computed = {},
                                         bool* missing = nullptr) const;
    // How a value shows in text: a list or a table joined by the separator
    // of the current text language.
    [[nodiscard]] std::string ValueText(const Value& value) const;
    // How `{name}` shows a list or a table: items (a table's `key: value`
    // entries) joined by `separator`.
    [[nodiscard]] static std::string CollectionText(const Value& value,
                                                    std::string_view separator = ", ");

    // The language Story text is shown in (a locale such as "ja-JP"). It
    // decides how a list reads: "、" between items in Japanese and Chinese,
    // ", " in every other language.
    void SetTextLocale(std::string locale) { m_textLocale = std::move(locale); }
    [[nodiscard]] const std::string& TextLocale() const { return m_textLocale; }
    [[nodiscard]] static std::string_view ListSeparatorFor(std::string_view locale);

    void Reset(bool keepPersistent);

    [[nodiscard]] const std::unordered_map<std::string, VariableEntry>& Values() const {
        return m_typedValues;
    }
    [[nodiscard]] const std::set<std::string>& ProfileKeys() const {
        return m_profileKeys;
    }

    // Story subroutines ([call name x=1 -> result]): one frame of locals per
    // call; the innermost shadows the other variables while it runs.
    void PushLocals(VariantObject locals) { m_locals.push_back(std::move(locals)); }
    void PopLocals() { if (!m_locals.empty()) m_locals.pop_back(); }
    [[nodiscard]] const std::vector<VariantObject>& LocalFrames() const { return m_locals; }
    void SetLocalFrames(std::vector<VariantObject> frames) { m_locals = std::move(frames); }

    // Game variables declared with a range and `clamp` ([var hp=50 min=0
    // max=100 clamp]): every number set to one is kept inside (an integer
    // stays whole). Declarations, not state: Reset keeps them.
    struct Range {
        std::optional<double> minimum;
        std::optional<double> maximum;
    };
    void SetClampRanges(std::unordered_map<std::string, Range> ranges) { m_clamps = std::move(ranges); }
    // `value` kept inside `range` (the same value when it is no number).
    [[nodiscard]] static Value Clamped(Value value, const Range& range);

private:
    std::unordered_map<std::string, VariableEntry> m_typedValues;
    std::set<std::string> m_profileKeys;
    ProfileWriteHandler m_profileWrite;
    std::vector<VariantObject> m_locals;
    std::string m_textLocale;
    std::unordered_map<std::string, Range> m_clamps;
};

}
