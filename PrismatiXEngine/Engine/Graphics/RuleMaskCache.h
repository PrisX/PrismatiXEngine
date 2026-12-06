#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace px::graphics {

// A grayscale rule image resampled to the screen as a wipe reads it: one
// value per pixel (inverted for a reverse wipe), and each row's extremes so a
// frame skips the rows whose pixels cannot change.
struct RuleMask {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> values;
    std::vector<std::uint8_t> rowMin;
    std::vector<std::uint8_t> rowMax;

    [[nodiscard]] std::size_t Bytes() const {
        return values.size() + rowMin.size() + rowMax.size();
    }
};

// What a mask depends on. The softness only shapes the per-frame alpha, so
// one mask serves every softness.
struct RuleMaskKey {
    std::string path;
    int width = 0;
    int height = 0;
    bool reverse = false;

    friend bool operator==(const RuleMaskKey&, const RuleMaskKey&) = default;
};

// The masks of the last few rules a game wiped with, most recent first: a
// game reuses a handful of rules, and building one decodes the image and
// resamples it to the screen. Bounded by entries and by bytes (a 4K mask is
// about 8 MiB); a mask a transition still reads stays alive through its own
// reference when it is evicted.
class RuleMaskCache {
public:
    static constexpr std::size_t kMaxEntries = 4;
    static constexpr std::size_t kMaxBytes = 48u * 1024u * 1024u;

    // The cached mask, now the most recent; none when it is not cached.
    [[nodiscard]] std::shared_ptr<const RuleMask> Find(const RuleMaskKey& key);
    // Caches a mask as the most recent, evicting the least recent ones past
    // either bound. A mask larger than kMaxBytes on its own is not kept.
    void Insert(RuleMaskKey key, std::shared_ptr<const RuleMask> mask);
    void Clear() { m_entries.clear(); }
    [[nodiscard]] std::size_t Size() const { return m_entries.size(); }
    [[nodiscard]] std::size_t Bytes() const;

private:
    std::vector<std::pair<RuleMaskKey, std::shared_ptr<const RuleMask>>> m_entries;
};

}  // namespace px::graphics
