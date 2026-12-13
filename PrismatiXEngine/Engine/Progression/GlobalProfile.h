#pragma once

#include <set>
#include <string>
#include <unordered_map>

#include "Engine/Core/Variant.h"

#include <nlohmann/json_fwd.hpp>

namespace px::progress {

class GlobalProfile {
public:
    // 既讀
    // Returns true when the key was not already recorded.
    bool MarkSeen(const std::string& key);
    [[nodiscard]] bool HasSeen(const std::string& key) const;

    void MarkChoiceSeen(const std::string& key);
    [[nodiscard]] bool HasChoiceSeen(const std::string& key) const;

    // 多周目
    void RegisterClear(const std::string& route);
    [[nodiscard]] int ClearCount() const { return m_clearCount; }
    [[nodiscard]] bool RouteCleared(const std::string& route) const;

    void SetVariable(const std::string& name, Variant value);
    [[nodiscard]] const Variant* Variable(const std::string& name) const;
    [[nodiscard]] const std::unordered_map<std::string, Variant>& Variables() const { return m_vars; }

    // An extension's player-global values (ctx.state.defineGlobal), by
    // "<extension id>/<store id>": kept across saves and new games like the
    // unlocks below, never saved with a game or rolled back. A null value
    // removes the entry. Returns false for an empty key or a value the
    // profile cannot hold (not JSON, too large).
    bool SetExtensionData(const std::string& key, const Variant& value);
    [[nodiscard]] const Variant* ExtensionData(const std::string& key) const;
    [[nodiscard]] const std::unordered_map<std::string, Variant>& ExtensionDataEntries() const {
        return m_extensionData;
    }

    // 劇情鎖
    // Unlock calls return true only when the id is newly unlocked.
    bool UnlockScene(const std::string& id);
    [[nodiscard]] bool SceneUnlocked(const std::string& id) const;
    bool UnlockCG(const std::string& id);
    [[nodiscard]] bool CGUnlocked(const std::string& id) const;
    bool UnlockMusic(const std::string& id);
    [[nodiscard]] bool MusicUnlocked(const std::string& id) const;

    [[nodiscard]] const std::set<std::string>& UnlockedScenes() const { return m_scenes; }
    [[nodiscard]] const std::set<std::string>& UnlockedCGs() const { return m_cgs; }
    [[nodiscard]] const std::set<std::string>& UnlockedMusic() const { return m_music; }

    // Returns false without modifying output when a variable is not a bounded,
    // JSON-compatible Variant value.
    bool TryToJson(nlohmann::json& output) const;
    [[nodiscard]] nlohmann::json ToJson() const;
    bool ApplyJson(const nlohmann::json& json);

private:
    std::set<std::string> m_seen;
    std::set<std::string> m_choicesSeen;
    std::set<std::string> m_clearedRoutes;
    std::set<std::string> m_scenes;
    std::set<std::string> m_cgs;
    std::set<std::string> m_music;
    std::unordered_map<std::string, Variant> m_vars;
    std::unordered_map<std::string, Variant> m_extensionData;
    int m_clearCount = 0;
};

}  // namespace px::progress
