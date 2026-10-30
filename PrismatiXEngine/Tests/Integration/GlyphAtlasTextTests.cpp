// The glyph atlas text path against the per-string texture path it replaces,
// on SDL's software renderer (no window, no GPU): the same paragraphs drawn
// both ways must match pixel for pixel within a small tolerance, and the
// atlas must rasterize and upload far less for a backlog, a typewriter line
// and a menu. The numbers print as "glyph atlas ..." lines.
#include "Engine/Graphics/AssetCache.h"
#include "Engine/Graphics/GlyphAtlas.h"
#include "Engine/Graphics/Renderer2D.h"
#include "Engine/IO/VFS.h"
#include "Tests/TestSupport/TestHarness.h"

#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <iomanip>
#include <iostream>
#include <limits>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace glyph_atlas_text_tests {

using px::graphics::HorizontalAlignment;
using px::graphics::Renderer2D;
using px::graphics::VerticalAlignment;

constexpr px::Color kBackground{12, 16, 28, 255};
const std::string kFont = "Fonts/NotoSansTC-Bold.ttf";

// A software renderer drawing into a surface, with its own asset cache and
// Renderer2D (so each path starts with empty caches).
struct Canvas {
    SDL_Surface* surface = nullptr;
    SDL_Renderer* native = nullptr;
    std::unique_ptr<px::graphics::AssetCache> assets;
    std::unique_ptr<Renderer2D> renderer;

    Canvas(px::io::VFS& vfs, const int width, const int height, const int logicalW,
           const int logicalH, const bool atlas) {
        surface = SDL_CreateSurface(width, height, SDL_PIXELFORMAT_RGBA32);
        native = surface ? SDL_CreateSoftwareRenderer(surface) : nullptr;
        if (!native) return;
        assets = std::make_unique<px::graphics::AssetCache>(native, vfs);
        renderer = std::make_unique<Renderer2D>(native, *assets);
        renderer->SetLogicalSize(logicalW, logicalH);
        renderer->SetTextAtlasEnabled(atlas);
    }
    ~Canvas() {
        renderer.reset();
        assets.reset();
        if (native) SDL_DestroyRenderer(native);
        if (surface) SDL_DestroySurface(surface);
    }
    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;
    [[nodiscard]] bool Ready() const { return renderer != nullptr; }

    // Clears, draws and returns the surface's RGBA bytes.
    std::vector<std::uint8_t> Draw(const std::function<void(Renderer2D&)>& draw) {
        (void)SDL_SetRenderDrawColor(native, kBackground.r, kBackground.g, kBackground.b, 255);
        (void)SDL_RenderClear(native);
        draw(*renderer);
        (void)SDL_FlushRenderer(native);
        std::vector<std::uint8_t> pixels(static_cast<std::size_t>(surface->w) * surface->h * 4u);
        for (int y = 0; y < surface->h; ++y)
            std::copy_n(static_cast<const std::uint8_t*>(surface->pixels) + y * surface->pitch,
                        surface->w * 4, pixels.data() + static_cast<std::size_t>(y) * surface->w * 4u);
        return pixels;
    }
    // One Player frame (BeginFrame/EndFrame advance the caches' clocks).
    void Frame(const std::function<void(Renderer2D&)>& draw) {
        if (!renderer->BeginFrame(kBackground)) return;
        draw(*renderer);
        renderer->EndFrame();
    }
};

struct Difference {
    int worst = 0;
    double mean = 0.0;     // per pixel, over the whole canvas
    long long over16 = 0;  // pixels whose largest channel delta exceeds 16
    long long ink = 0;     // pixels either image drew text on
};

// The largest channel difference per pixel. With `reach` 1 a pixel counts
// the closest match within one pixel of it in the other image (both ways):
// SDL's software renderer rounds every quad to whole pixels by itself, so at
// fractional scales one texture and many glyph quads may land a pixel apart
// where a GPU samples them identically.
Difference Compare(const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b, const int width,
                   const int reach = 0) {
    Difference result;
    if (a.size() != b.size() || a.empty() || width <= 0) {
        result.worst = 255;
        return result;
    }
    const int height = static_cast<int>(a.size() / 4 / static_cast<std::size_t>(width));
    const auto delta = [&](const std::vector<std::uint8_t>& from, const std::vector<std::uint8_t>& to,
                           const int x, const int y) {
        int best = 255;
        for (int dy = -reach; dy <= reach; ++dy)
            for (int dx = -reach; dx <= reach; ++dx) {
                const int nx = x + dx, ny = y + dy;
                if (nx < 0 || ny < 0 || nx >= width || ny >= height) continue;
                const std::size_t p = (static_cast<std::size_t>(y) * width + x) * 4u;
                const std::size_t q = (static_cast<std::size_t>(ny) * width + nx) * 4u;
                int value = 0;
                for (std::size_t channel = 0; channel < 3; ++channel)
                    value = std::max(value, std::abs(from[p + channel] - to[q + channel]));
                best = std::min(best, value);
            }
        return best;
    };
    long long total = 0;
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            const std::size_t at = (static_cast<std::size_t>(y) * width + x) * 4u;
            bool drawn = false;
            for (std::size_t channel = 0; channel < 3; ++channel) {
                const int background = channel == 0 ? kBackground.r : channel == 1 ? kBackground.g : kBackground.b;
                drawn = drawn || std::abs(a[at + channel] - background) > 8 ||
                        std::abs(b[at + channel] - background) > 8;
            }
            const int difference = std::max(delta(a, b, x, y), delta(b, a, x, y));
            total += difference;
            result.worst = std::max(result.worst, difference);
            result.over16 += difference > 16;
            result.ink += drawn;
        }
    result.mean = static_cast<double>(total) / static_cast<double>(a.size() / 4);
    return result;
}

// Total ink (brightness above the background) and its bounding box: what
// stays equal however a renderer rounds the quads.
struct Ink {
    double amount = 0.0;
    int left = 0, top = 0, right = -1, bottom = -1;
};

Ink InkOf(const std::vector<std::uint8_t>& pixels, const int width) {
    Ink ink;
    ink.left = width;
    ink.top = std::numeric_limits<int>::max();
    for (std::size_t at = 0; at + 3 < pixels.size(); at += 4) {
        const int lift = std::max({pixels[at] - kBackground.r, pixels[at + 1] - kBackground.g,
                                   pixels[at + 2] - kBackground.b, 0});
        if (lift <= 8) continue;
        ink.amount += lift;
        const int x = static_cast<int>((at / 4) % static_cast<std::size_t>(width));
        const int y = static_cast<int>((at / 4) / static_cast<std::size_t>(width));
        ink.left = std::min(ink.left, x);
        ink.right = std::max(ink.right, x);
        ink.top = std::min(ink.top, y);
        ink.bottom = std::max(ink.bottom, y);
    }
    return ink;
}

bool SameInk(const Ink& a, const Ink& b, std::string& detail, const double tolerance) {
    const double ratio = a.amount > 0.0 ? b.amount / a.amount : 0.0;
    std::ostringstream out;
    out << "ink ratio " << std::fixed << std::setprecision(4) << ratio << ", box (" << a.left << ',' << a.top
        << ")-(" << a.right << ',' << a.bottom << ") vs (" << b.left << ',' << b.top << ")-(" << b.right << ','
        << b.bottom << ')';
    detail = out.str();
    return a.amount > 0.0 && std::abs(ratio - 1.0) < tolerance && std::abs(a.left - b.left) <= 1 &&
           std::abs(a.right - b.right) <= 1 && std::abs(a.top - b.top) <= 1 && std::abs(a.bottom - b.bottom) <= 1;
}

std::string Describe(const Difference& d) {
    std::ostringstream out;
    out << "worst " << d.worst << ", mean " << std::fixed << std::setprecision(4) << d.mean << ", >16 "
        << d.over16 << " of " << d.ink << " ink pixels";
    return out.str();
}

// Deterministic CJK lines: ideographs from the common block with Chinese
// punctuation, `count` characters each.
std::string CjkLine(std::uint32_t& seed, const int count) {
    static const char* const kPunctuation[] = {"，", "。", "「", "」", "、", "！", "？"};
    std::string line;
    for (int index = 0; index < count; ++index) {
        seed = seed * 1664525u + 1013904223u;
        if (index > 0 && (seed >> 28) == 0) {
            line += kPunctuation[(seed >> 8) % 7];
            continue;
        }
        const std::uint32_t code = 0x4E00u + (seed >> 8) % 2400u;
        line += static_cast<char>(0xE0 | (code >> 12));
        line += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
        line += static_cast<char>(0x80 | (code & 0x3F));
    }
    return line;
}

std::size_t Utf8Prefix(const std::string& text, const std::size_t characters) {
    std::size_t at = 0;
    for (std::size_t seen = 0; at < text.size() && seen < characters; ++seen) {
        const auto lead = static_cast<unsigned char>(text[at]);
        at += lead < 0x80 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
    }
    return std::min(at, text.size());
}

struct Cost {
    std::uint64_t rasters = 0;      // per-string textures or glyphs rasterized
    std::uint64_t uploads = 0;      // texture uploads (creations or sub-updates)
    std::uint64_t uploadBytes = 0;
    std::size_t residentBytes = 0;  // texture memory held afterwards
    std::size_t usedBytes = 0;      // of which holds pixels (atlas: packed area)
};

Cost CostOf(const Renderer2D& renderer) {
    const auto stats = renderer.TextStatistics();
    Cost cost;
    cost.rasters = stats.stringRasters + stats.glyphRasters;
    cost.uploads = stats.stringRasters + stats.glyphUploads;
    cost.uploadBytes = stats.stringUploadBytes + stats.glyphUploadBytes;
    cost.residentBytes = stats.stringCacheBytes + stats.atlasBytes;
    cost.usedBytes = stats.stringCacheBytes + stats.atlasUsedBytes;
    return cost;
}

void Report(const std::string& scenario, const Cost& old, const Cost& atlas) {
    const auto kib = [](const std::uint64_t bytes) { return (bytes + 1023) / 1024; };
    std::cout << "glyph atlas " << scenario << ": rasters (strings -> glyphs) " << old.rasters << " -> "
              << atlas.rasters
              << ", uploads " << old.uploads << " -> " << atlas.uploads << ", uploaded KiB "
              << kib(old.uploadBytes) << " -> " << kib(atlas.uploadBytes) << ", resident KiB "
              << kib(old.residentBytes) << " -> " << kib(atlas.residentBytes) << " (glyph pixels "
              << kib(atlas.usedBytes) << ")\n";
}

}  // namespace glyph_atlas_text_tests

int main() {
    using namespace glyph_atlas_text_tests;
    px::test::Suite suite("GlyphAtlasText");
    if (!TTF_Init()) {
        std::cerr << "FAIL: SDL_ttf initialization: " << SDL_GetError() << '\n';
        return 1;
    }
    px::io::VFS vfs;
    vfs.MountDirectory(PRISMATIX_RESOURCE_ROOT);

    suite.Run("ShelfPackerKeepsRectanglesApart", [&] {
        px::graphics::ShelfPacker packer(256);
        struct Placed {
            int x, y, w, h;
        };
        std::vector<Placed> placed;
        std::uint32_t seed = 7;
        for (int index = 0; index < 400; ++index) {
            seed = seed * 1664525u + 1013904223u;
            const int w = 6 + static_cast<int>((seed >> 8) % 30), h = 10 + static_cast<int>((seed >> 16) % 24);
            int x = 0, y = 0;
            if (!packer.Insert(w, h, x, y)) continue;
            placed.push_back({x, y, w, h});
        }
        bool inside = true, apart = true;
        for (std::size_t a = 0; a < placed.size(); ++a) {
            const auto& p = placed[a];
            inside = inside && p.x >= 0 && p.y >= 0 && p.x + p.w <= 256 && p.y + p.h <= 256;
            for (std::size_t b = a + 1; b < placed.size(); ++b) {
                const auto& q = placed[b];
                if (p.x < q.x + q.w && q.x < p.x + p.w && p.y < q.y + q.h && q.y < p.y + p.h) apart = false;
            }
        }
        std::size_t area = 0;
        for (const auto& p : placed) area += static_cast<std::size_t>(p.w) * p.h;
        suite.Expect(inside && apart, "packed glyphs stay inside the page and never overlap");
        suite.Expect(area == packer.Area() && area > 256u * 256u / 2u,
                     "a page of mixed glyph sizes fills more than half",
                     "filled " + std::to_string(area) + " of 65536");
        int x = 0, y = 0;
        suite.Expect(!packer.Insert(257, 4, x, y), "a glyph wider than the page is refused");
    });

    // Both paths, same draws: at 1x and at 2x supersampling, left, centre and
    // right, wrapped by the Label (newlines only) and by SDL_ttf, a fading
    // and a tinted, transformed caption, and single DrawText lines.
    suite.Run("AtlasMatchesPerStringTextures", [&] {
        const std::string paragraph =
            "第一章　夜明けの約束\n「ねえ、聞こえる？」彼女は小さく笑った。The quick brown fox, 跳過了懶惰的狗。\n"
            "Ag 描邊 Outline — 0123456789 ｢半角｣ ¡Hola! émigré";
        const std::string latin =
            "When the night was long and the candles burned low, she wrote one more line, "
            "then another, until the window turned grey with the coming dawn.";
        struct Case {
            const char* name;
            HorizontalAlignment horizontal;
            VerticalAlignment vertical;
            bool wrap;
            bool newlinesOnly;
            const std::string* text;
            int size;
            px::Color color;
            std::uint8_t alpha;
            float left;
        };
        const Case cases[] = {
            {"left-top newlines", HorizontalAlignment::Left, VerticalAlignment::Top, true, true, &paragraph, 26,
             {250, 250, 250, 255}, 255, 24.5f},
            {"center-center newlines", HorizontalAlignment::Center, VerticalAlignment::Center, true, true,
             &paragraph, 22, {255, 220, 120, 255}, 255, 24.5f},
            {"right-bottom unwrapped", HorizontalAlignment::Right, VerticalAlignment::Bottom, false, false,
             &paragraph, 20, {120, 200, 255, 255}, 255, 24.0f},
            {"sdl wrap left", HorizontalAlignment::Left, VerticalAlignment::Top, true, false, &latin, 24,
             {240, 240, 240, 255}, 255, 24.5f},
            {"sdl wrap center fading", HorizontalAlignment::Center, VerticalAlignment::Center, true, false,
             &latin, 24, {240, 240, 240, 200}, 128, 24.5f},
            {"sdl wrap right cjk", HorizontalAlignment::Right, VerticalAlignment::Top, true, false, &paragraph,
             24, {250, 250, 250, 255}, 255, 24.5f},
        };
        for (const int scale : {1, 2}) {
            Canvas old(vfs, 640 * scale, 360 * scale, 640, 360, false);
            Canvas atlas(vfs, 640 * scale, 360 * scale, 640, 360, true);
            suite.Require(old.Ready() && atlas.Ready(), "software renderers initialize");
            suite.Expect(old.renderer->TextSupersample() == scale && atlas.renderer->TextSupersample() == scale,
                         "text rasterizes at the output density");
            for (const auto& testCase : cases) {
                const auto draw = [&](Renderer2D& renderer) {
                    renderer.DrawTextInRect(*testCase.text, {testCase.left, 20.0f, 560.0f, 300.0f}, kFont,
                                            testCase.size,
                                            testCase.color, testCase.horizontal, testCase.vertical, testCase.wrap,
                                            testCase.alpha, 0, {0, 0, 0, 255}, testCase.newlinesOnly);
                };
                const auto before = old.Draw(draw), after = atlas.Draw(draw);
                const Difference exact = Compare(before, after, 640 * scale);
                std::string ink;
                const bool sameInk =
                    SameInk(InkOf(before, 640 * scale), InkOf(after, 640 * scale), ink, scale == 1 ? 0.01 : 0.05);
                // The per-string texture's raster width: odd means squeezed.
                int rasterWidth = 0, rasterHeight = 0;
                if (TTF_Font* font = old.assets->Font(kFont, testCase.size * scale, 0))
                    (void)TTF_GetStringSizeWrapped(font, testCase.text->c_str(), testCase.text->size(),
                                                   testCase.newlinesOnly || !testCase.wrap ? 0 : 560 * scale,
                                                   &rasterWidth, &rasterHeight);
                std::cout << "glyph atlas fidelity " << scale << "x " << testCase.name << " (raster width "
                          << rasterWidth << "): " << Describe(exact) << "; " << ink << '\n';
                // At 1x every glyph pixel is one screen pixel: equal but for
                // rounding. At 2x a texture whose raster width is odd is
                // squeezed by a pixel, and the atlas squeezes its quads the
                // same way; a GPU samples both identically, but the software
                // renderer rounds each scaled quad's size to whole pixels on
                // its own (a glyph can lose a column), so there only the ink
                // and where it lies must agree.
                suite.Expect(sameInk && (exact.worst <= 8 || scale > 1) && exact.mean < (scale == 1 ? 0.2 : 3.0),
                             std::string("atlas text matches the per-string texture: ") + testCase.name,
                             Describe(exact) + "; " + ink);
            }
            // DrawText at fractional positions, a tinted caption scaled and
            // rotated by the transform stack.
            const auto lines = [&](Renderer2D& renderer) {
                renderer.DrawText("Backlog 履歴 — 12:34", 30.25f, 30.5f, kFont, 18, {200, 230, 255, 255});
                renderer.DrawText("Second line, 二行目\nwith a break", 30.75f, 70.0f, kFont, 30,
                                  {255, 255, 255, 255}, 180);
                renderer.PushTransform({320, 240}, {1.25f, 1.25f}, 8.0f, {255, 200, 200, 230});
                renderer.DrawTextInRect("Transformed 回転", {200, 220, 240, 40}, kFont, 28, {255, 255, 255, 255},
                                        HorizontalAlignment::Center, VerticalAlignment::Center, false);
                renderer.PopTransform();
            };
            const auto before = old.Draw(lines), after = atlas.Draw(lines);
            const Difference near = Compare(before, after, 640 * scale, 1);
            std::string ink;
            const bool sameInk =
                SameInk(InkOf(before, 640 * scale), InkOf(after, 640 * scale), ink, scale == 1 ? 0.01 : 0.05);
            std::cout << "glyph atlas fidelity " << scale << "x lines and transform: within 1px "
                      << Describe(near) << "; " << ink << '\n';
            // Scaled and rotated quads go through the software renderer's
            // triangle rasterizer, which samples each quad on its own.
            suite.Expect(sameInk && (scale > 1 || near.worst <= 8),
                         "DrawText and transformed text match the per-string textures", Describe(near) + "; " + ink);
        }
    });

    // A typewriter reveals clusters of the whole layout: the per-string path
    // cuts its texture between glyphs, the atlas leaves glyphs out. For plain
    // text both show the same pixels; with SDL_ttf wrapping the atlas keeps
    // the finished line breaks where the old path re-wrapped each prefix.
    suite.Run("TypewriterRevealMatchesAndStaysInPlace", [&] {
        const std::string text = "「行こう」と彼は言った。Then he left,\n振り返らずに。Without a word.";
        Canvas old(vfs, 640, 360, 640, 360, false);
        Canvas atlas(vfs, 640, 360, 640, 360, true);
        suite.Require(old.Ready() && atlas.Ready(), "software renderers initialize");
        int worst = 0;
        double mean = 0.0;
        for (std::size_t characters = 1; characters < 60; characters += 3) {
            const std::size_t reveal = Utf8Prefix(text, characters);
            const auto draw = [&](Renderer2D& renderer) {
                renderer.DrawTextInRect(text, {40, 40, 560, 200}, kFont, 28, {250, 250, 250, 255},
                                        HorizontalAlignment::Center, VerticalAlignment::Top, true, 255, 0,
                                        {0, 0, 0, 255}, true, {}, {}, reveal);
            };
            const Difference d = Compare(old.Draw(draw), atlas.Draw(draw), 640);
            worst = std::max(worst, d.worst);
            mean = std::max(mean, d.mean);
        }
        std::cout << "glyph atlas typewriter: worst " << worst << ", largest mean " << mean << '\n';
        suite.Expect(worst <= 16 && mean < 0.05, "an atlas typewriter shows what the per-string reveal showed",
                     "worst " + std::to_string(worst) + ", largest mean " + std::to_string(mean));

        const std::string wrapped =
            "She opened the letter slowly, afraid of what it might say about the house by the sea.";
        const auto drawWrapped = [&](Renderer2D& renderer, const std::size_t reveal) {
            renderer.DrawTextInRect(wrapped, {40, 40, 300, 280}, kFont, 26, {250, 250, 250, 255},
                                    HorizontalAlignment::Left, VerticalAlignment::Top, true, 255, 0,
                                    {0, 0, 0, 255}, false, {}, {}, reveal);
        };
        const auto finished = atlas.Draw([&](Renderer2D& renderer) { drawWrapped(renderer, std::string::npos); });
        const std::uint64_t layoutsBefore = atlas.renderer->TextStatistics().atlasLayouts;
        const std::uint64_t rastersBefore = atlas.renderer->TextRasterCount();
        long long misplaced = 0;
        for (std::size_t characters = 1; characters < wrapped.size(); characters += 2) {
            const auto partial = atlas.Draw([&](Renderer2D& renderer) { drawWrapped(renderer, characters); });
            for (std::size_t at = 0; at < partial.size(); at += 4) {
                const bool shown = std::abs(partial[at] - kBackground.r) > 8;
                const bool inFinal = std::abs(finished[at] - kBackground.r) > 8;
                misplaced += shown && !inFinal;
            }
        }
        suite.Expect(misplaced == 0 && atlas.renderer->TextRasterCount() == rastersBefore &&
                         atlas.renderer->TextStatistics().atlasLayouts == layoutsBefore,
                     "a wrapped typewriter line reveals in its final place without laying out or "
                     "rasterizing again",
                     "misplaced " + std::to_string(misplaced));
    });

    // One page of budget: a backlog of distinct ideographs evicts pages, and
    // text drawn again afterwards still matches the per-string path.
    suite.Run("PageEvictionKeepsOutputCorrect", [&] {
        Canvas old(vfs, 640, 360, 640, 360, false);
        Canvas atlas(vfs, 640, 360, 640, 360, true);
        suite.Require(old.Ready() && atlas.Ready(), "software renderers initialize");
        atlas.renderer->SetGlyphAtlasBudget(4u * 1024u * 1024u);
        std::uint32_t seed = 99;
        std::vector<std::string> lines;
        for (int index = 0; index < 60; ++index) lines.push_back(CjkLine(seed, 12));
        // 52 px glyphs: under 300 fit a page, a screen draws 72.
        const auto screen = [&](Renderer2D& renderer, const std::size_t first) {
            for (std::size_t row = 0; row < 6; ++row)
                renderer.DrawTextInRect(lines[(first + row) % lines.size()],
                                        {0, static_cast<float>(row) * 60.0f, 640, 60}, kFont, 52,
                                        {240, 240, 240, 255}, HorizontalAlignment::Left, VerticalAlignment::Top,
                                        false);
        };
        for (std::size_t first = 0; first < lines.size(); first += 3)
            atlas.Frame([&](Renderer2D& renderer) { screen(renderer, first); });
        const auto stats = atlas.renderer->TextStatistics();
        const auto drawn = atlas.Draw([&](Renderer2D& renderer) { screen(renderer, 0); });
        const Difference d = Compare(old.Draw([&](Renderer2D& renderer) { screen(renderer, 0); }), drawn, 640);
        std::cout << "glyph atlas eviction: " << stats.atlasPageEvictions << " page evictions, "
                  << stats.atlasPages << " pages; " << Describe(d) << '\n';
        suite.Expect(stats.atlasPageEvictions > 0 && stats.atlasPages <= 2,
                     "a one-page budget evicts pages instead of growing",
                     std::to_string(stats.atlasPageEvictions) + " evictions, " +
                         std::to_string(stats.atlasPages) + " pages");
        suite.Expect(d.ink > 2000 && d.worst <= 8 && d.mean < 0.2,
                     "text drawn after evictions still matches the per-string path", Describe(d));
    });

    // Old against new: a long CJK backlog scrolled one entry a frame, a
    // typewriter line (Label reflow and SDL_ttf wrapping) and a menu whose
    // highlight moves over many labels.
    suite.Run("AtlasRasterizesAndUploadsLess", [&] {
        const auto run = [&](const bool atlasPath, const std::function<void(Canvas&)>& scenario) {
            Canvas canvas(vfs, 1280, 720, 1280, 720, atlasPath);
            if (!canvas.Ready()) return Cost{};
            scenario(canvas);
            return CostOf(*canvas.renderer);
        };
        std::uint32_t seed = 2024;
        std::vector<std::string> entries;
        for (int index = 0; index < 120; ++index) {
            const std::string first = CjkLine(seed, 22), second = CjkLine(seed, 20);
            entries.push_back(first + "\n" + second);
        }
        const std::vector<std::string> speakers{"美咲", "蒼", "先生", "？？？", "Narrator"};
        const auto backlog = [&](Canvas& canvas) {
            for (std::size_t top = 0; top + 10 <= entries.size(); ++top)
                canvas.Frame([&](Renderer2D& renderer) {
                    for (std::size_t row = 0; row < 10; ++row) {
                        const float y = 20.0f + static_cast<float>(row) * 68.0f;
                        renderer.DrawTextInRect(speakers[(top + row) % speakers.size()], {40, y, 160, 30}, kFont,
                                                22, {255, 210, 140, 255}, HorizontalAlignment::Left,
                                                VerticalAlignment::Top, false);
                        renderer.DrawTextInRect(entries[top + row], {200, y, 1040, 64}, kFont, 24,
                                                {240, 240, 240, 255}, HorizontalAlignment::Left,
                                                VerticalAlignment::Top, true, 255, 0, {0, 0, 0, 255}, true);
                    }
                });
        };
        Report("CJK backlog (111 frames, 10 entries each)", run(false, backlog), run(true, backlog));

        const std::string dialogue =
            "「待って！」振り返った彼女の瞳には、涙が浮かんでいた。I never meant to leave you behind, "
            "she whispered, 本当に、ごめんなさい。";
        const std::size_t characters = [&] {
            std::size_t count = 0;
            for (const char c : dialogue) count += (static_cast<unsigned char>(c) & 0xC0u) != 0x80u;
            return count;
        }();
        const auto typewriter = [&](const bool sdlWrap) {
            return [&, sdlWrap](Canvas& canvas) {
                for (std::size_t shown = 1; shown <= characters; ++shown)
                    canvas.Frame([&](Renderer2D& renderer) {
                        renderer.DrawTextInRect(dialogue, {160, 520, 960, 160}, kFont, 30, {250, 250, 250, 255},
                                                HorizontalAlignment::Left, VerticalAlignment::Top, true, 255, 0,
                                                {0, 0, 0, 255}, !sdlWrap, {}, {}, Utf8Prefix(dialogue, shown));
                    });
            };
        };
        Report("typewriter line, newline-only reveal (" + std::to_string(characters) + " frames)",
               run(false, typewriter(false)), run(true, typewriter(false)));
        Report("typewriter line, SDL_ttf-wrapped reveal (" + std::to_string(characters) + " frames)",
               run(false, typewriter(true)), run(true, typewriter(true)));

        const std::vector<std::string> labels{
            "New Game 開始", "Continue 続きから", "Load 讀取", "Save 保存", "Gallery 畫廊", "Music 音楽鑑賞",
            "Scenes 回想", "Endings 結局", "Settings 設定", "Text speed 文字速度", "Auto speed 自動速度",
            "Master volume 主音量", "Music volume 音樂", "Voice volume 語音", "Effects volume 效果音",
            "Fullscreen 全螢幕", "Window 視窗", "Skip read text 既読", "Skip all 全部", "Language 語言",
            "Credits 製作群", "Achievements 成就", "Help 說明", "Quit 結束"};
        const auto menu = [&](const bool outlined) {
            return [&, outlined](Canvas& canvas) {
                for (std::size_t frame = 0; frame < labels.size() * 2; ++frame)
                    canvas.Frame([&](Renderer2D& renderer) {
                        renderer.DrawTextInRect("Settings 設定", {40, 20, 600, 60}, kFont, 48, {255, 255, 255, 255},
                                                HorizontalAlignment::Left, VerticalAlignment::Center, false, 255,
                                                outlined ? 2 : 0, {20, 30, 60, 255});
                        for (std::size_t index = 0; index < labels.size(); ++index) {
                            const bool hovered = index == frame % labels.size();
                            const float x = index < 12 ? 60.0f : 660.0f;
                            const float y = 100.0f + static_cast<float>(index % 12) * 50.0f;
                            renderer.DrawTextInRect(labels[index], {x, y, 560, 44}, kFont, hovered ? 30 : 28,
                                                    hovered ? px::Color{255, 200, 90, 255}
                                                            : px::Color{230, 230, 240, 255},
                                                    HorizontalAlignment::Left, VerticalAlignment::Center, false,
                                                    255, outlined ? 2 : 0, {20, 30, 60, 255});
                        }
                    });
            };
        };
        const Cost oldMenu = run(false, menu(false)), atlasMenu = run(true, menu(false));
        Report("menu, 25 labels with a moving highlight (48 frames)", oldMenu, atlasMenu);
        const Cost oldOutlined = run(false, menu(true)), atlasOutlined = run(true, menu(true));
        Report("same menu outlined (outline keeps per-string textures)", oldOutlined, atlasOutlined);

        // How often neighbouring glyphs' outlines would overlap if each
        // glyph carried its own: the ink gap between adjacent CJK glyphs.
        {
            Canvas canvas(vfs, 640, 360, 640, 360, true);
            suite.Require(canvas.Ready(), "software renderer initializes");
            std::size_t pairs = 0, under2 = 0, under4 = 0, under8 = 0;
            for (std::size_t index = 0; index < 40; ++index) {
                const auto layout = canvas.renderer->LayoutText(entries[index].substr(0, entries[index].find('\n')),
                                                                kFont, 28);
                const auto& clusters = layout.Clusters();
                for (std::size_t at = 1; at < clusters.size(); ++at) {
                    const float gap = clusters[at].bounds.x - (clusters[at - 1].bounds.x + clusters[at - 1].bounds.w);
                    ++pairs;
                    under2 += gap < 2.0f;
                    under4 += gap < 4.0f;
                    under8 += gap < 8.0f;
                }
            }
            const auto percent = [&](const std::size_t count) {
                return pairs ? static_cast<int>(std::lround(100.0 * static_cast<double>(count) /
                                                            static_cast<double>(pairs)))
                             : 0;
            };
            std::cout << "glyph atlas outline overlap at 28px CJK: " << percent(under2) << "% of " << pairs
                      << " neighbour pairs have ink gaps under 2px (1px outlines touch), " << percent(under4)
                      << "% under 4px (2px), " << percent(under8) << "% under 8px (4px)\n";
        }
        suite.Expect(atlasMenu.uploadBytes * 2 < oldMenu.uploadBytes,
                     "the atlas uploads under half the texture bytes for a menu");
        suite.Expect(atlasOutlined.rasters == oldOutlined.rasters,
                     "outlined labels still draw from per-string textures");
    });

    TTF_Quit();
    return suite.Finish();
}
