#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>

struct SDL_Renderer;
struct SDL_Texture;
struct TTF_Font;

namespace px::graphics {

// Packs rectangles into rows ("shelves") of a square page. A glyph goes on
// the shelf that wastes the least height; a new shelf opens below the last
// one when none fits. Heights round up to 4 pixels so the glyphs of one size
// and script (similar, not equal, heights) share shelves.
class ShelfPacker {
public:
    explicit ShelfPacker(int size = 0) : m_size(size) {}
    // The top-left corner for a w x h rectangle (and the height of the
    // shelf it went on), or false when the page has no room for it.
    [[nodiscard]] bool Insert(int w, int h, int& x, int& y, int* shelfHeight = nullptr);
    void Reset() {
        m_shelves.clear();
        m_used = 0;
        m_area = 0;
    }
    [[nodiscard]] int Size() const { return m_size; }
    // Pixels covered by inserted rectangles.
    [[nodiscard]] std::size_t Area() const { return m_area; }

private:
    struct Shelf {
        int y = 0;
        int h = 0;
        int x = 0;
    };
    int m_size = 0;
    int m_used = 0;  // height taken by shelves
    std::size_t m_area = 0;
    std::vector<Shelf> m_shelves;
};

// Glyph images on GPU texture pages, rasterized once per font object (one
// file, size, outline and style) and glyph. Each page packs glyphs with a
// ShelfPacker; when no page has room and the page budget is spent, the page
// drawn least recently goes whole (its glyphs rasterize again when next
// drawn). A page drawn in the current frame is never evicted: up to twice
// the budget is allocated instead, and BeginFrame gives the extra back,
// dropping the pages with the fewest glyphs drawn in the frame before.
//
// New glyphs placed side by side on a shelf are uploaded as one strip by
// Flush, which must run before slots acquired since the last Flush are
// drawn.
//
// Pages are white, with the glyph's coverage as alpha, so one page serves
// every colour through vertex colours (colour emoji keep their colours).
// Each glyph is stored with a two-pixel transparent margin; a quad that
// takes one pixel of it samples nothing of a neighbour under linear
// filtering, magnified or not.
class GlyphAtlas {
public:
    static constexpr int kPageSize = 1024;
    // Margin stored around every glyph; quads take kQuadMargin of it.
    static constexpr int kMargin = 2;
    static constexpr int kQuadMargin = 1;

    struct Slot {
        SDL_Texture* texture = nullptr;
        int page = 0;
        // The glyph's own pixels in the page (margin excluded).
        int x = 0;
        int y = 0;
        int w = 0;
        int h = 0;
        bool color = false;
        // The frame the glyph was last drawn in (set by whoever draws it).
        mutable std::uint64_t lastFrame = 0;
    };

    GlyphAtlas(SDL_Renderer* renderer, std::size_t budgetBytes, std::uint32_t pixelFormat);
    ~GlyphAtlas();
    GlyphAtlas(const GlyphAtlas&) = delete;
    GlyphAtlas& operator=(const GlyphAtlas&) = delete;

    // The glyph's slot, rasterized and uploaded on first use and marked
    // drawn in `frame`; null when it cannot be stored (larger than a page,
    // or every page is in use this frame and the hard limit is reached).
    // A slot stays valid until Epoch() changes.
    [[nodiscard]] const Slot* Acquire(TTF_Font* font, std::uint32_t glyph, std::uint64_t frame);
    // True once Acquire refused the glyph for being larger than a page.
    [[nodiscard]] bool Oversized(TTF_Font* font, std::uint32_t glyph) const {
        return m_oversized.contains(Key{font, glyph});
    }
    // Uploads the glyphs acquired since the last Flush.
    void Flush();
    // Marks a page drawn in `frame` (callers holding slots across frames).
    void Touch(int page, std::uint64_t frame);
    // Frees the pages allocated over the budget.
    void BeginFrame(std::uint64_t frame);
    // Drops every glyph (the pages stay allocated for reuse).
    void Clear();
    // Drops every glyph and frees the pages.
    void Release();
    void SetBudget(std::size_t bytes);

    // Changes whenever a slot handed out before may have become invalid.
    [[nodiscard]] std::uint64_t Epoch() const { return m_epoch; }
    [[nodiscard]] std::size_t Pages() const { return m_pages.size(); }
    [[nodiscard]] std::size_t Bytes() const;
    // Page pixels covered by glyphs and their margins, as bytes.
    [[nodiscard]] std::size_t UsedBytes() const;
    [[nodiscard]] std::size_t Glyphs() const { return m_slots.size(); }
    [[nodiscard]] std::uint64_t GlyphRasters() const { return m_glyphRasters; }
    [[nodiscard]] std::uint64_t Uploads() const { return m_uploads; }
    [[nodiscard]] std::uint64_t UploadBytes() const { return m_uploadBytes; }
    [[nodiscard]] std::uint64_t PageEvictions() const { return m_pageEvictions; }

private:
    struct Key {
        TTF_Font* font = nullptr;
        std::uint32_t glyph = 0;
        bool operator==(const Key&) const = default;
    };
    struct KeyHash {
        std::size_t operator()(const Key& key) const noexcept {
            const auto value = reinterpret_cast<std::uintptr_t>(key.font);
            return std::hash<std::uint64_t>{}((static_cast<std::uint64_t>(value) * 0x9e3779b97f4a7c15ull) ^
                                              key.glyph);
        }
    };
    struct Page {
        SDL_Texture* texture = nullptr;
        ShelfPacker packer{kPageSize};
        std::uint64_t lastFrame = 0;
        std::vector<Key> keys;
    };

    // Rectangles of one shelf waiting for Flush: columns left..right of
    // the shelf at y, h tall, in m_strip (a page-wide row band).
    struct PendingStrip {
        int page = -1;
        int left = 0;
        int right = 0;
        int y = 0;
        int h = 0;
    };

    [[nodiscard]] int PageFor(int w, int h, std::uint64_t frame, int& x, int& y, int& shelfHeight);
    [[nodiscard]] bool CreatePage();
    void ResetPage(Page& page);
    void DestroyPage(std::size_t index);

    SDL_Renderer* m_renderer;
    std::uint32_t m_format;
    std::size_t m_maxPages = 1;
    std::vector<std::unique_ptr<Page>> m_pages;
    std::unordered_map<Key, Slot, KeyHash> m_slots;
    // Glyphs larger than a page: refused without rasterizing them again.
    std::unordered_set<Key, KeyHash> m_oversized;
    PendingStrip m_pending;
    std::vector<std::uint32_t> m_strip;
    std::uint64_t m_epoch = 1;
    std::uint64_t m_glyphRasters = 0;
    std::uint64_t m_uploads = 0;
    std::uint64_t m_uploadBytes = 0;
    std::uint64_t m_pageEvictions = 0;
};

}  // namespace px::graphics
