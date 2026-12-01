#pragma once

#include "Engine/VN/Expression/Expression.h"

#include <optional>
#include <functional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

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

    [[nodiscard]] std::string Substitute(std::string_view text) const;
    // How `{name}` shows a list or a table.
    [[nodiscard]] static std::string CollectionText(const Value& value);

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

private:
    std::unordered_map<std::string, VariableEntry> m_typedValues;
    std::set<std::string> m_profileKeys;
    ProfileWriteHandler m_profileWrite;
    std::vector<VariantObject> m_locals;
};

}
