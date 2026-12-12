#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <list>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace px::graphics {

// Identifies one rasterized text texture. Lookups build it from views of the
// caller's strings, so a draw that hits the cache allocates nothing.
struct TextCacheKey {
    std::string_view text;
    std::string_view font;
    int size = 0;
    std::uint32_t color = 0;  // 0xRRGGBBAA
    int outline = 0;
    int wrap = 0;
    int supersample = 1;
    int alignment = 0;
    int orientation = 0;
    int grow = 0;  // hundredths of a logical pixel
    int blur = 0;
    int stamp = 0;  // outline width baked by stamping, logical pixels

    bool operator==(const TextCacheKey&) const = default;
};

struct TextCacheKeyHash {
    std::size_t operator()(const TextCacheKey& key) const noexcept {
        std::size_t hash = std::hash<std::string_view>{}(key.text);
        const auto mix = [&hash](const std::size_t value) {
            hash ^= value + 0x9e3779b97f4a7c15ull + (hash << 6) + (hash >> 2);
        };
        mix(std::hash<std::string_view>{}(key.font));
        for (const int value : {key.size, key.outline, key.wrap, key.supersample,
                                key.alignment, key.orientation, key.grow, key.blur, key.stamp})
            mix(static_cast<std::size_t>(static_cast<unsigned>(value)));
        mix(key.color);
        return hash;
    }
};

// Rasterized text, least recently drawn first out, bounded by texture bytes
// rather than entry count, so a long backlog or a typewriter line does not
// throw away every static UI label at once. An entry used
// during the current frame is never evicted (callers hold its value until
// the frame is drawn), so the bound may be exceeded for one frame that
// draws more text than the budget.
//
// The index's keys view strings owned by the entries, so the index must
// never outlive (or be cleared after) the entries it points into: some
// standard libraries hash every key again while clearing a sparse table.
template <typename Value, typename Hash = TextCacheKeyHash>
class TextTextureCache {
public:
    using Destroy = std::function<void(Value&)>;

    TextTextureCache(std::size_t budgetBytes, Destroy destroy)
        : m_budget(budgetBytes), m_destroy(std::move(destroy)) {}
    ~TextTextureCache() { Clear(); }
    TextTextureCache(const TextTextureCache&) = delete;
    TextTextureCache& operator=(const TextTextureCache&) = delete;

    // The cached value, marked used in `frame`; null when absent. The
    // pointer stays valid at least until a later frame's Insert.
    Value* Find(const TextCacheKey& key, const std::uint64_t frame) {
        const auto found = m_index.find(key);
        if (found == m_index.end()) return nullptr;
        const auto node = found->second;
        node->lastFrame = frame;
        if (node != m_entries.begin()) m_entries.splice(m_entries.begin(), m_entries, node);
        return &node->value;
    }

    // Adds `value` (replacing an entry with the same key), then evicts least
    // recently used entries not drawn in `frame` while over budget.
    Value* Insert(const TextCacheKey& key, Value value, const std::size_t bytes,
                  const std::uint64_t frame) {
        m_entries.emplace_front();
        Entry& entry = m_entries.front();
        entry.text.assign(key.text);
        entry.font.assign(key.font);
        entry.key = key;
        // The index key views the entry's own strings; list nodes never move.
        entry.key.text = entry.text;
        entry.key.font = entry.font;
        // Copied first: `key` may view the strings of the entry it replaces.
        if (const auto found = m_index.find(entry.key); found != m_index.end())
            Erase(found->second);
        entry.value = std::move(value);
        entry.bytes = bytes;
        entry.lastFrame = frame;
        m_index.emplace(entry.key, m_entries.begin());
        m_bytes += bytes;
        Trim(frame);
        return &entry.value;
    }

    void SetBudget(const std::size_t bytes, const std::uint64_t frame) {
        m_budget = bytes;
        Trim(frame);
    }
    [[nodiscard]] std::size_t Budget() const { return m_budget; }
    [[nodiscard]] std::size_t Bytes() const { return m_bytes; }
    [[nodiscard]] std::size_t Size() const { return m_entries.size(); }
    [[nodiscard]] std::uint64_t Evictions() const { return m_evictions; }

    void Clear() {
        // The index first, while the strings its keys view are still alive.
        m_index.clear();
        for (auto& entry : m_entries)
            if (m_destroy) m_destroy(entry.value);
        m_entries.clear();
        m_bytes = 0;
    }

private:
    struct Entry {
        std::string text;
        std::string font;
        TextCacheKey key;
        Value value{};
        std::size_t bytes = 0;
        std::uint64_t lastFrame = 0;
    };
    using Node = typename std::list<Entry>::iterator;

    void Erase(const Node node) {
        if (m_destroy) m_destroy(node->value);
        m_bytes -= node->bytes;
        m_index.erase(node->key);
        m_entries.erase(node);
    }

    void Trim(const std::uint64_t frame) {
        // The list is in use order, so once the oldest entry was drawn this
        // frame every entry was.
        while (m_bytes > m_budget && !m_entries.empty() &&
               m_entries.back().lastFrame != frame) {
            Erase(std::prev(m_entries.end()));
            ++m_evictions;
        }
    }

    std::size_t m_budget;
    Destroy m_destroy;
    std::list<Entry> m_entries;
    std::unordered_map<TextCacheKey, Node, Hash> m_index;
    std::size_t m_bytes = 0;
    std::uint64_t m_evictions = 0;
};

}  // namespace px::graphics
