#include "Engine/Graphics/GlyphAtlas.h"
#include "Engine/Graphics/SurfaceTexture.h"

#include "Engine/Diagnostics/FrameProfiler.h"

#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>

#include <algorithm>
#include <cstring>
#include <limits>

namespace px::graphics {

bool ShelfPacker::Insert(const int w, const int h, int& x, int& y, int* shelfHeight) {
    if (w <= 0 || h <= 0 || w > m_size || h > m_size) return false;
    const int rounded = std::min(m_size, (h + 3) & ~3);
    Shelf* best = nullptr;
    for (auto& shelf : m_shelves) {
        if (shelf.h < h || shelf.x + w > m_size) continue;
        if (!best || shelf.h < best->h) best = &shelf;
    }
    // A shelf far taller than the glyph wastes most of its row: open a new
    // one while the page has height left.
    const bool roomBelow = m_used + rounded <= m_size;
    if (!best || (best->h > rounded + rounded / 2 && roomBelow)) {
        if (!roomBelow) return false;
        m_shelves.push_back({m_used, rounded, 0});
        m_used += rounded;
        best = &m_shelves.back();
    }
    x = best->x;
    y = best->y;
    if (shelfHeight) *shelfHeight = best->h;
    best->x += w;
    m_area += static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
    return true;
}

GlyphAtlas::GlyphAtlas(SDL_Renderer* renderer, const std::size_t budgetBytes,
                       const std::uint32_t pixelFormat)
    : m_renderer(renderer), m_format(pixelFormat) {
    SetBudget(budgetBytes);
}

GlyphAtlas::~GlyphAtlas() { Release(); }

void GlyphAtlas::SetBudget(const std::size_t bytes) {
    constexpr std::size_t kPageBytes = static_cast<std::size_t>(kPageSize) * kPageSize * 4u;
    m_maxPages = std::max<std::size_t>(1, bytes / kPageBytes);
}

std::size_t GlyphAtlas::Bytes() const {
    return m_pages.size() * static_cast<std::size_t>(kPageSize) * kPageSize * 4u;
}

std::size_t GlyphAtlas::UsedBytes() const {
    std::size_t area = 0;
    for (const auto& page : m_pages) area += page->packer.Area();
    return area * 4u;
}

bool GlyphAtlas::CreatePage() {
    if (!m_renderer) return false;
    SDL_Texture* texture = SDL_CreateTexture(m_renderer, static_cast<SDL_PixelFormat>(m_format),
                                             UploadedTextureAccess(m_renderer), kPageSize, kPageSize);
    if (!texture) return false;
    (void)SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
    (void)SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_LINEAR);
    auto page = std::make_unique<Page>();
    page->texture = texture;
    m_pages.push_back(std::move(page));
    return true;
}

void GlyphAtlas::ResetPage(Page& page) {
    for (const Key& key : page.keys) m_slots.erase(key);
    page.keys.clear();
    page.packer.Reset();
    ++m_epoch;
}

void GlyphAtlas::DestroyPage(const std::size_t index) {
    ResetPage(*m_pages[index]);
    SDL_DestroyTexture(m_pages[index]->texture);
    m_pages.erase(m_pages.begin() + static_cast<std::ptrdiff_t>(index));
    // Slots name their page by index; the pages after it moved down.
    for (auto& [key, slot] : m_slots)
        if (slot.page > static_cast<int>(index)) --slot.page;
}

int GlyphAtlas::PageFor(const int w, const int h, const std::uint64_t frame, int& x, int& y,
                        int& shelfHeight) {
    for (std::size_t index = 0; index < m_pages.size(); ++index)
        if (m_pages[index]->packer.Insert(w, h, x, y, &shelfHeight)) return static_cast<int>(index);
    if (w > kPageSize || h > kPageSize) return -1;
    // A fresh page while within budget; otherwise the page drawn least
    // recently, unless every page is in this frame (then up to twice the
    // budget, given back by BeginFrame).
    if (m_pages.size() >= m_maxPages) {
        Page* oldest = nullptr;
        int oldestIndex = -1;
        for (std::size_t index = 0; index < m_pages.size(); ++index) {
            Page& page = *m_pages[index];
            if (page.lastFrame == frame) continue;
            if (!oldest || page.lastFrame < oldest->lastFrame) {
                oldest = &page;
                oldestIndex = static_cast<int>(index);
            }
        }
        if (oldest) {
            Flush();
            ResetPage(*oldest);
            ++m_pageEvictions;
            return oldest->packer.Insert(w, h, x, y, &shelfHeight) ? oldestIndex : -1;
        }
        if (m_pages.size() >= m_maxPages * 2) return -1;
    }
    if (!CreatePage()) return -1;
    return m_pages.back()->packer.Insert(w, h, x, y, &shelfHeight) ? static_cast<int>(m_pages.size() - 1)
                                                                   : -1;
}

const GlyphAtlas::Slot* GlyphAtlas::Acquire(TTF_Font* font, const std::uint32_t glyph,
                                            const std::uint64_t frame) {
    const Key key{font, glyph};
    if (const auto found = m_slots.find(key); found != m_slots.end()) {
        found->second.lastFrame = frame;
        m_pages[static_cast<std::size_t>(found->second.page)]->lastFrame = frame;
        return &found->second;
    }
    if (!font || m_oversized.contains(key)) return nullptr;
    TTF_ImageType type = TTF_IMAGE_INVALID;
    SDL_Surface* image = TTF_GetGlyphImageForIndex(font, glyph, &type);
    if (!image) return nullptr;
    diag::FrameProfiler::Instance().Note("glyph-raster");
    ++m_glyphRasters;
    SDL_Surface* converted = image->format == SDL_PIXELFORMAT_ARGB8888
        ? image : SDL_ConvertSurface(image, SDL_PIXELFORMAT_ARGB8888);
    if (!converted) {
        SDL_DestroySurface(image);
        return nullptr;
    }
    const auto release = [&] {
        if (converted != image) SDL_DestroySurface(converted);
        SDL_DestroySurface(image);
    };
    const int w = converted->w, h = converted->h;
    const int cellW = w + kMargin * 2, cellH = h + kMargin * 2;
    if (cellW > kPageSize || cellH > kPageSize) {
        m_oversized.insert(key);
        release();
        return nullptr;
    }
    int x = 0, y = 0, shelfHeight = 0;
    const int pageIndex = PageFor(cellW, cellH, frame, x, y, shelfHeight);
    if (pageIndex < 0) {
        release();
        return nullptr;
    }
    // Glyphs placed side by side on one shelf go up as one strip.
    if (m_pending.page != pageIndex || m_pending.y != y || m_pending.h != shelfHeight ||
        m_pending.right != x) {
        Flush();
        m_pending = {pageIndex, x, x, y, shelfHeight};
        m_strip.resize(static_cast<std::size_t>(kPageSize) * static_cast<std::size_t>(shelfHeight));
    }
    // The cell's column of the strip is transparent white (the shelf below a
    // shorter glyph holds nothing), then the glyph inside its margin. Alpha
    // glyphs are white already; colour glyphs swap red and blue for an RGBA
    // page.
    const bool color = type == TTF_IMAGE_COLOR;
    const bool swap = color && m_format == SDL_PIXELFORMAT_ABGR8888;
    for (int row = 0; row < shelfHeight; ++row)
        std::fill_n(m_strip.data() + static_cast<std::size_t>(row) * kPageSize + x, cellW, 0x00FFFFFFu);
    for (int row = 0; row < h; ++row) {
        const auto* source = reinterpret_cast<const std::uint32_t*>(
            static_cast<const std::uint8_t*>(converted->pixels) + row * converted->pitch);
        std::uint32_t* target =
            m_strip.data() + static_cast<std::size_t>(row + kMargin) * kPageSize + x + kMargin;
        if (!swap) {
            std::memcpy(target, source, static_cast<std::size_t>(w) * 4u);
            continue;
        }
        for (int column = 0; column < w; ++column) {
            const std::uint32_t value = source[column];
            target[column] = (value & 0xFF00FF00u) | ((value >> 16) & 0xFFu) | ((value & 0xFFu) << 16);
        }
    }
    release();
    m_pending.right = x + cellW;
    Page& page = *m_pages[static_cast<std::size_t>(pageIndex)];
    page.lastFrame = frame;
    page.keys.push_back(key);
    Slot slot;
    slot.texture = page.texture;
    slot.page = pageIndex;
    slot.x = x + kMargin;
    slot.y = y + kMargin;
    slot.w = w;
    slot.h = h;
    slot.color = color;
    slot.lastFrame = frame;
    return &m_slots.insert_or_assign(key, slot).first->second;
}

void GlyphAtlas::Flush() {
    if (m_pending.page < 0) return;
    const int page = m_pending.page;
    m_pending.page = -1;
    if (static_cast<std::size_t>(page) >= m_pages.size()) return;
    const SDL_Rect rect{m_pending.left, m_pending.y, m_pending.right - m_pending.left, m_pending.h};
    if (rect.w <= 0 || rect.h <= 0) return;
    if (!SDL_UpdateTexture(m_pages[static_cast<std::size_t>(page)]->texture, &rect,
                           m_strip.data() + m_pending.left, kPageSize * 4))
        return;
    ++m_uploads;
    m_uploadBytes += static_cast<std::uint64_t>(rect.w) * static_cast<std::uint64_t>(rect.h) * 4u;
}

void GlyphAtlas::Touch(const int page, const std::uint64_t frame) {
    if (page >= 0 && static_cast<std::size_t>(page) < m_pages.size())
        m_pages[static_cast<std::size_t>(page)]->lastFrame = frame;
}

void GlyphAtlas::BeginFrame(const std::uint64_t frame) {
    Flush();
    // Pages over the budget were added by a frame that needed more room than
    // the budget held. Give them back: the page holding the fewest glyphs
    // drawn last frame goes first (its stale glyphs are the cheapest to lose).
    while (m_pages.size() > m_maxPages) {
        std::size_t victim = 0;
        std::size_t fewest = std::numeric_limits<std::size_t>::max();
        for (std::size_t index = 0; index < m_pages.size(); ++index) {
            std::size_t live = 0;
            for (const Key& key : m_pages[index]->keys)
                if (const auto found = m_slots.find(key);
                    found != m_slots.end() && found->second.lastFrame + 1 >= frame)
                    ++live;
            if (live < fewest ||
                (live == fewest && m_pages[index]->lastFrame < m_pages[victim]->lastFrame)) {
                fewest = live;
                victim = index;
            }
        }
        DestroyPage(victim);
        ++m_pageEvictions;
    }
}

void GlyphAtlas::Clear() {
    m_pending.page = -1;
    m_slots.clear();
    m_oversized.clear();
    for (auto& page : m_pages) {
        page->keys.clear();
        page->packer.Reset();
    }
    ++m_epoch;
}

void GlyphAtlas::Release() {
    m_pending.page = -1;
    m_slots.clear();
    m_oversized.clear();
    for (auto& page : m_pages)
        if (page->texture) SDL_DestroyTexture(page->texture);
    m_pages.clear();
    ++m_epoch;
}

}  // namespace px::graphics
