// Text that fits its box (Engine/UI/TextFit.h) on SDL's software renderer
// (no window, no GPU): labels, buttons, rich text with ruby and text tags,
// and vertical text shrink down to minFontSize and then end in an ellipsis,
// in Chinese, Japanese and English; the largest size that fits is chosen;
// a cut never splits a grapheme; a typewriter never changes the size; the
// properties are reachable by name as screens set them.
#include "Engine/Core/TypeRegistry.h"
#include "Engine/Core/Variant.h"
#include "Engine/Graphics/AssetCache.h"
#include "Engine/Graphics/Renderer2D.h"
#include "Engine/IO/VFS.h"
#include "Engine/UI/TextFit.h"
#include "Engine/UI/Theme.h"
#include "Engine/UI/UITypeRegistry.h"
#include "Engine/UI/Widgets.h"
#include "Tests/TestSupport/TestHarness.h"

#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>

#include <algorithm>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace text_fit_tests {

using px::graphics::Renderer2D;
const std::string kFont = "Fonts/NotoSansTC-Bold.ttf";

struct Canvas {
    SDL_Surface* surface = nullptr;
    SDL_Renderer* native = nullptr;
    std::unique_ptr<px::graphics::AssetCache> assets;
    std::unique_ptr<Renderer2D> renderer;
    explicit Canvas(px::io::VFS& vfs) {
        surface = SDL_CreateSurface(1280, 720, SDL_PIXELFORMAT_RGBA32);
        native = surface ? SDL_CreateSoftwareRenderer(surface) : nullptr;
        if (!native) return;
        assets = std::make_unique<px::graphics::AssetCache>(native, vfs);
        renderer = std::make_unique<Renderer2D>(native, *assets);
        renderer->SetLogicalSize(1280, 720);
    }
    ~Canvas() {
        renderer.reset();
        assets.reset();
        if (native) SDL_DestroyRenderer(native);
        if (surface) SDL_DestroySurface(surface);
    }
    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;
};

// The widest line of `text` (lines split at '\n') at `size`.
float Widest(Renderer2D& renderer, const std::string& text, const int size) {
    float widest = 0.0f;
    std::size_t from = 0;
    for (;;) {
        const std::size_t at = text.find('\n', from);
        widest = std::max(widest, renderer.MeasureText(text.substr(from, at == std::string::npos ? std::string::npos
                                                                                                  : at - from),
                                                       kFont, size)
                                      .x);
        if (at == std::string::npos) return widest;
        from = at + 1;
    }
}

bool EndsWithEllipsis(const std::string& text) {
    return text.size() >= px::ui::kTextEllipsis.size() &&
           text.compare(text.size() - px::ui::kTextEllipsis.size(), std::string::npos, px::ui::kTextEllipsis) == 0;
}

}  // namespace text_fit_tests

int main() {
    using namespace text_fit_tests;
    px::test::Suite suite("TextFit");
    if (!TTF_Init()) {
        std::cerr << "FAIL: SDL_ttf initialization: " << SDL_GetError() << '\n';
        return 1;
    }
    px::io::VFS vfs;
    vfs.MountDirectory(PRISMATIX_RESOURCE_ROOT);
    // Gone before TTF_Quit: the renderer closes its fonts.
    auto canvas = std::make_unique<Canvas>(vfs);
    if (!canvas->renderer) {
        std::cerr << "FAIL: a software renderer starts: " << SDL_GetError() << '\n';
        return 1;
    }
    Renderer2D& renderer = *canvas->renderer;
    const px::ui::Theme theme;

    suite.Run("PolicyFromItsNames", [&] {
        suite.Expect(px::ui::ParseTextOverflow("ellipsis") == px::ui::TextOverflow::Ellipsis &&
                         px::ui::ParseTextOverflow("clip") == px::ui::TextOverflow::Clip &&
                         !px::ui::ParseTextOverflow("fade"),
                     "textOverflow is clip or ellipsis");
        suite.Require(static_cast<bool>(px::ui::RegisterBuiltinUITypes()), "the UI types register");
        const auto& registry = px::TypeRegistry::Global();
        for (const char* type : {"Label", "RichTextLabel", "Button", "TextureButton"}) {
            auto object = registry.Create(type);
            suite.Require(object != nullptr, std::string(type) + " is created by name");
            const auto set = [&](const char* name, const px::Variant& value) {
                const auto* property = registry.FindProperty(type, name);
                return property && property->set && static_cast<bool>(property->set(*object, value));
            };
            suite.Expect(set("minFontSize", px::Variant(14.0)) && set("textOverflow", px::Variant(std::string("ellipsis"))) &&
                             set("maxLines", px::Variant(2.0)),
                         std::string(type) + " takes minFontSize, textOverflow and maxLines");
            suite.Expect(!set("textOverflow", px::Variant(std::string("fade"))) && !set("maxLines", px::Variant(65.0)) &&
                             !set("minFontSize", px::Variant(-1.0)),
                         std::string(type) + " refuses a policy it cannot follow");
            const auto* overflow = registry.FindProperty(type, "textOverflow");
            const px::Variant value = overflow->get(*object);
            const auto* name = value.TryGet<std::string>();
            suite.Expect(name && *name == "ellipsis", std::string(type) + " reads its policy back");
        }
    });

    suite.Run("LabelsShrinkToTheLargestSizeThatFits", [&] {
        for (const std::string& text : {std::string("第一章　在星光墜落的海岸線上，我們再次相遇"),
                                       std::string("第一章　星降る海岸線で、僕たちはもう一度出会う"),
                                       std::string("Chapter One: Where the Starlight Falls on the Shore")}) {
            px::ui::Label label(text);
            label.SetFontPath(kFont);
            label.SetFontSize(32);
            label.SetMinFontSize(12);
            label.SetTextOverflow(px::ui::TextOverflow::Ellipsis);
            label.Arrange({20, 20, 480, 44});
            label.Draw(renderer, theme);
            const auto& fit = label.LastFit();
            suite.Expect(fit.size < 32 && fit.size >= 12 && !fit.Cut(), "a long title shrinks instead of being cut",
                         text + " at " + std::to_string(fit.size));
            suite.Expect(renderer.MeasureText(text, kFont, fit.size).x <= 480.5f &&
                             renderer.MeasureText(text, kFont, fit.size + 1).x > 480.0f,
                         "the size is the largest at which the title fits", text);
        }
        px::ui::Label shortText("設定");
        shortText.SetFontPath(kFont);
        shortText.SetFontSize(24);
        shortText.SetMinFontSize(10);
        shortText.SetTextOverflow(px::ui::TextOverflow::Ellipsis);
        shortText.Arrange({20, 80, 200, 40});
        shortText.Draw(renderer, theme);
        suite.Expect(shortText.LastFit().size == 24 && !shortText.LastFit().Cut(), "text that fits keeps its size");
        px::ui::Label clipped("Chapter One: Where the Starlight Falls on the Shore");
        clipped.SetFontPath(kFont);
        clipped.SetFontSize(32);
        clipped.Arrange({20, 140, 200, 44});
        clipped.Draw(renderer, theme);
        suite.Expect(clipped.LastFit().size == 32 && !clipped.LastFit().Cut(),
                     "without a policy a label draws as it always did (clipped by its box)");
    });

    suite.Run("ButtonsEndInAnEllipsisOnOneLine", [&] {
        for (const std::string& text : {std::string("不儲存目前的進度直接回到標題畫面"),
                                       std::string("現在の進行を保存せずにタイトル画面へ戻る"),
                                       std::string("Return to the title without saving your progress")}) {
            px::ui::Button button(text);
            button.SetFontPath(kFont);
            button.SetFontSize(18);
            button.SetMinFontSize(13);
            button.SetMaxLines(1);
            button.SetTextOverflow(px::ui::TextOverflow::Ellipsis);
            button.Arrange({20, 200, 180, 36});
            button.Draw(renderer, theme);
            const auto& fit = button.LastFit();
            const std::string shown = px::ui::WithEllipsis(text, fit);
            suite.Expect(fit.size == 13 && fit.Cut() && EndsWithEllipsis(shown), "a caption too long at 13 px is cut",
                         shown);
            suite.Expect(shown.find('\n') == std::string::npos &&
                             renderer.MeasureText(shown, kFont, fit.size).x <= button.CaptionArea().w + 0.5f,
                         "the cut caption fits the caption area on one line", shown);
            const std::string longer = text.substr(0, fit.cut + 3);
            suite.Expect(fit.cut + 3 > text.size() ||
                             renderer.MeasureText(longer + std::string(px::ui::kTextEllipsis), kFont, fit.size).x >
                                 button.CaptionArea().w,
                         "the cut keeps as much of the caption as fits", shown);
        }
    });

    suite.Run("WrappedTextTakesAtMostItsLines", [&] {
        const std::string text =
            "If you choose to leave now, everything you found tonight will be lost and the door will close "
            "behind you for good. Do you still want to go?";
        px::ui::Label label(text);
        label.SetFontPath(kFont);
        label.SetFontSize(22);
        label.SetWrap(true);
        label.SetMaxLines(2);
        label.SetMinFontSize(18);
        label.SetTextOverflow(px::ui::TextOverflow::Ellipsis);
        label.Arrange({20, 260, 400, 200});
        label.Draw(renderer, theme);
        const auto& fit = label.LastFit();
        const std::string lines = px::ui::ReflowLines(renderer, px::ui::WithEllipsis(text, fit), kFont, fit.size, 400);
        suite.Expect(fit.size == 18 && fit.Cut() && std::count(lines.begin(), lines.end(), '\n') == 1 &&
                         EndsWithEllipsis(lines) && Widest(renderer, lines, fit.size) <= 400.5f,
                     "a paragraph held to two lines shrinks, then ends its second line in an ellipsis", lines);
        px::ui::Label clip(text);
        clip.SetFontPath(kFont);
        clip.SetFontSize(22);
        clip.SetWrap(true);
        clip.SetMaxLines(2);
        clip.Arrange({20, 260, 400, 200});
        clip.Draw(renderer, theme);
        const std::string clipped = px::ui::WithEllipsis(text, clip.LastFit());
        const std::string clippedLines = px::ui::ReflowLines(renderer, clipped, kFont, 22, 400);
        const std::string wholeLines = px::ui::ReflowLines(renderer, text, kFont, 22, 400);
        suite.Expect(clip.LastFit().Cut() && !EndsWithEllipsis(clipped) &&
                         std::count(clippedLines.begin(), clippedLines.end(), '\n') == 1 &&
                         wholeLines.starts_with(clippedLines + "\n"),
                     "clip with maxLines keeps the first lines allowed, whole words, without an ellipsis",
                     clippedLines);
    });

    suite.Run("AnEllipsisNeverSplitsAGrapheme", [&] {
        // A family emoji (one grapheme of five code points) and a letter with
        // a combining accent, repeated past the box.
        std::string text;
        for (int index = 0; index < 12; ++index) text += "e\xCC\x81\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9";
        px::ui::Label label(text);
        label.SetFontPath(kFont);
        label.SetFontSize(24);
        label.SetTextOverflow(px::ui::TextOverflow::Ellipsis);
        label.Arrange({20, 480, 120, 40});
        label.Draw(renderer, theme);
        const auto& fit = label.LastFit();
        const auto bounds = px::text::GraphemeBoundaries(text);
        suite.Expect(fit.Cut() && std::find(bounds.begin(), bounds.end(), fit.cut) != bounds.end(),
                     "the cut falls between grapheme clusters", std::to_string(fit.cut));
    });

    suite.Run("RichTextWithTagsAndRuby", [&] {
        px::ui::RichTextLabel rich;
        rich.SetFontPath(kFont);
        rich.SetFontSize(28);
        rich.SetMinFontSize(16);
        rich.SetTextOverflow(px::ui::TextOverflow::Ellipsis);
        rich.SetMaxLines(1);
        rich.SetMarkup("[b]第三章[/b]　[ruby=ほしふる]星降[/ruby]る[wave]海岸線[/wave]で、僕たちはもう一度出会う。"
                       "そして[ruby=やくそく]約束[/ruby]の場所へ");
        rich.Arrange({20, 540, 420, 60});
        rich.Draw(renderer, theme);
        const auto& fit = rich.LastFit();
        suite.Expect(fit.size == 16 && fit.Cut() && fit.ellipsis, "styled text with ruby shrinks, then is cut",
                     std::to_string(fit.size));
        suite.Expect(fit.cut < rich.Text().find("約束"), "the reading of a base past the cut is not drawn",
                     std::to_string(fit.cut));
        // A typewriter showing the start of the same line keeps the whole
        // line's size: nothing moves as it is revealed.
        px::ui::RichTextLabel typing;
        typing.SetFontPath(kFont);
        typing.SetFontSize(28);
        typing.SetMinFontSize(16);
        typing.SetTextOverflow(px::ui::TextOverflow::Ellipsis);
        typing.SetMaxLines(1);
        typing.SetLayoutReferenceMarkup(rich.Markup());
        typing.SetMarkup("[b]第三章[/b]　星");
        typing.Arrange({20, 540, 420, 60});
        typing.Draw(renderer, theme);
        suite.Expect(typing.LastFit().size == fit.size && typing.LastFit().cut == fit.cut,
                     "a typewriter reveal is fitted as the whole line");
    });

    suite.Run("VerticalTextShrinksAcrossItsColumns", [&] {
        px::ui::RichTextLabel vertical;
        vertical.SetFontPath(kFont);
        vertical.SetFontSize(32);
        vertical.SetVertical(true);
        vertical.SetMinFontSize(14);
        vertical.SetTextOverflow(px::ui::TextOverflow::Ellipsis);
        vertical.SetMaxLines(2);
        vertical.SetMarkup("星降る海岸線で僕たちはもう一度出会う約束をした夜のこと");
        vertical.Arrange({600, 40, 80, 300});
        vertical.Draw(renderer, theme);
        const auto& fit = vertical.LastFit();
        const auto layout = renderer.LayoutText(px::ui::WithEllipsis(vertical.Text(), fit), kFont, fit.size, 300,
                                                px::text::TextOrientation::Vertical);
        suite.Expect(fit.size < 32 && layout.Size().x <= 80.5f && px::ui::BlockOf(layout).lines <= 2,
                     "vertical text fits two columns across its box",
                     std::to_string(fit.size) + " px, " + std::to_string(layout.Size().x) + " wide");
    });

    canvas.reset();
    TTF_Quit();
    return suite.Finish();
}
