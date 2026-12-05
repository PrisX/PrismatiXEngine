// Renderer2D: text rasterising, caching, layout and drawing.
#include "Engine/Graphics/Renderer2D.h"
#include "Engine/Graphics/SurfaceTexture.h"
#include "Engine/Graphics/Renderer2DInternal.h"
#include "Engine/Graphics/WebBackend.h"
#include "Engine/Diagnostics/FrameProfiler.h"

#include "Engine/Diagnostics/Diagnostic.h"
#include "Engine/Support/Logger.h"
#include "Engine/Text/Typography.h"

#include "Engine/Platform/Web/WebEffects.h"

#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_textengine.h>
#include <SDL3_ttf/SDL_ttf.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>
#include <limits>
#include <unordered_set>
#include <utility>
#include <vector>

namespace px::graphics {

namespace {
// Text that cannot be drawn would otherwise just be missing on screen.
void WarnTextOnce(const char* what, const std::string& detail) {
    static bool warned = false;
    if (warned) return;
    warned = true;
    PX_LOG_WARN("Renderer2D: text {}: {}", what, detail);
}

// Box blur of radius `radius` along rows (step 1) or columns (step width),
// treating everything outside the buffer as transparent.
void BoxBlur(std::vector<float>& values, const int width, const int height, const int radius,
             const bool rows) {
    const int lines = rows ? height : width;
    const int length = rows ? width : height;
    const std::size_t step = rows ? 1u : static_cast<std::size_t>(width);
    std::vector<float> line(static_cast<std::size_t>(length));
    const float scale = 1.0f / static_cast<float>(radius * 2 + 1);
    for (int index = 0; index < lines; ++index) {
        const std::size_t start = rows ? static_cast<std::size_t>(index) * width
                                       : static_cast<std::size_t>(index);
        for (int at = 0; at < length; ++at) line[at] = values[start + at * step];
        float sum = 0.0f;
        for (int at = 0; at <= radius && at < length; ++at) sum += line[at];
        for (int at = 0; at < length; ++at) {
            values[start + at * step] = sum * scale;
            if (at + radius + 1 < length) sum += line[at + radius + 1];
            if (at - radius >= 0) sum -= line[at - radius];
        }
    }
}

// Thickens rendered text by `grow` and softens it by `blur` (surface pixels)
// into a new ARGB8888 surface `pad` pixels larger on every side, every pixel
// `color` with the processed coverage as its alpha. Growth reads a chamfer
// distance (5-7-11, nearly round) from the half-covered pixels, two passes
// whatever the width, so a shadow under a 12 px outline costs what a 1 px
// bold does.
SDL_Surface* BakeTextSurface(SDL_Surface* source, const float grow, const float blur,
                             const int pad, const Color color) {
    SDL_Surface* converted = source->format == SDL_PIXELFORMAT_ARGB8888
        ? source : SDL_ConvertSurface(source, SDL_PIXELFORMAT_ARGB8888);
    if (!converted) return nullptr;
    const int width = converted->w + pad * 2, height = converted->h + pad * 2;
    const auto at = [width](const int x, const int y) {
        return static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
               static_cast<std::size_t>(x);
    };
    std::vector<float> coverage(static_cast<std::size_t>(width) * height, 0.0f);
    for (int y = 0; y < converted->h; ++y) {
        const auto* row = reinterpret_cast<const std::uint32_t*>(
            static_cast<const std::uint8_t*>(converted->pixels) + y * converted->pitch);
        for (int x = 0; x < converted->w; ++x)
            coverage[at(x + pad, y + pad)] = static_cast<float>(row[x] >> 24) / 255.0f;
    }
    if (converted != source) SDL_DestroySurface(converted);
    if (grow > 0.0f) {
        constexpr float kFar = 1.0e9f;
        std::vector<float> distance(coverage.size(), kFar);
        for (std::size_t index = 0; index < coverage.size(); ++index)
            if (coverage[index] >= 0.5f) distance[index] = 0.0f;
        struct Step {
            int dx, dy;
            float cost;
        };
        static constexpr Step kBefore[] = {{-1, 0, 1.0f}, {-1, -1, 1.4f}, {0, -1, 1.0f},
                                           {1, -1, 1.4f}, {-2, -1, 2.2f}, {-1, -2, 2.2f},
                                           {1, -2, 2.2f}, {2, -1, 2.2f}};
        const auto relax = [&](const int x, const int y, const int sign) {
            float best = distance[at(x, y)];
            for (const Step& step : kBefore) {
                const int nx = x + step.dx * sign, ny = y + step.dy * sign;
                if (nx < 0 || ny < 0 || nx >= width || ny >= height) continue;
                best = std::min(best, distance[at(nx, ny)] + step.cost);
            }
            distance[at(x, y)] = best;
        };
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x) relax(x, y, 1);
        for (int y = height - 1; y >= 0; --y)
            for (int x = width - 1; x >= 0; --x) relax(x, y, -1);
        // A pixel `d` from a covered centre lies about d - 0.5 beyond the
        // glyph's edge; the grown edge covers it by what remains of `grow`.
        for (std::size_t index = 0; index < coverage.size(); ++index)
            coverage[index] = std::max(coverage[index],
                                       std::clamp(grow + 1.0f - distance[index], 0.0f, 1.0f));
    }
    if (blur > 0.0f) {
        // Two box passes each way approximate a Gaussian `blur` wide.
        const int radius = std::max(1, static_cast<int>(std::lround(blur * 0.5f)));
        for (int pass = 0; pass < 2; ++pass) {
            BoxBlur(coverage, width, height, radius, true);
            BoxBlur(coverage, width, height, radius, false);
        }
    }
    SDL_Surface* baked = SDL_CreateSurface(width, height, SDL_PIXELFORMAT_ARGB8888);
    if (!baked) return nullptr;
    const std::uint32_t rgb = (static_cast<std::uint32_t>(color.r) << 16) |
                              (static_cast<std::uint32_t>(color.g) << 8) | color.b;
    for (int y = 0; y < height; ++y) {
        auto* row = reinterpret_cast<std::uint32_t*>(static_cast<std::uint8_t*>(baked->pixels) +
                                                     y * baked->pitch);
        for (int x = 0; x < width; ++x) {
            const auto alpha = static_cast<std::uint32_t>(
                std::lround(std::clamp(coverage[at(x, y)], 0.0f, 1.0f) * color.a));
            row[x] = (alpha << 24) | rgb;
        }
    }
    return baked;
}

// The outline a label used to draw by stamping its unoutlined glyphs at every
// whole logical-pixel offset (dx, dy) with 0 < dx*dx + dy*dy <= radius^2,
// baked into one surface `pad` pixels larger on every side. Stamps of one
// colour composite to 1 - prod(1 - coverage), so the union is
// 1 - exp(sum(log(1 - coverage))): the sum over a disc of offsets is a
// per-row run of strided prefix sums, (2 * radius + 1) reads a pixel instead
// of up to 440 draws a frame. Offsets step `step` surface pixels (the text
// supersample), as the stamps did.
SDL_Surface* StampTextSurface(SDL_Surface* source, const int radius, const int step, const int pad,
                              const Color color) {
    SDL_Surface* converted = source->format == SDL_PIXELFORMAT_ARGB8888
        ? source : SDL_ConvertSurface(source, SDL_PIXELFORMAT_ARGB8888);
    if (!converted) return nullptr;
    const int width = converted->w + pad * 2, height = converted->h + pad * 2;
    const auto at = [width](const int x, const int y) {
        return static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
               static_cast<std::size_t>(x);
    };
    // log(1 - coverage); a fully covered pixel is clamped so the sum stays
    // finite (its union rounds to full coverage either way).
    std::vector<double> clear(static_cast<std::size_t>(width) * height, 0.0);
    for (int y = 0; y < converted->h; ++y) {
        const auto* row = reinterpret_cast<const std::uint32_t*>(
            static_cast<const std::uint8_t*>(converted->pixels) + y * converted->pitch);
        for (int x = 0; x < converted->w; ++x) {
            const double coverage = std::min(static_cast<double>(row[x] >> 24) / 255.0, 1.0 - 1e-6);
            clear[at(x + pad, y + pad)] = std::log1p(-coverage);
        }
    }
    if (converted != source) SDL_DestroySurface(converted);
    // prefix[x] = clear[x] + clear[x - step] + clear[x - 2 * step] + ...
    std::vector<double> prefix(clear.size(), 0.0);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
            prefix[at(x, y)] = clear[at(x, y)] + (x >= step ? prefix[at(x - step, y)] : 0.0);
    // Sum of clear[x + step * k, y] for |k| <= reach, within the row.
    const auto run = [&](const int x, const int y, const int reach) {
        int high = x + step * reach;
        if (high >= width) high -= (high - (width - 1) + step - 1) / step * step;
        const int low = x - step * (reach + 1);
        return prefix[at(high, y)] - (low >= 0 ? prefix[at(low, y)] : 0.0);
    };
    std::vector<int> reaches;
    for (int dy = -radius; dy <= radius; ++dy) {
        int reach = 0;
        while ((reach + 1) * (reach + 1) + dy * dy <= radius * radius) ++reach;
        reaches.push_back(reach);
    }
    SDL_Surface* baked = SDL_CreateSurface(width, height, SDL_PIXELFORMAT_ARGB8888);
    if (!baked) return nullptr;
    const std::uint32_t rgb = (static_cast<std::uint32_t>(color.r) << 16) |
                              (static_cast<std::uint32_t>(color.g) << 8) | color.b;
    for (int y = 0; y < height; ++y) {
        auto* row = reinterpret_cast<std::uint32_t*>(static_cast<std::uint8_t*>(baked->pixels) +
                                                     y * baked->pitch);
        for (int x = 0; x < width; ++x) {
            // The glyphs' own position is not a stamp: the fill covers it.
            double sum = -clear[at(x, y)];
            for (int dy = -radius; dy <= radius; ++dy) {
                const int sy = y - dy * step;
                if (sy >= 0 && sy < height)
                    sum += run(x, sy, reaches[static_cast<std::size_t>(dy + radius)]);
            }
            const double coverage = std::clamp(1.0 - std::exp(sum), 0.0, 1.0);
            const auto alpha = static_cast<std::uint32_t>(std::lround(coverage * color.a));
            row[x] = (alpha << 24) | rgb;
        }
    }
    return baked;
}
}  // namespace

const Renderer2D::CachedText* Renderer2D::AcquireText(const std::string& text, const std::string& fontPath,
                                                      int size, Color color, int outline, int wrap,
                                                      HorizontalAlignment alignment,
                                                      const text::TextOrientation orientation) {
    return AcquireText(text, fontPath, size, color, outline, wrap, alignment, orientation, TextRaster{});
}

const Renderer2D::CachedText* Renderer2D::AcquireText(const std::string& text, const std::string& fontPath,
                                                      int size, Color color, int outline, int wrap,
                                                      HorizontalAlignment alignment,
                                                      const text::TextOrientation orientation,
                                                      const TextRaster raster) {
    const int ss = m_effectiveTextSupersample;
    const int stamp = std::max(0, raster.stamp);
    const bool baked = raster.grow > 0.0f || raster.blur > 0.0f || stamp > 0;
    // The locale is not part of the key: changing it clears the cache.
    const TextCacheKey key{
        .text = text,
        .font = fontPath,
        .size = size,
        .color = (static_cast<std::uint32_t>(color.r) << 24) |
                 (static_cast<std::uint32_t>(color.g) << 16) |
                 (static_cast<std::uint32_t>(color.b) << 8) | color.a,
        .outline = outline,
        .wrap = wrap,
        .supersample = ss,
        .alignment = static_cast<int>(alignment),
        .orientation = orientation == text::TextOrientation::Vertical ? 1 : 0,
        .grow = baked ? static_cast<int>(std::lround(raster.grow * 100.0f)) : 0,
        .blur = baked ? static_cast<int>(std::lround(raster.blur * 100.0f)) : 0,
        .stamp = stamp,
    };
    if (const CachedText* cached = m_textCache.Find(key, m_frameIndex)) return cached;
    // "\r\n" and "\r" break lines like "\n"; tabs draw as spaces and other
    // control characters are left out instead of drawing missing-glyph boxes.
    // A trailing line break starts no visible line.
    std::string drawable = text::MakeDrawable(text);
    while (!drawable.empty() && drawable.back() == '\n') drawable.pop_back();
    if (drawable.empty()) return nullptr;

    diag::FrameProfiler::Instance().Note("text-raster");

    TTF_Font* font = m_assets.Font(fontPath, size * ss, outline * ss);
    if (!font) {
        WarnTextOnce("font unavailable", fontPath);
        return nullptr;
    }
    m_textLayout.ConfigureFont(font, drawable);
    if (orientation == text::TextOrientation::Vertical)
        (void)TTF_SetFontDirection(font, TTF_DIRECTION_TTB);

    // Baked text is drawn white and recoloured with its processed coverage.
    const SDL_Color col =
        baked ? SDL_Color{255, 255, 255, 255} : SDL_Color{color.r, color.g, color.b, color.a};
    const auto wrapAlignment = alignment == HorizontalAlignment::Center  ? TTF_HORIZONTAL_ALIGN_CENTER
                               : alignment == HorizontalAlignment::Right ? TTF_HORIZONTAL_ALIGN_RIGHT
                                                                         : TTF_HORIZONTAL_ALIGN_LEFT;
    TTF_SetFontWrapAlignment(font, wrapAlignment);
    // wrap < 0: the text is already broken into lines; break only at newlines.
    // Unwrapped text with a newline also breaks there: TTF_RenderText_Blended
    // would draw the newline as a glyph.
    const bool lines = wrap != 0 || drawable.find('\n') != std::string::npos;
    SDL_Surface* surface = lines ? TTF_RenderText_Blended_Wrapped(font, drawable.c_str(), drawable.size(),
                                                                  col, wrap > 0 ? wrap * ss : 0)
                                 : TTF_RenderText_Blended(font, drawable.c_str(), drawable.size(), col);
    TTF_SetFontWrapAlignment(font, TTF_HORIZONTAL_ALIGN_LEFT);
    if (!surface) {
        WarnTextOnce("rasterizing failed", SDL_GetError());
        return nullptr;
    }
    CachedText entry;
    if (stamp > 0) {
        entry.pad = stamp;
        SDL_Surface* processed = StampTextSurface(surface, stamp, ss, entry.pad * ss, color);
        SDL_DestroySurface(surface);
        if (!processed) {
            WarnTextOnce("outline baking failed", SDL_GetError());
            return nullptr;
        }
        surface = processed;
    } else if (baked) {
        // The margin is whole logical pixels so the glyphs keep their grid.
        const float grow = raster.grow * static_cast<float>(ss);
        const float blur = raster.blur * static_cast<float>(ss);
        const int reach = static_cast<int>(std::ceil(grow)) +
                          (blur > 0.0f ? 2 * std::max(1, static_cast<int>(std::lround(blur * 0.5f))) : 0) + 1;
        entry.pad = (reach + ss - 1) / ss;
        SDL_Surface* processed = BakeTextSurface(surface, grow, blur, entry.pad * ss, color);
        SDL_DestroySurface(surface);
        if (!processed) {
            WarnTextOnce("effect baking failed", SDL_GetError());
            return nullptr;
        }
        surface = processed;
    }
#if defined(PRISMATIX_WEB_GL_EFFECTS)
    entry.texture = CreateWebTextureFromSurface(m_renderer, surface);
#else
    entry.texture = CreateTextureFromSurface(m_renderer, surface);
#endif
    const std::size_t bytes =
        static_cast<std::size_t>(surface->w) * static_cast<std::size_t>(surface->h) * 4u;
    entry.w = surface->w / ss;
    entry.h = surface->h / ss;
    SDL_DestroySurface(surface);
    if (!entry.texture) {
        WarnTextOnce("texture upload failed", SDL_GetError());
        return nullptr;
    }
    SDL_SetTextureBlendMode(entry.texture, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(entry.texture, SDL_SCALEMODE_LINEAR);

    ++m_textRasters;
    ++m_frameTextRasters;
    ++m_stringRasters;
    m_stringUploadBytes += bytes;
    MixDigest(m_textRasters);
    return m_textCache.Insert(key, entry, bytes, m_frameIndex);
}

void Renderer2D::DrawText(const std::string& text, float x, float y, const std::string& fontPath, int size,
                          Color color, std::uint8_t alpha, int wrap) {
    if (m_textAtlasEnabled) {
        if (AtlasText* laid = AcquireAtlasText(text, fontPath, size, wrap, HorizontalAlignment::Left);
            laid && !laid->unsupported) {
            if (laid->rasterW <= 0 || laid->rasterH <= 0) return;
            if (DrawAtlasText(*laid, x, y, color, alpha, std::string::npos)) return;
        }
    }
    const CachedText* t = AcquireText(text, fontPath, size, color, 0, wrap);
    if (t) {
        Blit(t->texture, {x, y, static_cast<float>(t->w), static_cast<float>(t->h)}, alpha);
    }
}

// (x, y) is where the glyphs' own box starts; the texture's margin lies
// around it. Without slant, gradient or reveal this is one Blit. Otherwise
// each line is a strip of quads: slanted about its baseline, with the
// gradient's stops as extra rows (vertical) or columns (horizontal) of vertex
// colours, and cut to what a typewriter has revealed. Cutting the geometry
// rather than clipping keeps a revealed edge on the italic slant.
void Renderer2D::DrawTextQuad(const CachedText& text, const float x, const float y,
                              const std::uint8_t alpha, const TextQuadStyle& style,
                              const TextReveal* reveal) {
    const float pad = static_cast<float>(text.pad);
    const float width = static_cast<float>(text.w), height = static_cast<float>(text.h);
    if (!reveal && style.slant == 0.0f && !style.gradient) {
        Blit(text.texture, {x - pad, y - pad, width, height}, alpha);
        return;
    }
    // Local coordinates: 0 is the glyph box's top-left, the texture spans
    // -pad .. size - pad.
    const float innerHeight = height - pad * 2.0f;
    const float skip = style.lineSkip > 0.0f ? style.lineSkip : std::max(1.0f, innerHeight);
    const float lineHeight = style.lineHeight > 0.0f ? style.lineHeight : skip;
    const int lines = std::max(1, static_cast<int>(std::lround((innerHeight - lineHeight) / skip)) + 1);
    // A reveal past the last line found here shows everything.
    const bool cut = reveal && reveal->line < lines;
    const int drawnLines = cut ? reveal->line + 1 : lines;
    const auto colorAt = [&](const float localX, const float localY, const int line) {
        if (!style.gradient) return Color{255, 255, 255, alpha};
        float t = 0.0f;
        if (style.horizontal) {
            const float left = style.right > style.left ? style.left - x : 0.0f;
            const float right = style.right > style.left ? style.right - x : width - pad * 2.0f;
            t = right > left ? (localX - left) / (right - left) : 0.0f;
        } else {
            t = (localY - static_cast<float>(line) * skip) / std::max(1.0f, lineHeight);
        }
        t = std::clamp(t, 0.0f, 1.0f);
        const auto mix = [t](const std::uint8_t a, const std::uint8_t b) {
            return static_cast<std::uint8_t>(std::lround(a + (static_cast<float>(b) - a) * t));
        };
        Color color{mix(style.from.r, style.to.r), mix(style.from.g, style.to.g),
                     mix(style.from.b, style.to.b), mix(style.from.a, style.to.a)};
        color.a = static_cast<std::uint8_t>((static_cast<int>(color.a) * alpha + 127) / 255);
        return color;
    };
    std::vector<float> stops;
    if (style.gradient && style.horizontal && style.right > style.left)
        stops = {style.left - x, style.right - x};
    const std::pair<float, float> whole{-pad, width - pad};
    std::vector<SDL_Vertex> vertices;
    std::vector<int> indices;
    std::vector<float> columns;
    std::vector<float> rows;
    for (int line = 0; line < drawnLines; ++line) {
        const float top = static_cast<float>(line) * skip;
        const float stripTop = line == 0 ? -pad : top;
        const float stripBottom = line == lines - 1 ? height - pad : top + skip;
        rows.assign({stripTop, stripBottom});
        if (style.gradient && !style.horizontal)
            for (const float stop : {top, top + lineHeight})
                if (stop > stripTop && stop < stripBottom) rows.push_back(stop);
        std::sort(rows.begin(), rows.end());
        const float baseline = top + style.ascent;
        const bool partial = cut && line == reveal->line;
        const auto* spans = partial ? reveal->spans.data() : &whole;
        const std::size_t spanCount = partial ? reveal->spans.size() : 1;
        for (std::size_t span = 0; span < spanCount; ++span) {
            const float from = std::max(-pad, spans[span].first);
            const float to = std::min(width - pad, spans[span].second);
            if (to <= from) continue;
            columns.assign({from, to});
            for (const float stop : stops)
                if (stop > from && stop < to) columns.push_back(stop);
            std::sort(columns.begin(), columns.end());
            const int first = static_cast<int>(vertices.size());
            for (const float row : rows)
                for (const float column : columns) {
                    const Vec2 point = TransformPoint({x + column + (baseline - row) * style.slant, y + row});
                    vertices.push_back({{point.x, point.y},
                                        ToFColor(TransformColor(colorAt(column, row, line))),
                                        {(column + pad) / width, (row + pad) / height}});
                }
            const int across = static_cast<int>(columns.size());
            for (std::size_t row = 0; row + 1 < rows.size(); ++row)
                for (int column = 0; column + 1 < across; ++column) {
                    const int a = first + static_cast<int>(row) * across + column;
                    const int b = a + 1, c = a + across + 1, d = a + across;
                    indices.insert(indices.end(), {a, b, c, a, c, d});
                }
        }
    }
    if (indices.empty()) return;
    RenderGeometry(text.texture, vertices.data(), static_cast<int>(vertices.size()),
                   indices.data(), static_cast<int>(indices.size()));
}

void Renderer2D::SetTextLineMetrics(const std::string& fontPath, const int size,
                                    TextQuadStyle& style) {
    const int ss = m_effectiveTextSupersample;
    if (TTF_Font* font = m_assets.Font(fontPath, size * ss, 0)) {
        style.ascent = static_cast<float>(TTF_GetFontAscent(font)) / static_cast<float>(ss);
        style.lineHeight = static_cast<float>(TTF_GetFontHeight(font)) / static_cast<float>(ss);
        style.lineSkip = static_cast<float>(TTF_GetFontLineSkip(font)) / static_cast<float>(ss);
    }
}

bool Renderer2D::RevealOf(const std::string& text, const std::size_t revealBytes,
                          const std::string& fontPath, const int size, const int wrapWidth,
                          const HorizontalAlignment alignment, const CachedText& texture,
                          TextReveal& reveal) {
    // SDL_ttf breaks a width-wrapped text itself; where is not known here.
    if (wrapWidth > 0) return false;
    std::string full = text::MakeDrawable(text);
    while (!full.empty() && full.back() == '\n') full.pop_back();
    std::string shown = text::MakeDrawable(std::string_view(text).substr(0, revealBytes));
    // Trailing blanks draw nothing; a reflowed full line drops the spaces a
    // line break replaces, which the prefix may still end with.
    while (!shown.empty() && (shown.back() == '\n' || shown.back() == ' ' || shown.back() == '\t'))
        shown.pop_back();
    if (full.compare(0, shown.size(), shown) != 0) return false;
    reveal = {};
    if (shown.empty()) return true;
    const std::size_t lastBreak = shown.rfind('\n');
    const std::size_t lineStart = lastBreak == std::string::npos ? 0 : lastBreak + 1;
    reveal.line = static_cast<int>(std::count(shown.begin(), shown.end(), '\n'));
    const std::size_t visible = shown.size() - lineStart;
    std::size_t lineEnd = full.find('\n', lineStart);
    if (lineEnd == std::string::npos) lineEnd = full.size();
    std::string_view line = std::string_view(full).substr(lineStart, lineEnd - lineStart);
    // SDL_ttf aligns each line on its width without trailing blanks.
    while (!line.empty() && (line.back() == ' ' || line.back() == '\t')) line.remove_suffix(1);
    // Measured at the raster size, so positions match the texture's pixels.
    const int ss = m_effectiveTextSupersample;
    const float scale = 1.0f / static_cast<float>(ss);
    const text::TextLayout layout = m_textLayout.Layout(line, fontPath, size * ss, 0);
    const float pad = static_cast<float>(texture.pad);
    const float inner = static_cast<float>(texture.w) - pad * 2.0f;
    const float lineWidth = layout.Size().x * scale;
    const float offset = alignment == HorizontalAlignment::Center ? std::max(0.0f, (inner - lineWidth) * 0.5f)
                       : alignment == HorizontalAlignment::Right ? std::max(0.0f, inner - lineWidth)
                       : 0.0f;
    struct Cell {
        float left;
        float right;
        bool shown;
    };
    std::vector<Cell> cells;
    cells.reserve(layout.Clusters().size());
    for (const auto& cluster : layout.Clusters()) {
        if (cluster.line != 0) continue;
        cells.push_back({offset + cluster.bounds.x * scale,
                         offset + (cluster.bounds.x + cluster.bounds.w) * scale,
                         cluster.byteStart < visible});
    }
    // Clusters in visual order: a right-to-left run reveals from its right.
    std::sort(cells.begin(), cells.end(), [](const Cell& a, const Cell& b) { return a.left < b.left; });
    // Each maximal run of revealed clusters becomes one span. Its edges lie
    // between the last revealed and the first hidden glyph, or reach the
    // texture's margin where nothing hidden follows, so outlines and shadows
    // of the revealed glyphs are kept whole.
    const float far = static_cast<float>(texture.w);
    const auto between = [](const float a, const float b) { return (a + b) * 0.5f; };
    for (std::size_t index = 0; index < cells.size();) {
        if (!cells[index].shown) {
            ++index;
            continue;
        }
        std::size_t last = index;
        float right = cells[index].right;
        while (last + 1 < cells.size() && cells[last + 1].shown)
            right = std::max(right, cells[++last].right);
        // Ink boxes leave a gap between glyphs: the edge goes to the hidden
        // glyph's ink, or halfway where the boxes overlap.
        const float left = index == 0 ? -far
            : cells[index - 1].right <= cells[index].left ? cells[index - 1].right
            : between(cells[index - 1].right, cells[index].left);
        const float end = last + 1 == cells.size() ? far
            : right <= cells[last + 1].left ? cells[last + 1].left
            : between(right, cells[last + 1].left);
        reveal.spans.emplace_back(left, end);
        index = last + 1;
    }
    // A line the layout could not split into clusters shows whole once begun.
    if (cells.empty()) reveal.spans.emplace_back(-far, far);
    return true;
}

void Renderer2D::DrawTextOutline(const std::string& text, float x, float y, const std::string& fontPath,
                                 int size, Color textColor, Color outlineColor, int outlineSize,
                                 std::uint8_t alpha, bool shadow, int wrap) {
    if (shadow) {
        const Color black{ 0, 0, 0, 255 };
        const CachedText* s = AcquireText(text, fontPath, size, black, 0, wrap);
        if (s) {
            const auto sa = static_cast<std::uint8_t>(alpha * 0.35f);
            Blit(s->texture, {x + 3, y + 3, static_cast<float>(s->w), static_cast<float>(s->h)}, sa);
        }
    }

    if (outlineSize > 0) {
        const CachedText* o = AcquireText(text, fontPath, size, outlineColor, outlineSize, wrap);
        if (o) {
            Blit(o->texture, {x, y, static_cast<float>(o->w), static_cast<float>(o->h)}, alpha);
        }
    }

    const CachedText* f = AcquireText(text, fontPath, size, textColor, 0, wrap);
    if (f) {
        const float ox = static_cast<float>(outlineSize);
        Blit(f->texture, {x + ox, y + ox, static_cast<float>(f->w), static_cast<float>(f->h)}, alpha);
    }
}

Vec2 Renderer2D::MeasureText(const std::string& text, const std::string& fontPath, int size, int wrap) {
    return LayoutText(text, fontPath, size, wrap).Size();
}

text::TextLayout Renderer2D::LayoutText(
    const std::string& value, const std::string& fontPath, const int size,
    const int wrap, const text::TextOrientation orientation,
    const std::size_t verticalRows) const {
    return m_textLayout.Layout(value, fontPath, size, wrap, orientation,
                               verticalRows);
}

void Renderer2D::DrawTextLayout(const text::TextLayout& layout,
                                const Vec2 origin,
                                const std::string& fontPath, const int size,
                                const Color color, const std::uint8_t alpha) {
    if (layout.Orientation() == text::TextOrientation::Horizontal) {
        DrawText(layout.Text(), origin.x, origin.y, fontPath, size, color,
                 alpha);
        return;
    }
    for (const auto& cluster : layout.Clusters()) {
        if (cluster.byteStart + cluster.byteLength > layout.Text().size())
            continue;
        const std::string glyph = layout.Text().substr(cluster.byteStart,
                                                       cluster.byteLength);
        const Rect cell{origin.x + cluster.bounds.x,
                        origin.y + cluster.bounds.y, cluster.bounds.w,
                        cluster.bounds.h};
        const CachedText* rendered = AcquireText(
            glyph, fontPath, size, color, 0, 0, HorizontalAlignment::Left,
            cluster.rotated ? text::TextOrientation::Horizontal
                            : text::TextOrientation::Vertical);
        if (!rendered) continue;
        const Vec2 extent{static_cast<float>(rendered->w),
                          static_cast<float>(rendered->h)};
        const Vec2 draw{cell.x + (cell.w - extent.x) * 0.5f,
                        cell.y + (cell.h - extent.y) * 0.5f};
        if (cluster.rotated) {
            const Vec2 center{cell.x + cell.w * 0.5f,
                              cell.y + cell.h * 0.5f};
            PushTransform(center, {1.0f, 1.0f}, 90.0f);
            Blit(rendered->texture,
                 {draw.x, draw.y, extent.x, extent.y}, alpha);
            PopTransform();
        } else {
            Blit(rendered->texture,
                 {draw.x, draw.y, extent.x, extent.y}, alpha);
        }
    }
}

void Renderer2D::SetTextLocale(
    std::string locale, std::vector<std::string> fontFallbackChain) {
    if (locale.empty()) locale = "und";
    const bool localeChanged = m_textLayout.Locale() != locale;
    const bool fontsChanged =
        m_assets.SetFontFallbackChain(std::move(fontFallbackChain));
    if (localeChanged) m_textLayout.SetLocale(std::move(locale));
    if (localeChanged || fontsChanged) ClearTextCache();
}

void Renderer2D::ClearTextCache() {
    m_textLayout.ClearCache();
    m_opticalOffsets.clear();
    m_lastOptical.valid = false;
    m_textCache.Clear();
    m_atlasTexts.Clear();
    m_glyphAtlas.Clear();
}

void Renderer2D::SetTextCacheBudget(const std::size_t bytes) {
    m_textCache.SetBudget(bytes, m_frameIndex);
}

std::size_t Renderer2D::DefaultTextCacheBudgetBytes() {
    return (AssetCache::MobileTextureBudget() ? 32u : 64u) * 1024u * 1024u;
}

std::size_t Renderer2D::DefaultGlyphAtlasBudgetBytes() {
    return (AssetCache::MobileTextureBudget() ? 16u : 32u) * 1024u * 1024u;
}

Renderer2D::TextRenderStats Renderer2D::TextStatistics() const {
    TextRenderStats stats;
    stats.stringRasters = m_stringRasters;
    stats.stringUploadBytes = m_stringUploadBytes;
    stats.stringCacheBytes = m_textCache.Bytes();
    stats.stringCacheEntries = m_textCache.Size();
    stats.glyphRasters = m_glyphAtlas.GlyphRasters();
    stats.glyphUploads = m_glyphAtlas.Uploads();
    stats.glyphUploadBytes = m_glyphAtlas.UploadBytes();
    stats.atlasPageEvictions = m_glyphAtlas.PageEvictions();
    stats.atlasPages = m_glyphAtlas.Pages();
    stats.atlasBytes = m_glyphAtlas.Bytes();
    stats.atlasUsedBytes = m_glyphAtlas.UsedBytes();
    stats.atlasGlyphs = m_glyphAtlas.Glyphs();
    stats.atlasLayouts = m_atlasTexts.Size();
    stats.atlasLayoutBytes = m_atlasTexts.Bytes();
    return stats;
}

Renderer2D::AtlasText* Renderer2D::AcquireAtlasText(const std::string& text, const std::string& fontPath,
                                                    const int size, const int wrap,
                                                    const HorizontalAlignment alignment) {
    // Glyphs and quads are keyed by font object; closed fonts' pointers may
    // be reused by the fonts opened next.
    if (m_assets.FontGeneration() != m_atlasFontGeneration) {
        m_atlasFontGeneration = m_assets.FontGeneration();
        m_atlasTexts.Clear();
        m_glyphAtlas.Clear();
    }
    // The colour is in the vertices, so every colour shares one layout.
    const TextCacheKey key{
        .text = text,
        .font = fontPath,
        .size = size,
        .wrap = wrap,
        .supersample = m_effectiveTextSupersample,
        .alignment = static_cast<int>(alignment),
    };
    if (AtlasText* cached = m_atlasTexts.Find(key, m_frameIndex)) return cached;
    std::string drawable = text::MakeDrawable(text);
    while (!drawable.empty() && drawable.back() == '\n') drawable.pop_back();
    AtlasText entry;
    if (!drawable.empty() && !LayoutAtlasText(drawable, fontPath, size, wrap, alignment, entry))
        return nullptr;
    const std::size_t bytes = sizeof(AtlasText) + text.size() + fontPath.size() +
                              entry.quads.size() * (sizeof(AtlasQuad) + sizeof(void*));
    return m_atlasTexts.Insert(key, std::move(entry), bytes, m_frameIndex);
}

// Lays the text out with SDL_ttf exactly as AcquireText rasterizes it:
// TTF_RenderText_Blended_Wrapped and a TTF_Text share GetWrappedLines and the
// glyph placement of each line, and the text's draw operations say where each
// glyph image goes. A single unbroken line is sized like
// TTF_RenderText_Blended (which neither trims trailing blanks nor aligns).
bool Renderer2D::LayoutAtlasText(const std::string& drawable, const std::string& fontPath, const int size,
                                 const int wrap, const HorizontalAlignment alignment, AtlasText& out) {
    const int ss = m_effectiveTextSupersample;
    TTF_Font* font = m_assets.Font(fontPath, size * ss, 0);
    if (!font) return false;
    m_textLayout.ConfigureFont(font, drawable);
    const bool lines = wrap != 0 || drawable.find('\n') != std::string::npos;
    int width = 0, height = 0;
    // A text the texture path cannot rasterize draws nothing here either.
    if (!lines && (!TTF_GetStringSize(font, drawable.c_str(), drawable.size(), &width, &height) || width <= 0))
        return true;
    const auto wrapAlignment = !lines ? TTF_HORIZONTAL_ALIGN_LEFT
                               : alignment == HorizontalAlignment::Center ? TTF_HORIZONTAL_ALIGN_CENTER
                               : alignment == HorizontalAlignment::Right  ? TTF_HORIZONTAL_ALIGN_RIGHT
                                                                          : TTF_HORIZONTAL_ALIGN_LEFT;
    TTF_SetFontWrapAlignment(font, wrapAlignment);
    TTF_Text* shaped = TTF_CreateText(nullptr, font, drawable.c_str(), drawable.size());
    bool laid = shaped != nullptr;
    if (laid && wrap > 0) laid = TTF_SetTextWrapWidth(shaped, wrap * ss);
    if (laid) laid = TTF_UpdateText(shaped);
    if (laid && lines) laid = TTF_GetTextSize(shaped, &width, &height);
    if (laid && width > 0 && height > 0) {
        // Draw operations give each glyph's offset within its line; the
        // clusters give the lines' starts. A glyph's line is the nearest (by
        // its middle) that has a cluster at that start plus its offset.
        const TTF_TextData& data = *shaped->internal;
        const int lineCount = std::max(1, shaped->num_lines);
        constexpr int kNoStart = std::numeric_limits<int>::max();
        std::vector<int> lineStart(static_cast<std::size_t>(lineCount), kNoStart);
        std::unordered_set<std::uint64_t> clusterStarts;
        const auto startKey = [](const int line, const int offset) {
            return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(line)) << 32) |
                   static_cast<std::uint32_t>(offset);
        };
        for (int index = 0; index < data.num_clusters; ++index) {
            const TTF_SubString& cluster = data.clusters[index];
            if (cluster.line_index < 0 || cluster.line_index >= lineCount) continue;
            int& start = lineStart[static_cast<std::size_t>(cluster.line_index)];
            start = std::min(start, cluster.offset);
            clusterStarts.insert(startKey(cluster.line_index, cluster.offset));
        }
        const float skip = static_cast<float>(std::max(1, TTF_GetFontLineSkip(font)));
        const float lineHeight = static_cast<float>(TTF_GetFontHeight(font));
        out.quads.reserve(static_cast<std::size_t>(std::max(0, data.num_ops)));
        for (int index = 0; index < data.num_ops; ++index) {
            const TTF_DrawOperation& op = data.ops[index];
            if (op.cmd == TTF_DRAW_COMMAND_FILL) {
                out.unsupported = true;
                continue;
            }
            if (op.cmd != TTF_DRAW_COMMAND_COPY) continue;
            const TTF_CopyOperation& copy = op.copy;
            int line = 0;
            if (lineCount > 1) {
                const float middle = static_cast<float>(copy.dst.y) + static_cast<float>(copy.dst.h) * 0.5f;
                const int estimate =
                    std::clamp(static_cast<int>(std::floor(middle / skip)), 0, lineCount - 1);
                line = estimate;
                float nearest = std::numeric_limits<float>::max();
                for (int candidate = std::max(0, estimate - 1);
                     candidate <= std::min(lineCount - 1, estimate + 1); ++candidate) {
                    const int start = lineStart[static_cast<std::size_t>(candidate)];
                    if (start == kNoStart || !clusterStarts.contains(startKey(candidate, start + copy.text_offset)))
                        continue;
                    const float distance =
                        std::abs(middle - (static_cast<float>(candidate) * skip + lineHeight * 0.5f));
                    if (distance < nearest) {
                        nearest = distance;
                        line = candidate;
                    }
                }
            }
            const int start = lineStart[static_cast<std::size_t>(line)];
            AtlasQuad quad;
            quad.font = copy.glyph_font;
            quad.glyph = copy.glyph_index;
            quad.byte = static_cast<std::uint32_t>(std::max(0, (start == kNoStart ? 0 : start) + copy.text_offset));
            quad.dx = copy.dst.x;
            quad.dy = copy.dst.y;
            quad.w = copy.src.w;
            quad.h = copy.src.h;
            quad.sx = copy.src.x;
            quad.sy = copy.src.y;
            // Clipped to the box, as the texture clipped it.
            if (quad.dx < 0) {
                quad.sx -= quad.dx;
                quad.w += quad.dx;
                quad.dx = 0;
            }
            if (quad.dy < 0) {
                quad.sy -= quad.dy;
                quad.h += quad.dy;
                quad.dy = 0;
            }
            quad.w = std::min(quad.w, width - quad.dx);
            quad.h = std::min(quad.h, height - quad.dy);
            if (quad.w > 0 && quad.h > 0) out.quads.push_back(quad);
        }
    }
    if (shaped) TTF_DestroyText(shaped);
    TTF_SetFontWrapAlignment(font, TTF_HORIZONTAL_ALIGN_LEFT);
    if (!laid) return false;
    if (width <= 0 || height <= 0) {
        out.quads.clear();
        return true;
    }
    out.rasterW = width;
    out.rasterH = height;
    out.w = width / ss;
    out.h = height / ss;
    return true;
}

bool Renderer2D::ResolveAtlasText(AtlasText& text) {
    if (text.unsupported) return false;
    if (text.epoch == m_glyphAtlas.Epoch()) {
        for (const int page : text.pages) m_glyphAtlas.Touch(page, m_frameIndex);
        return true;
    }
    // Pages drawn this frame are never evicted, and every slot acquired
    // here marks its page drawn, so later acquisitions cannot invalidate
    // earlier ones.
    const std::uint64_t rasters = m_glyphAtlas.GlyphRasters();
    text.slots.assign(text.quads.size(), nullptr);
    text.pages.clear();
    bool complete = true;
    for (std::size_t index = 0; index < text.quads.size(); ++index) {
        const AtlasQuad& quad = text.quads[index];
        const GlyphAtlas::Slot* slot = m_glyphAtlas.Acquire(quad.font, quad.glyph, m_frameIndex);
        if (!slot) {
            // Too large for a page: the per-string path draws this text
            // from now on.
            text.unsupported = m_glyphAtlas.Oversized(quad.font, quad.glyph);
            complete = false;
            break;
        }
        text.slots[index] = slot;
        if (std::find(text.pages.begin(), text.pages.end(), slot->page) == text.pages.end())
            text.pages.push_back(slot->page);
    }
    m_glyphAtlas.Flush();
    if (m_glyphAtlas.GlyphRasters() != rasters) {
        // New pixels in pages other strings share: the frame changed.
        ++m_textRasters;
        ++m_frameTextRasters;
        MixDigest(m_textRasters);
    }
    text.epoch = complete ? m_glyphAtlas.Epoch() : 0;
    return complete;
}

// The quads map the glyph images exactly as the per-string texture mapped its
// pixels: raster pixel p of the box lands at x + p * w / rasterW (the
// texture's logical size is its raster size divided by the supersample,
// rounded down). Each quad takes one pixel of its glyph's transparent margin
// so linear filtering fades its edge as the texture's neighbouring pixels did;
// a side cut by the box has none, as the texture's edge had none.
bool Renderer2D::DrawAtlasText(AtlasText& text, const float x, const float y, const Color color,
                               const std::uint8_t alpha, const std::size_t visibleBytes) {
    if (!ResolveAtlasText(text)) return false;
    if (text.rasterW <= 0 || text.rasterH <= 0) return true;
    const float scaleX = static_cast<float>(text.w) / static_cast<float>(text.rasterW);
    const float scaleY = static_cast<float>(text.h) / static_cast<float>(text.rasterH);
    const Color tint = m_transformStack.back().modulate;
    const float opacity = static_cast<float>(color.a) / 255.0f * static_cast<float>(alpha) / 255.0f *
                          static_cast<float>(tint.a) / 255.0f;
    const auto channel = [](const std::uint8_t value, const std::uint8_t by) {
        return static_cast<float>(value) / 255.0f * static_cast<float>(by) / 255.0f;
    };
    // Coverage glyphs take the text colour; colour glyphs (emoji) keep their
    // own, as TTF_RenderText_Blended keeps them.
    const SDL_FColor fill{channel(color.r, tint.r), channel(color.g, tint.g), channel(color.b, tint.b), opacity};
    const SDL_FColor own{channel(255, tint.r), channel(255, tint.g), channel(255, tint.b), opacity};
    constexpr float kTexel = 1.0f / static_cast<float>(GlyphAtlas::kPageSize);
    constexpr int kMargin = GlyphAtlas::kQuadMargin;
    // One batch per page: glyphs of one colour composite the same in any order.
    for (const int page : text.pages) {
        m_atlasVertices.clear();
        m_atlasIndices.clear();
        SDL_Texture* texture = nullptr;
        for (std::size_t index = 0; index < text.quads.size(); ++index) {
            const AtlasQuad& quad = text.quads[index];
            const GlyphAtlas::Slot& slot = *text.slots[index];
            if (slot.page != page || quad.byte >= visibleBytes) continue;
            texture = slot.texture;
            slot.lastFrame = m_frameIndex;
            const int left = quad.sx == 0 ? kMargin : 0, top = quad.sy == 0 ? kMargin : 0;
            const int right = quad.sx + quad.w >= slot.w ? kMargin : 0;
            const int bottom = quad.sy + quad.h >= slot.h ? kMargin : 0;
            const float x0 = x + static_cast<float>(quad.dx - left) * scaleX;
            const float x1 = x + static_cast<float>(quad.dx + quad.w + right) * scaleX;
            const float y0 = y + static_cast<float>(quad.dy - top) * scaleY;
            const float y1 = y + static_cast<float>(quad.dy + quad.h + bottom) * scaleY;
            const float u0 = static_cast<float>(slot.x + quad.sx - left) * kTexel;
            const float u1 = static_cast<float>(slot.x + quad.sx + quad.w + right) * kTexel;
            const float v0 = static_cast<float>(slot.y + quad.sy - top) * kTexel;
            const float v1 = static_cast<float>(slot.y + quad.sy + quad.h + bottom) * kTexel;
            const SDL_FColor tone = slot.color ? own : fill;
            const Vec2 p0 = TransformPoint({x0, y0}), p1 = TransformPoint({x1, y0}),
                       p2 = TransformPoint({x1, y1}), p3 = TransformPoint({x0, y1});
            const int first = static_cast<int>(m_atlasVertices.size());
            m_atlasVertices.push_back({{p0.x, p0.y}, tone, {u0, v0}});
            m_atlasVertices.push_back({{p1.x, p1.y}, tone, {u1, v0}});
            m_atlasVertices.push_back({{p2.x, p2.y}, tone, {u1, v1}});
            m_atlasVertices.push_back({{p3.x, p3.y}, tone, {u0, v1}});
            m_atlasIndices.insert(m_atlasIndices.end(),
                                  {first, first + 1, first + 2, first, first + 2, first + 3});
        }
        if (!m_atlasIndices.empty())
            RenderGeometry(texture, m_atlasVertices.data(), static_cast<int>(m_atlasVertices.size()),
                           m_atlasIndices.data(), static_cast<int>(m_atlasIndices.size()));
    }
    return true;
}

void Renderer2D::SetTextSupersample(int factor) {
    factor = std::clamp(factor, 1, 4);
    m_textSamplingMode = TextSamplingMode::Fixed;
    m_fixedTextSupersample = factor;
    if (factor == m_effectiveTextSupersample) {
        return;
    }
    m_effectiveTextSupersample = factor;
    ClearTextCache();
}

namespace {
// CJK ideographs, kana, Hangul and fullwidth forms take the ideographic
// reference; everything below U+2E80 (Latin, digits, Greek, Cyrillic,
// punctuation) the capital one.
bool HasIdeographicText(const std::string_view text) {
    for (std::size_t index = 0; index < text.size();) {
        const auto lead = static_cast<unsigned char>(text[index]);
        if (lead < 0x80) {
            ++index;
            continue;
        }
        const std::size_t length = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
        if (index + length > text.size()) break;
        std::uint32_t code = length == 4 ? lead & 0x07u : length == 3 ? lead & 0x0Fu : lead & 0x1Fu;
        for (std::size_t next = 1; next < length; ++next)
            code = (code << 6) | (static_cast<unsigned char>(text[index + next]) & 0x3Fu);
        // Variation selectors ride on the letter before them.
        if (code >= 0x2E80 && !(code >= 0xFE00 && code <= 0xFE0F)) return true;
        index += length;
    }
    return false;
}
}  // namespace

float Renderer2D::OpticalCenterOffset(const std::string_view text, const std::string& fontPath,
                                      const int size) {
    if (size <= 0) return 0.0f;
    const bool ideographic = HasIdeographicText(text);
    const int ss = m_effectiveTextSupersample;
    if (m_lastOptical.valid && m_lastOptical.size == size && m_lastOptical.supersample == ss &&
        m_lastOptical.ideographic == ideographic && m_lastOptical.font == fontPath)
        return m_lastOptical.offset;
    const auto remember = [&](const float offset) {
        m_lastOptical = {fontPath, size, ss, ideographic, offset, true};
        return offset;
    };
    std::string key = fontPath;
    key += '|';
    key += std::to_string(size);
    key += '|';
    key += std::to_string(ss);
    key += ideographic ? "|i" : "|c";
    if (const auto found = m_opticalOffsets.find(key); found != m_opticalOffsets.end())
        return remember(found->second);
    float offset = 0.0f;
    // The font the text is rasterised with (fallbacks included), at the same
    // supersampled size, so the metrics are those of the drawn pixels.
    if (TTF_Font* font = m_assets.Font(fontPath, size * ss, 0)) {
        int minY = 0, maxY = 0;
        bool measured = ideographic &&
            TTF_GetGlyphMetrics(font, 0x4E2D, nullptr, nullptr, &minY, &maxY, nullptr) && maxY > minY;
        if (!measured)
            measured = TTF_GetGlyphMetrics(font, 'H', nullptr, nullptr, &minY, &maxY, nullptr) && maxY > minY;
        if (measured) {
            // Rows from the top of the line box: the baseline is `ascent`
            // down; the glyph's ink spans minY..maxY above it.
            const float ascent = static_cast<float>(TTF_GetFontAscent(font));
            const float lineBox = static_cast<float>(TTF_GetFontHeight(font));
            const float ink = ascent - (static_cast<float>(minY) + static_cast<float>(maxY)) * 0.5f;
            offset = (lineBox * 0.5f - ink) / static_cast<float>(ss);
            // A font with nonsensical metrics must not throw text away.
            const float limit = static_cast<float>(size) * 0.25f;
            offset = std::clamp(offset, -limit, limit);
        }
    }
    m_opticalOffsets.emplace(std::move(key), offset);
    return remember(offset);
}

void Renderer2D::DrawTextInRect(const std::string& text, const Rect& bounds,
                                const std::string& fontPath, int size, Color color,
                                HorizontalAlignment horizontal, VerticalAlignment vertical,
                                bool wrap, std::uint8_t alpha,
                                int outlineSize, Color outlineColor, bool newlinesOnly,
                                const std::string_view opticalReference,
                                const TextEffects& effects, const std::size_t revealBytes) {
    const int wrapWidth = newlinesOnly ? -1 : wrap ? std::max(1, static_cast<int>(std::floor(bounds.w))) : 0;
    // Centred text is centred on its letters (see OpticalCenterOffset); Top
    // and Bottom keep the line box flush with the edge.
    const float optical =
        vertical == VerticalAlignment::Center
            ? OpticalCenterOffset(opticalReference.empty() ? std::string_view(text) : opticalReference,
                                  fontPath, size)
            : 0.0f;
    if (m_textAtlasEnabled && outlineSize <= 0 && !effects.Any()) {
        if (AtlasText* laid = AcquireAtlasText(text, fontPath, size, wrapWidth, horizontal);
            laid && !laid->unsupported) {
            if (laid->rasterW <= 0 || laid->rasterH <= 0) return;
            // A typewriter shows the glyphs of the clusters it has reached,
            // in place in the whole text's layout, wrapped or not.
            std::size_t visible = std::string::npos;
            if (revealBytes < text.size()) {
                std::string full = text::MakeDrawable(text);
                while (!full.empty() && full.back() == '\n') full.pop_back();
                std::string shown = text::MakeDrawable(std::string_view(text).substr(0, revealBytes));
                while (!shown.empty() && (shown.back() == '\n' || shown.back() == ' ' || shown.back() == '\t'))
                    shown.pop_back();
                if (full.compare(0, shown.size(), shown) != 0) {
                    DrawTextInRect(text.substr(0, revealBytes), bounds, fontPath, size, color, horizontal,
                                   vertical, wrap, alpha, outlineSize, outlineColor, newlinesOnly,
                                   opticalReference, effects);
                    return;
                }
                if (shown.empty()) return;
                visible = shown.size();
            }
            float x = bounds.x, y = bounds.y;
            if (horizontal == HorizontalAlignment::Center)
                x += (bounds.w - laid->w) * .5f;
            else if (horizontal == HorizontalAlignment::Right)
                x += bounds.w - laid->w;
            if (vertical == VerticalAlignment::Center)
                y += (bounds.h - laid->h) * .5f + optical;
            else if (vertical == VerticalAlignment::Bottom)
                y += bounds.h - laid->h;
            const float above = std::max(0.0f, -optical), below = std::max(0.0f, optical);
            PushClip({bounds.x, bounds.y - above, bounds.w, bounds.h + above + below});
            const bool drawn = DrawAtlasText(*laid, x, y, color, alpha, visible);
            PopClip();
            if (drawn) return;
        }
    }
    const CachedText* t = AcquireText(text, fontPath, size, color, 0, wrapWidth, horizontal);
    if (!t) return;
    // A typewriter shows the start of the text. The whole text is laid out
    // and rasterized once and only its revealed part drawn: re-rasterizing
    // the growing prefix cost a full paragraph raster and upload for every
    // character, and centred or bottom-aligned lines moved as they grew.
    TextReveal reveal;
    const TextReveal* revealed = nullptr;
    if (revealBytes < text.size()) {
        if (!RevealOf(text, revealBytes, fontPath, size, wrapWidth, horizontal, *t, reveal)) {
            DrawTextInRect(text.substr(0, revealBytes), bounds, fontPath, size, color, horizontal, vertical,
                           wrap, alpha, outlineSize, outlineColor, newlinesOnly, opticalReference, effects);
            return;
        }
        if(reveal.line==0&&reveal.spans.empty())return;
        revealed = &reveal;
    }
    float x = bounds.x, y = bounds.y;
    if (horizontal == HorizontalAlignment::Center)
        x += (bounds.w - t->w) * .5f;
    else if (horizontal == HorizontalAlignment::Right)
        x += bounds.w - t->w;
    if (vertical == VerticalAlignment::Center)
        y += (bounds.h - t->h) * .5f + optical;
    else if (vertical == VerticalAlignment::Bottom)
        y += bounds.h - t->h;
    const int edge = std::clamp(outlineSize, 0, 12);
    if (effects.Any()) {
        DrawTextEffects(text, {x, y, static_cast<float>(t->w), static_cast<float>(t->h)}, bounds, fontPath,
                        size, color, wrapWidth, horizontal, alpha, edge, outlineColor, optical, effects,
                        revealed);
        return;
    }
    TextQuadStyle plain;
    if (revealed) SetTextLineMetrics(fontPath, size, plain);
    const float bleed = static_cast<float>(edge);
    // The optical shift may move the line box past a tight rectangle's edge;
    // the clip follows it so nothing that showed before is cut.
    const float above = bleed + std::max(0.0f, -optical), below = bleed + std::max(0.0f, optical);
    PushClip({bounds.x - bleed, bounds.y - above, bounds.w + bleed * 2.0f, bounds.h + above + below});
    if (edge > 0) {
        // SDL_ttf wraps outlined glyphs using their enlarged metrics. During
        // typewriter reveal this can move the edge to the next line before the
        // fill, making the shadow appear to jump. So the edge is the fill's
        // own glyphs stamped at every offset within the width, baked once
        // into the cached texture (StampTextSurface): drawing the stamps
        // took up to 440 quads a label a frame at width 12, and a fading
        // label's overlapping stamps came out more opaque than its alpha.
        if (const CachedText* outline = AcquireText(text, fontPath, size, outlineColor, 0, wrapWidth,
                                                    horizontal, text::TextOrientation::Horizontal,
                                                    TextRaster{.stamp = edge}))
            DrawTextQuad(*outline, x, y, alpha, plain, revealed);
    }
    if (const CachedText* fill = AcquireText(text, fontPath, size, color, 0, wrapWidth, horizontal))
        DrawTextQuad(*fill, x, y, alpha, plain, revealed);
    PopClip();
}

// Shadow, outline and fill each come from one cached texture: the shadow
// grown by the outline and bold and blurred, the outline grown by its width
// and the bold, the fill by the bold (in white under a gradient, which the
// vertex colours paint). The slant and gradient are in the geometry, so a
// styled label is at most three draws a frame.
void Renderer2D::DrawTextEffects(const std::string& text, const Rect& glyphs, const Rect& bounds,
                                 const std::string& fontPath, const int size, const Color color,
                                 const int wrapWidth, const HorizontalAlignment horizontal,
                                 const std::uint8_t alpha, const int edge, const Color outlineColor,
                                 const float optical, const TextEffects& effects,
                                 const TextReveal* reveal) {
    constexpr float kRadiansPerDegree = 3.14159265358979323846f / 180.0f;
    const auto finite = [](const float value, const float low, const float high) {
        return std::isfinite(value) ? std::clamp(value, low, high) : 0.0f;
    };
    const float grow = finite(effects.bold, 0.0f, 4.0f);
    const float blur = finite(effects.shadowBlur, 0.0f, 8.0f);
    const float shadowX = finite(effects.shadowOffsetX, -64.0f, 64.0f);
    const float shadowY = finite(effects.shadowOffsetY, -64.0f, 64.0f);
    const bool shadow = effects.shadowColor.a > 0;
    TextQuadStyle slanted;
    slanted.slant = std::tan(finite(effects.italic, -20.0f, 20.0f) * kRadiansPerDegree);
    // Line metrics place each line's baseline (slant), box (gradient) and
    // the lines a reveal cuts.
    if (slanted.slant != 0.0f || (effects.gradient && !effects.gradientHorizontal) || reveal)
        SetTextLineMetrics(fontPath, size, slanted);
    TextQuadStyle filled = slanted;
    if (effects.gradient) {
        filled.gradient = true;
        filled.from = effects.gradientFrom;
        filled.to = effects.gradientTo;
        filled.horizontal = effects.gradientHorizontal;
        // A wrapped label spans its box, so the colours stay put while a
        // typewriter reveals it.
        if (effects.gradientRight > effects.gradientLeft) {
            filled.left = effects.gradientLeft;
            filled.right = effects.gradientRight;
        } else if (wrapWidth != 0) {
            filled.left = bounds.x;
            filled.right = bounds.x + bounds.w;
        }
    }
    // The clip grows by whatever the effects draw past the text's box.
    const float overhang = std::abs(slanted.slant) * static_cast<float>(size);
    const float reach = static_cast<float>(edge) + grow +
                        (shadow ? blur + std::max(std::abs(shadowX), std::abs(shadowY)) : 0.0f);
    const float above = reach + std::max(0.0f, -optical), below = reach + std::max(0.0f, optical);
    PushClip({bounds.x - reach - overhang, bounds.y - above,
              bounds.w + (reach + overhang) * 2.0f, bounds.h + above + below});
    // Each texture is used before the next is acquired: acquiring can evict.
    if (shadow)
        if (const CachedText* cast = AcquireText(text, fontPath, size, effects.shadowColor, 0, wrapWidth,
                                                 horizontal, text::TextOrientation::Horizontal,
                                                 TextRaster{static_cast<float>(edge) + grow, blur}))
            DrawTextQuad(*cast, glyphs.x + shadowX, glyphs.y + shadowY, alpha, slanted, reveal);
    if (edge > 0)
        if (const CachedText* outline = AcquireText(text, fontPath, size, outlineColor, 0, wrapWidth,
                                                    horizontal, text::TextOrientation::Horizontal,
                                                    TextRaster{static_cast<float>(edge) + grow, 0.0f}))
            DrawTextQuad(*outline, glyphs.x, glyphs.y, alpha, slanted, reveal);
    if (const CachedText* fill = AcquireText(text, fontPath, size,
                                             effects.gradient ? Color{255, 255, 255, 255} : color,
                                             0, wrapWidth, horizontal,
                                             text::TextOrientation::Horizontal, TextRaster{grow, 0.0f}))
        DrawTextQuad(*fill, glyphs.x, glyphs.y, alpha, filled, reveal);
    PopClip();
}

void Renderer2D::SetTextSupersampleAuto() {
    if (m_textSamplingMode == TextSamplingMode::Auto) return;
    m_textSamplingMode = TextSamplingMode::Auto;
    SetLogicalSize(m_logicalW, m_logicalH);
}

}  // namespace px::graphics
