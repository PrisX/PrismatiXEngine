#pragma once

#include "Engine/Core/Types.h"
#include "Engine/Support/LRUCache.h"

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

struct TTF_Font;
struct TTF_TextEngine;

namespace px::graphics { class AssetCache; }

namespace px::text {

enum class TextOrientation { Horizontal, Vertical };

struct TextClusterLayout {
    std::size_t byteStart = 0;
    std::size_t byteLength = 0;
    int line = 0;
    Rect bounds{};
    bool rotated = false;
    bool rightToLeft = false;
};

// Backend-neutral immutable output shared by drawing, caret/hit testing,
// ruby placement, typewriter ranges, and accessibility adapters.
//
// Copies share one immutable result: the layout cache hands the same layout
// to every measure, draw and hit test, and copying its text and clusters on
// each lookup cost more than many of the lookups saved.
class TextLayout final {
public:
    TextLayout() = default;
    TextLayout(std::string text, std::string locale, Vec2 size,
               std::vector<TextClusterLayout> clusters,
               TextOrientation orientation = TextOrientation::Horizontal);

    [[nodiscard]] const std::string& Text() const { return Shared().text; }
    [[nodiscard]] const std::string& Locale() const { return Shared().locale; }
    [[nodiscard]] Vec2 Size() const { return Shared().size; }
    [[nodiscard]] const std::vector<TextClusterLayout>& Clusters() const { return Shared().clusters; }
    [[nodiscard]] TextOrientation Orientation() const { return Shared().orientation; }
    [[nodiscard]] std::size_t ByteOffsetAt(Vec2 point) const;
    [[nodiscard]] Vec2 CaretPosition(std::size_t byteOffset) const;
    [[nodiscard]] Rect BoundsForRange(std::size_t byteStart,
                                      std::size_t byteLength) const;

private:
    struct Data {
        std::string text;
        std::string locale;
        Vec2 size{};
        std::vector<TextClusterLayout> clusters;
        TextOrientation orientation = TextOrientation::Horizontal;
    };
    [[nodiscard]] const Data& Shared() const;

    std::shared_ptr<const Data> m_data;
};

// A byte range of LayoutRuns text drawn with its own font and size.
struct TextFontRun {
    std::size_t byteStart = 0;
    std::size_t byteLength = 0;
    std::string fontPath;
    int size = 0;
    // The distance from one line to the next as a multiple of `size` (1.5:
    // half the size again between lines), the extra split above and below
    // the letters as CSS line-height does; 0 keeps the font's own spacing.
    float lineHeight = 0.0f;
};

class TextLayoutService final {
public:
    explicit TextLayoutService(graphics::AssetCache& assets);
    ~TextLayoutService();
    TextLayoutService(const TextLayoutService&) = delete;
    TextLayoutService& operator=(const TextLayoutService&) = delete;

    void SetLocale(std::string locale);
    [[nodiscard]] const std::string& Locale() const { return m_locale; }
    void ConfigureFont(TTF_Font* font, std::string_view text = {}) const;
    [[nodiscard]] TextLayout Layout(
        std::string_view value, const std::string& fontPath, int size,
        int wrapWidth = 0,
        TextOrientation orientation = TextOrientation::Horizontal,
        std::size_t verticalRows = 0) const;
    // One paragraph mixing fonts and sizes (inline dialogue styles). Lines
    // break at '\n' and at UAX #14 opportunities within wrapWidth; every run
    // on a line shares its baseline. Clusters keep their run's font height.
    // Left-to-right only.
    [[nodiscard]] TextLayout LayoutRuns(std::string_view value,
                                        const std::vector<TextFontRun>& runs,
                                        int wrapWidth = 0) const;
    // Shaped layouts are cached: UI measure, fit-to-box, ruby placement and
    // accessibility all ask for the same text repeatedly. Font changes must
    // clear it.
    void ClearCache() const { m_cache.Clear(); }

private:
    [[nodiscard]] bool LocaleIsRightToLeft() const;
    [[nodiscard]] TextLayout Shape(
        const std::string& input, const std::string& fontPath, int size,
        int wrapWidth, TextOrientation orientation,
        std::size_t verticalRows) const;
    // Shape for text already free of control characters.
    [[nodiscard]] TextLayout ShapeDrawable(
        const std::string& input, const std::string& fontPath, int size,
        int wrapWidth, TextOrientation orientation,
        std::size_t verticalRows) const;

    graphics::AssetCache& m_assets;
    TTF_TextEngine* m_engine = nullptr;
    std::string m_locale = "und";
    mutable support::LRUCache<std::string, TextLayout> m_cache{512};
};

}  // namespace px::text
