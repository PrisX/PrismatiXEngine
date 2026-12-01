#include "Applications/Player/PlayerAppInternal.h"
#include "Applications/Player/PlayerBuiltinText.h"

namespace px::player {

std::string PlayerApp::PlayerText(const std::string_view key) const {
    if (const auto found = m_langTable.find(std::string(key)); found != m_langTable.end())
        return found->second;
    return std::string(BuiltinPlayerText(key, m_settings.language));
}

}  // namespace px::player
