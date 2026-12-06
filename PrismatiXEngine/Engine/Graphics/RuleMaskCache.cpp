#include "Engine/Graphics/RuleMaskCache.h"

#include <algorithm>

namespace px::graphics {

std::shared_ptr<const RuleMask> RuleMaskCache::Find(const RuleMaskKey& key) {
    const auto found = std::ranges::find(m_entries, key, &decltype(m_entries)::value_type::first);
    if (found == m_entries.end()) return nullptr;
    std::rotate(m_entries.begin(), found, found + 1);
    return m_entries.front().second;
}

void RuleMaskCache::Insert(RuleMaskKey key, std::shared_ptr<const RuleMask> mask) {
    std::erase_if(m_entries, [&key](const auto& entry) { return entry.first == key; });
    if (!mask || mask->Bytes() > kMaxBytes) return;
    m_entries.insert(m_entries.begin(), {std::move(key), std::move(mask)});
    while (m_entries.size() > kMaxEntries || Bytes() > kMaxBytes) m_entries.pop_back();
}

std::size_t RuleMaskCache::Bytes() const {
    std::size_t bytes = 0;
    for (const auto& entry : m_entries) bytes += entry.second->Bytes();
    return bytes;
}

}  // namespace px::graphics
