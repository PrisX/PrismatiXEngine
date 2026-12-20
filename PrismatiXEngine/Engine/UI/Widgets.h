#pragma once
#include "Engine/UI/Actions/ActionDescriptor.h"

#include "Engine/UI/Control.h"
#include "Engine/UI/TextFit.h"
#include "Engine/Graphics/TextEffects.h"
#include "Engine/Graphics/Texture.h"
#include "Engine/SDK/Motion.h"
#include "Engine/SDK/Portrait.h"
#include "Engine/Text/Typography.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace px { class Input; }

namespace px::ui {

enum class HorizontalTextAlignment { Left, Center, Right };
enum class VerticalTextAlignment { Top, Center, Bottom };
enum class TextureScaleMode { Stretch, Fit, Fill, Original };
enum class BindingDevice { Keyboard, Wheel };

class Panel : public Control {
public:
    explicit Panel(std::string name = "Panel") : Control(std::move(name)) {
        SetMouseFilter(MouseFilter::Pass);
    }
    [[nodiscard]] std::string_view TypeName() const override { return "Panel"; }
protected:
    Vec2 MeasureOverride(Vec2 available) override;
    void ArrangeOverride(Rect finalRect) override;
    void DrawSelf(graphics::Renderer2D& renderer, const Theme& theme) override;
};

class Label : public Control {
public:
    explicit Label(std::string text = {}, std::string name = "Label") : Control(std::move(name)), m_text(std::move(text)) {
        SetMouseFilter(MouseFilter::Ignore);
    }
    [[nodiscard]] std::string_view TypeName() const override { return "Label"; }
    void SetText(std::string value) { if (m_text == value) return; m_text = std::move(value); InvalidateLayout(); }
    [[nodiscard]] const std::string& Text() const { return m_text; }
    void SetWrap(bool value) { if (m_wrap == value) return; m_wrap = value; InvalidateLayout(); }
    [[nodiscard]] bool Wrap() const { return m_wrap; }
    void SetFontSize(int value) { if (m_fontSize == value) return; m_fontSize = value; InvalidateLayout(); }
    [[nodiscard]] int FontSize() const { return m_fontSize; }
    // A VFS font file for this label only; empty uses the theme font.
    void SetFontPath(std::string value) { m_fontPath = std::move(value); }
    [[nodiscard]] const std::string& FontPath() const { return m_fontPath; }
    // Extra pixels between characters of a single-line label.
    void SetLetterSpacing(float value) {
        m_letterSpacing = std::isfinite(value) ? std::clamp(value, -64.0f, 64.0f) : 0.0f;
    }
    [[nodiscard]] float LetterSpacing() const { return m_letterSpacing; }
    // The Player leaves this label's colour as authored: on the HUD's
    // Speaker label a speaking character's name colour (nameColor, or
    // nameStyle's colour and gradient) is not applied.
    void SetKeepColor(const bool keep) { m_keepColor = keep; }
    [[nodiscard]] bool KeepColor() const { return m_keepColor; }
    [[nodiscard]] int FontSizeToFit(std::string_view content, int requested,
                                    float width, float height) const;
    // Line to line as a multiple of the font size; 0: the font's own
    // spacing. Only a RichTextLabel sets it.
    [[nodiscard]] virtual float LineHeight() const { return 0.0f; }
    void SetColor(Color value) { m_color = value; m_hasColor = true; }
    // Back to the theme's text colour.
    void ClearColor() { m_hasColor = false; }
    [[nodiscard]] Color GetColor() const { return m_color; }
    [[nodiscard]] bool HasColor() const { return m_hasColor; }
    void SetOutlineSize(int value) { m_outlineSize = std::clamp(value, 0, 12); }
    [[nodiscard]] int OutlineSize() const { return m_outlineSize; }
    void SetOutlineColor(Color value) { m_outlineColor = value; }
    [[nodiscard]] Color OutlineColor() const { return m_outlineColor; }
    // Text effects, all off by default. A shadow shows while its colour has
    // alpha; a gradient while either of its colours does, and it replaces
    // the text colour.
    void SetTextShadowColor(Color value) { m_shadowColor = value; }
    [[nodiscard]] Color TextShadowColor() const { return m_shadowColor; }
    void SetTextShadowOffset(Vec2 value) {
        m_shadowOffset = {Finite(value.x, -64.0f, 64.0f), Finite(value.y, -64.0f, 64.0f)};
    }
    [[nodiscard]] Vec2 TextShadowOffset() const { return m_shadowOffset; }
    void SetTextShadowBlur(float value) { m_shadowBlur = Finite(value, 0.0f, 8.0f); }
    [[nodiscard]] float TextShadowBlur() const { return m_shadowBlur; }
    void SetTextGradientFrom(Color value) { m_gradientFrom = value; }
    [[nodiscard]] Color TextGradientFrom() const { return m_gradientFrom; }
    void SetTextGradientTo(Color value) { m_gradientTo = value; }
    [[nodiscard]] Color TextGradientTo() const { return m_gradientTo; }
    void SetTextGradientHorizontal(bool value) { m_gradientHorizontal = value; }
    [[nodiscard]] bool TextGradientHorizontal() const { return m_gradientHorizontal; }
    // Faux bold: pixels added on each side of the glyphs (0..4, 0 = off);
    // negative (-1) picks about 4% of the font size, at least a pixel.
    void SetFauxBold(float value) { m_fauxBold = value < 0.0f ? -1.0f : Finite(value, 0.0f, 4.0f); }
    [[nodiscard]] float FauxBold() const { return m_fauxBold; }
    // Faux italic: slant in degrees (-20..20, 0 = off).
    void SetFauxItalic(float value) { m_fauxItalic = Finite(value, -20.0f, 20.0f); }
    [[nodiscard]] float FauxItalic() const { return m_fauxItalic; }
    // `fontSize` resolves the automatic faux bold.
    [[nodiscard]] graphics::TextEffects TextEffects(int fontSize = 24) const;
    void SetHorizontalAlignment(HorizontalTextAlignment value) { m_horizontalAlignment=value; }
    void SetVerticalAlignment(VerticalTextAlignment value) { m_verticalAlignment=value; }
    [[nodiscard]] HorizontalTextAlignment HorizontalAlignment() const { return m_horizontalAlignment; }
    [[nodiscard]] VerticalTextAlignment VerticalAlignment() const { return m_verticalAlignment; }
    // The whole line while a typewriter shows a prefix of it: wrapping is
    // decided on the whole line, so characters never jump to the next line
    // as they appear.
    void SetLayoutReference(std::string value) {
        if (m_layoutReference != value) m_layoutReference = std::move(value);
    }
    // Text too long for the box (TextFit.h): shrinks to minFontSize (0:
    // never), then is clipped or ends in an ellipsis; maxLines (0: as many
    // as the box holds) caps a wrapped label's lines.
    void SetMinFontSize(const int value) { m_fit.minFontSize = std::clamp(value, 0, 512); }
    void SetTextOverflow(const TextOverflow value) { m_fit.overflow = value; }
    void SetMaxLines(const int value) { m_fit.maxLines = std::clamp(value, 0, kMaxTextFitLines); }
    [[nodiscard]] const TextFitPolicy& TextFit() const { return m_fit; }
    // What the label showed when last drawn: its size and where its text was cut.
    [[nodiscard]] const FittedText& LastFit() const { return m_lastFit; }

protected:
    // The fit of `whole` drawn in `font` at `size` in this label's box.
    [[nodiscard]] const FittedText& FitWhole(graphics::Renderer2D& renderer, const std::string& whole,
                                             const std::string& font, int size, Vec2 box) const;
    TextFitPolicy m_fit;
    mutable TextFitCache m_fitCache;
    mutable FittedText m_lastFit;

    [[nodiscard]] const std::string& LayoutReference() const { return m_layoutReference; }
    Vec2 MeasureOverride(Vec2 available) override;
    void DrawSelf(graphics::Renderer2D& renderer, const Theme& theme) override;
    // `text` with line breaks at UAX #14 opportunities and 禁則, found on the
    // layout reference while `text` is the start of it.
    [[nodiscard]] std::string ReflowedText(graphics::Renderer2D& renderer, const std::string& font,
                                           int size, float width, const std::string& text) const;

private:
    static float Finite(float value, float low, float high) {
        return std::isfinite(value) ? std::clamp(value, low, high) : 0.0f;
    }
    // Reflowed text built for the full text, so a label that does not change
    // builds it once instead of every frame.
    [[nodiscard]] const std::string& WholeReflowedText(graphics::Renderer2D& renderer,
                                                       const std::string& font, int size,
                                                       float width, const std::string& whole) const;
    std::string m_layoutReference;
    // The breaks are for this source, font, size and width.
    mutable std::string m_reflowSource;
    mutable std::string m_reflowFont;
    mutable int m_reflowSize = 0;
    mutable int m_reflowWidth = -1;
    mutable std::vector<std::size_t> m_reflowBreaks;
    mutable std::uint64_t m_reflowGeneration = 0;
    mutable std::string m_reflowedFor;
    mutable std::string m_reflowed;
    mutable std::uint64_t m_reflowedGeneration = 0;
    std::string m_text;
    bool m_wrap = false;
    int m_fontSize = 0;
    std::string m_fontPath;
    float m_letterSpacing = 0.0f;
    bool m_keepColor = false;
    Color m_color{};
    bool m_hasColor = false;
    int m_outlineSize = 0;
    Color m_outlineColor{0, 0, 0, 255};
    Color m_shadowColor{0, 0, 0, 0};
    Vec2 m_shadowOffset{2.0f, 2.0f};
    float m_shadowBlur = 0.0f;
    Color m_gradientFrom{0, 0, 0, 0};
    Color m_gradientTo{0, 0, 0, 0};
    bool m_gradientHorizontal = false;
    float m_fauxBold = 0.0f;
    float m_fauxItalic = 0.0f;
    HorizontalTextAlignment m_horizontalAlignment = HorizontalTextAlignment::Left;
    VerticalTextAlignment m_verticalAlignment = VerticalTextAlignment::Top;
};

class Button : public Control {
public:
    using Activated = std::function<void()>;
    explicit Button(std::string text = {}, std::string name = "Button");
    ~Button() override;
    [[nodiscard]] std::string_view TypeName() const override { return "Button"; }
    void SetText(std::string value) { if (m_text == value) return; m_text = std::move(value); InvalidateLayout(); }
    [[nodiscard]] const std::string& Text() const { return m_text; }
    void SetFontSize(int value) { if (m_fontSize == value) return; m_fontSize = value; InvalidateLayout(); }
    [[nodiscard]] int FontSize() const { return m_fontSize; }
    void SetTextColor(Color value) { m_textColor = value; m_hasTextColor = true; }
    void ClearTextColor() { m_hasTextColor = false; }
    // A project font file for the caption; empty uses the theme font.
    void SetFontPath(std::string value) { m_fontPath = std::move(value); InvalidateLayout(); }
    [[nodiscard]] const std::string& FontPath() const { return m_fontPath; }
    [[nodiscard]] Color GetTextColor() const { return m_textColor; }
    [[nodiscard]] bool HasTextColor() const { return m_hasTextColor; }
    // A disabled button's caption, one rule for every button (stock, TSX,
    // editor-made, runtimeType): its disabled text colour as authored (here or
    // on its panel); else its own text colour at its disabled opacity; a
    // button whose text colour comes from the theme takes the theme's
    // disabled text colour.
    void SetDisabledTextColor(std::optional<Color> value) { m_disabledTextColor = value; }
    [[nodiscard]] const std::optional<Color>& DisabledTextColor() const { return m_disabledTextColor; }
    void SetDisabledOpacity(float value) { m_disabledOpacity = std::clamp(value, 0.0f, 1.0f); }
    [[nodiscard]] float DisabledOpacity() const { return m_disabledOpacity; }
    [[nodiscard]] Color DisabledCaptionColor(Color themeDisabled) const;
    // The caption colour for the button's state (hover, focus, pressed, disabled).
    [[nodiscard]] Color CaptionColor(Color themeText, Color themeDisabled) const;
    void SetOnActivated(Activated value) { m_activated = std::move(value); }
    // Authored onClick action id, kept so hosts can choose default feedback
    // (for example a cancel sound) without parsing the UI document again.
    void SetActivationActionId(std::string value) { m_activationActionId = std::move(value); }
    [[nodiscard]] const std::string& ActivationActionId() const { return m_activationActionId; }
    void SetBindingAction(std::string action);
    [[nodiscard]] const std::string& BindingAction() const { return m_bindingAction; }
    void SetBindingDevice(BindingDevice device);
    [[nodiscard]] BindingDevice GetBindingDevice() const { return m_bindingDevice; }
    [[nodiscard]] bool SetWheelThreshold(float threshold);
    [[nodiscard]] float WheelThreshold() const { return m_wheelThreshold; }
    void SetWheelUpText(std::string value) { m_wheelUpText = std::move(value); RefreshBindingText(); }
    [[nodiscard]] const std::string& WheelUpText() const { return m_wheelUpText; }
    void SetWheelDownText(std::string value) { m_wheelDownText = std::move(value); RefreshBindingText(); }
    [[nodiscard]] const std::string& WheelDownText() const { return m_wheelDownText; }
    void SetBindingPrompt(std::string value) { m_bindingPrompt = std::move(value); }
    [[nodiscard]] const std::string& BindingPrompt() const { return m_bindingPrompt; }
    void SetUnboundText(std::string value) { m_unboundText = std::move(value); }
    [[nodiscard]] const std::string& UnboundText() const { return m_unboundText; }
    void SetBindingConflictText(std::string value) { m_bindingConflictText = std::move(value); }
    [[nodiscard]] const std::string& BindingConflictText() const { return m_bindingConflictText; }
    void SetBindingConfirmText(std::string value) { m_bindingConfirmText = std::move(value); }
    [[nodiscard]] const std::string& BindingConfirmText() const { return m_bindingConfirmText; }
    void SetBindingLimitText(std::string value) { m_bindingLimitText = std::move(value); }
    [[nodiscard]] const std::string& BindingLimitText() const { return m_bindingLimitText; }
    void SetEscapeCancelsBinding(bool value) { m_escapeCancelsBinding = value; }
    [[nodiscard]] bool EscapeCancelsBinding() const { return m_escapeCancelsBinding; }
    void SetAllowSharedBinding(bool value) { m_allowSharedBinding = value; }
    [[nodiscard]] bool AllowSharedBinding() const { return m_allowSharedBinding; }
    void SetConfirmSharedBinding(bool value) { m_confirmSharedBinding = value; }
    [[nodiscard]] bool ConfirmSharedBinding() const { return m_confirmSharedBinding; }
    void SetDeleteClearsBinding(bool value) { m_deleteClearsBinding = value; }
    [[nodiscard]] bool DeleteClearsBinding() const { return m_deleteClearsBinding; }
    void SetAddCapturedBinding(bool value) { m_addCapturedBinding = value; }
    [[nodiscard]] bool AddCapturedBinding() const { return m_addCapturedBinding; }
    void SetSelectableBindingKeys(bool value) {
        m_selectableBindingKeys = value;
        m_selectedBindingIndex = 0;
        RefreshBindingText();
    }
    [[nodiscard]] bool SelectableBindingKeys() const {
        return m_selectableBindingKeys;
    }
    [[nodiscard]] std::size_t SelectedBindingIndex() const {
        return m_selectedBindingIndex;
    }
    // Non-owning input service; UIContext reapplies it after every root swap.
    void SetInputBindingService(Input* input, std::function<void()> onChanged = {});
    [[nodiscard]] bool CapturingBinding() const { return m_capturingBinding; }
    [[nodiscard]] bool CapturingWheelBinding() const { return m_capturingWheelBinding; }
    void SetActionInvocation(ActionInvocation value) { m_action = std::move(value); }
    [[nodiscard]] const ActionInvocation& BoundAction() const { return m_action; }
    void SetHorizontalAlignment(HorizontalTextAlignment value) { m_horizontalAlignment=value; }
    void SetVerticalAlignment(VerticalTextAlignment value) { m_verticalAlignment=value; }
    [[nodiscard]] HorizontalTextAlignment HorizontalAlignment() const { return m_horizontalAlignment; }
    [[nodiscard]] VerticalTextAlignment VerticalAlignment() const { return m_verticalAlignment; }
    // Inset of the caption's area from the layout box: x = left, y = top,
    // w = right, h = bottom, in layout pixels. Moves the text off uneven
    // button art (a drop shadow under the face) without editing the image.
    // Each side is clamped to 0..kMaxContentPadding; non-finite sides are 0.
    static constexpr float kMaxContentPadding = 2048.0f;
    void SetContentPadding(Rect value);
    [[nodiscard]] Rect ContentPadding() const { return m_contentPadding; }
    // The rectangle the caption is laid out in: the layout box minus
    // contentPadding, then a small side inset on narrow buttons.
    [[nodiscard]] Rect CaptionArea() const;
    // A caption too long for the caption area (TextFit.h): shrinks to
    // minFontSize (0: never), then is clipped or ends in an ellipsis. With
    // a policy the caption may wrap: maxLines 0 takes as many lines as the
    // area holds, 1 keeps it on one line.
    void SetMinFontSize(const int value) { m_fit.minFontSize = std::clamp(value, 0, 512); }
    void SetTextOverflow(const TextOverflow value) { m_fit.overflow = value; }
    void SetMaxLines(const int value) { m_fit.maxLines = std::clamp(value, 0, kMaxTextFitLines); }
    [[nodiscard]] const TextFitPolicy& TextFit() const { return m_fit; }
    // What the caption showed when last drawn: its size and where it was cut.
    [[nodiscard]] const FittedText& LastFit() const { return m_lastFit; }
    void Activate();
    void HandleEvent(UIEvent& event) override;
    void Update(float deltaSeconds) override;

protected:
    Vec2 MeasureOverride(Vec2 available) override;
    void DrawSelf(graphics::Renderer2D& renderer, const Theme& theme) override;
    // Image-backed subclasses still need the normal Button caption for
    // dynamic list rows and skinned settings controls. Keeping caption
    // rendering here avoids painting the default button chrome twice.
    void DrawTextContent(graphics::Renderer2D& renderer,
                         const Theme& theme) const;
    // The caption in `color` and the given alignment, fitted by the policy:
    // for a subclass that picks its own caption colour.
    void DrawCaption(graphics::Renderer2D& renderer, const Theme& theme, Color color,
                     HorizontalTextAlignment horizontal, VerticalTextAlignment vertical) const;

private:
    struct PendingSharedBinding {
        int key = 0;
        std::optional<int> replacingKey;
        bool add = false;
    };
    void ApplyBindingKey(int key, std::optional<int> replacingKey, bool add,
                         bool allowConflict);
    void RefreshBindingText();
    std::string m_text;
    std::string m_bindingAction;
    BindingDevice m_bindingDevice = BindingDevice::Keyboard;
    float m_wheelThreshold = 0.0f;
    std::string m_wheelUpText = "Wheel Up";
    std::string m_wheelDownText = "Wheel Down";
    std::string m_bindingPrompt = "Press a key";
    std::string m_unboundText = "Unbound";
    std::string m_bindingConflictText = "Already assigned";
    std::string m_bindingConfirmText = "Already assigned - activate again to share";
    std::string m_bindingLimitText = "Too many keys";
    Input* m_bindingInput = nullptr;
    std::function<void()> m_bindingChanged;
    float m_bindingFeedbackSeconds = 0.0f;
    bool m_capturingBinding = false;
    bool m_capturingWheelBinding = false;
    bool m_escapeCancelsBinding = true;
    bool m_allowSharedBinding = false;
    bool m_confirmSharedBinding = false;
    bool m_deleteClearsBinding = false;
    bool m_addCapturedBinding = false;
    bool m_selectableBindingKeys = false;
    std::size_t m_selectedBindingIndex = 0;
    std::optional<int> m_replacingBindingKey;
    std::optional<PendingSharedBinding> m_pendingSharedBinding;
    int m_fontSize = 0;
    std::string m_fontPath;
    Color m_textColor{};
    bool m_hasTextColor = false;
    std::optional<Color> m_disabledTextColor;
    // The authoring default (UiAppearance::disabledOpacity).
    float m_disabledOpacity = 0.5f;
    ActionInvocation m_action;
    Activated m_activated;
    std::string m_activationActionId;
    HorizontalTextAlignment m_horizontalAlignment = HorizontalTextAlignment::Center;
    VerticalTextAlignment m_verticalAlignment = VerticalTextAlignment::Center;
    Rect m_contentPadding{0, 0, 0, 0};
    TextFitPolicy m_fit;
    mutable TextFitCache m_fitCache;
    mutable FittedText m_lastFit;
};

// A compact button that keeps the normal button interaction and actions but
// renders only its glyph. It is intended for HUD toolbars without button chrome.
class IconButton final : public Button {
public:
    explicit IconButton(std::string icon = {}, std::string name = "IconButton") : Button(std::move(icon), std::move(name)) {}
    [[nodiscard]] std::string_view TypeName() const override { return "IconButton"; }
protected:
    Vec2 MeasureOverride(Vec2 available) override;
    void DrawSelf(graphics::Renderer2D& renderer, const Theme& theme) override;
};

// Image-backed button used by commercial VN interfaces.  Keeping all four
// interaction textures on one control preserves authored hit testing,
// keyboard focus, accessibility, and Actions without requiring a behavior
// graph just to swap sibling TextureRect visibility on hover/press.
class TextureButton final : public Button {
public:
    explicit TextureButton(std::string name = "TextureButton")
        : Button({}, std::move(name)) {}
    [[nodiscard]] std::string_view TypeName() const override {
        return "TextureButton";
    }
    void SetNormalPath(std::string value) { m_normalPath = std::move(value); }
    void SetHoverPath(std::string value) { m_hoverPath = std::move(value); }
    void SetPressedPath(std::string value) { m_pressedPath = std::move(value); }
    void SetDisabledPath(std::string value) { m_disabledPath = std::move(value); }
    [[nodiscard]] const std::string& NormalPath() const { return m_normalPath; }
    [[nodiscard]] const std::string& HoverPath() const { return m_hoverPath; }
    [[nodiscard]] const std::string& PressedPath() const { return m_pressedPath; }
    [[nodiscard]] const std::string& DisabledPath() const { return m_disabledPath; }
    void CollectImageDependencies(std::vector<std::string>& paths) const override;
    void SetScaleMode(TextureScaleMode value) { m_scaleMode = value; }
    [[nodiscard]] TextureScaleMode ScaleMode() const { return m_scaleMode; }
    // Non-zero margins (image pixels: left, top, right, bottom) draw every
    // state image as a nine-slice: corners keep their size (times
    // PatchScale), edges and centre stretch to the button.
    void SetPatchMargins(Rect value) { m_patchMargins = value; }
    [[nodiscard]] Rect PatchMargins() const { return m_patchMargins; }
    void SetPatchScale(float value) { m_patchScale = value; }
    [[nodiscard]] float PatchScale() const { return m_patchScale; }
    [[nodiscard]] bool NineSlice() const {
        return m_patchMargins.x > 0 || m_patchMargins.y > 0 || m_patchMargins.w > 0 || m_patchMargins.h > 0;
    }

protected:
    void DrawSelf(graphics::Renderer2D& renderer, const Theme& theme) override;

private:
    std::string m_normalPath;
    std::string m_hoverPath;
    std::string m_pressedPath;
    std::string m_disabledPath;
    TextureScaleMode m_scaleMode = TextureScaleMode::Stretch;
    Rect m_patchMargins{0, 0, 0, 0};
    float m_patchScale = 1.0f;
};

class TextureRect : public Control {
public:
    using SourceLoader = std::function<std::optional<std::string>(std::string_view)>;
    explicit TextureRect(std::string path = {}, std::string name = "TextureRect")
        : Control(std::move(name)), m_path(std::move(path)) { SetMouseFilter(MouseFilter::Ignore); }
    [[nodiscard]] std::string_view TypeName() const override { return "TextureRect"; }
    Status SetPath(std::string value);
    Status SetSourceLoader(SourceLoader loader);
    [[nodiscard]] const std::string& Path() const { return m_path; }
    void CollectImageDependencies(std::vector<std::string>& paths) const override;
    Status SetTexture(ResourceRefValue value);
    [[nodiscard]] const ResourceRefValue& Texture() const { return m_texture; }
    void SetOpacity(float value);
    [[nodiscard]] float Opacity() const { return m_opacity; }
    void SetScaleMode(TextureScaleMode value) { m_scaleMode=value; }
    [[nodiscard]] TextureScaleMode ScaleMode() const { return m_scaleMode; }
    void SetHorizontalAlignment(HorizontalTextAlignment value) { m_horizontalAlignment=value; }
    void SetVerticalAlignment(VerticalTextAlignment value) { m_verticalAlignment=value; }
    [[nodiscard]] HorizontalTextAlignment HorizontalAlignment() const { return m_horizontalAlignment; }
    [[nodiscard]] VerticalTextAlignment VerticalAlignment() const { return m_verticalAlignment; }
    void SetLockAspectRatio(bool value) { m_lockAspectRatio=value; }
    [[nodiscard]] bool LockAspectRatio() const { return m_lockAspectRatio; }
    // A sub-rectangle of the image in source pixels (an atlas cell); an empty
    // rectangle shows the whole image.
    void SetRegion(Rect value) { m_region = value; }
    [[nodiscard]] Rect Region() const { return m_region; }
protected:
    void DrawSelf(graphics::Renderer2D& renderer, const Theme& theme) override;
private:
    Rect m_region{};
    std::string m_path;
    std::string m_displayPath;
    SourceLoader m_loader;
    std::optional<sdk::LayeredPortrait> m_portrait;
    std::optional<sdk::LayeredPortrait> m_displayPortrait;
    std::string m_displayPortraitPath;
    ResourceRefValue m_texture;
    float m_opacity = 1.0f;
    TextureScaleMode m_scaleMode = TextureScaleMode::Stretch;
    HorizontalTextAlignment m_horizontalAlignment = HorizontalTextAlignment::Center;
    VerticalTextAlignment m_verticalAlignment = VerticalTextAlignment::Center;
    bool m_lockAspectRatio = true;
};

class MotionRect final : public Control {
public:
    using SourceLoader =
        std::function<std::optional<std::string>(std::string_view)>;
    using MarkerSink = std::function<void(const sdk::MotionAudioMarker&)>;

    explicit MotionRect(std::string name = "MotionRect") : Control(std::move(name)) {
        SetMouseFilter(MouseFilter::Ignore);
    }
    [[nodiscard]] std::string_view TypeName() const override { return "MotionRect"; }
    Status SetPath(std::string value);
    [[nodiscard]] const std::string& Path() const { return m_path; }
    // Replacing the loader reloads even an unchanged path. A failed reload
    // retains the previously playable clip and loader for preview revisions.
    Status SetSourceLoader(SourceLoader loader);
    void SetMarkerSink(MarkerSink sink) { m_markerSink = std::move(sink); }
    void SetAutoplay(bool value) {
        m_autoplay = value;
        if (!m_playingExplicit) m_playing = value;
    }
    [[nodiscard]] bool Autoplay() const { return m_autoplay; }
    void SetPlaying(bool value) { m_playingExplicit = true; m_playing = value; }
    [[nodiscard]] bool Playing() const { return m_playing; }
    Status SetSpeed(double value);
    [[nodiscard]] double Speed() const { return m_speed; }
    void Seek(double seconds);
    [[nodiscard]] double Position() const { return m_position; }
    [[nodiscard]] const sdk::MotionClip* Clip() const { return m_clip.get(); }
    void CollectImageDependencies(std::vector<std::string>& paths) const override;
    void Update(float deltaSeconds) override;

protected:
    void DrawSelf(graphics::Renderer2D& renderer, const Theme& theme) override;

private:
    Status LoadPath(std::string value, bool forceReload);
    void EmitMarkers(double from, double to, bool includeStart);
    std::string m_path;
    SourceLoader m_loader;
    MarkerSink m_markerSink;
    std::unique_ptr<sdk::MotionClip> m_clip;
    std::unique_ptr<sdk::MotionSampler> m_sampler;
    double m_position = 0;
    double m_playbackTime = 0;
    double m_speed = 1;
    bool m_startMarkersPending = true;
    bool m_autoplay = true;
    bool m_playing = true;
    bool m_playingExplicit = false;
};

struct SpriteGlyph {
    std::string character;
    std::string path;
    float x = 0;
    float y = 0;
    float width = 0;
    float height = 0;
};

// One data-driven sprite alphabet replaces a control per glyph/slot.
class SpriteText final : public Control {
public:
    explicit SpriteText(std::string name = "SpriteText") : Control(std::move(name)) {
        SetMouseFilter(MouseFilter::Ignore);
    }
    [[nodiscard]] std::string_view TypeName() const override { return "SpriteText"; }
    void SetText(std::string value) { m_text = std::move(value); }
    [[nodiscard]] const std::string& Text() const { return m_text; }
    void SetGlyphs(std::vector<SpriteGlyph> value) { m_glyphs = std::move(value); }
    [[nodiscard]] const std::vector<SpriteGlyph>& Glyphs() const { return m_glyphs; }
    void SetAdvance(float value) { m_advance = value; }
    [[nodiscard]] float Advance() const { return m_advance; }
    void CollectImageDependencies(std::vector<std::string>& paths) const override;
protected:
    void DrawSelf(graphics::Renderer2D& renderer, const Theme& theme) override;
private:
    std::string m_text;
    std::vector<SpriteGlyph> m_glyphs;
    float m_advance = 0;
};

class ProgressBar : public Control {
public:
    explicit ProgressBar(std::string name = "ProgressBar") : Control(std::move(name)) { SetMouseFilter(MouseFilter::Ignore); }
    [[nodiscard]] std::string_view TypeName() const override { return "ProgressBar"; }
    // The value is kept as given and shown inside the range, so a value and
    // a range bound in either order (a meter bound to 0..1000) draw alike.
    void SetRange(double minimum, double maximum);
    void SetMinimum(double minimum) { SetRange(minimum, std::max(minimum, m_maximum)); }
    void SetMaximum(double maximum) { SetRange(std::min(m_minimum, maximum), maximum); }
    void SetValue(double value);
    [[nodiscard]] double Value() const { return m_value; }
    [[nodiscard]] double Minimum() const { return m_minimum; }
    [[nodiscard]] double Maximum() const { return m_maximum; }
    // Authored track and fill colours (a node's background and focus
    // colour); unset keeps the theme's.
    void SetColors(std::optional<Color> track, std::optional<Color> fill) {
        m_track = track;
        m_fill = fill;
    }
protected:
    Vec2 MeasureOverride(Vec2 available) override;
    void DrawSelf(graphics::Renderer2D& renderer, const Theme& theme) override;
private:
    double m_minimum = 0.0, m_maximum = 100.0, m_value = 0.0, m_given = 0.0;
    std::optional<Color> m_track;
    std::optional<Color> m_fill;
};

class ColorRect : public Control {
public:
    explicit ColorRect(Color color = {}, std::string name = "ColorRect") : Control(std::move(name)), m_color(color) { SetMouseFilter(MouseFilter::Ignore); }
    [[nodiscard]] std::string_view TypeName() const override { return "ColorRect"; }
    void SetColor(Color value) { m_color=value; }
    [[nodiscard]] Color GetColor() const { return m_color; }
protected: void DrawSelf(graphics::Renderer2D& renderer,const Theme& theme) override;
private: Color m_color;
};

class CheckBox : public Button {
public:
    using Toggled=std::function<void(bool)>;
    // Its words start after the box, so they never run under it.
    explicit CheckBox(std::string text={},std::string name="CheckBox") : Button(std::move(text),std::move(name)) {
        SetContentPadding({kBoxSpace, 0, 0, 0});
    }
    static constexpr float kBoxSpace = 40.0f;
    [[nodiscard]] std::string_view TypeName() const override { return "CheckBox"; }
    void SetChecked(bool value){m_checked=value;SetVisualChecked(value);}
    [[nodiscard]] bool Checked() const{return m_checked;}
    void SetOnToggled(Toggled value){m_toggled=std::move(value);}
    void HandleEvent(UIEvent& event) override;
protected:void DrawSelf(graphics::Renderer2D& renderer,const Theme& theme) override;
private:bool m_checked=false;Toggled m_toggled;
};

class Slider : public Control {
public:
    using Changed=std::function<void(double)>;
    explicit Slider(std::string name="Slider") : Control(std::move(name)){SetFocusMode(FocusMode::All);}
    [[nodiscard]] std::string_view TypeName() const override{return "Slider";}
    void SetRange(double minimum,double maximum,double step=0.0);
    void SetValue(double value);
    void SetValueSilently(double value);
    [[nodiscard]] double Value() const{return m_value;}
    [[nodiscard]] double Minimum() const{return m_min;}
    [[nodiscard]] double Maximum() const{return m_max;}
    [[nodiscard]] double Step() const{return m_step;}
    void SetRailPath(std::string value){m_railPath=std::move(value);}
    void SetRailHoverPath(std::string value){m_railHoverPath=std::move(value);}
    void SetRailPressedPath(std::string value){m_railPressedPath=std::move(value);}
    void SetKnobPath(std::string value){m_knobPath=std::move(value);}
    void SetKnobHoverPath(std::string value){m_knobHoverPath=std::move(value);}
    void SetKnobPressedPath(std::string value){m_knobPressedPath=std::move(value);}
    [[nodiscard]] const std::string& RailPath() const{return m_railPath;}
    [[nodiscard]] const std::string& RailHoverPath() const{return m_railHoverPath;}
    [[nodiscard]] const std::string& RailPressedPath() const{return m_railPressedPath;}
    [[nodiscard]] const std::string& KnobPath() const{return m_knobPath;}
    [[nodiscard]] const std::string& KnobHoverPath() const{return m_knobHoverPath;}
    [[nodiscard]] const std::string& KnobPressedPath() const{return m_knobPressedPath;}
    void CollectImageDependencies(std::vector<std::string>& paths) const override;
    void SetRailHeight(float value){m_railHeight=std::max(1.0f,value);}
    void SetKnobSize(float value){m_knobSize=std::max(1.0f,value);}
    void SetFillRailToValue(bool value){m_fillRailToValue=value;}
    // Names a Player option (`player.options`) this slider edits. The host
    // sets its range and value and writes every change back.
    void SetOptionKey(std::string value){m_optionKey=std::move(value);}
    [[nodiscard]] const std::string& OptionKey() const{return m_optionKey;}
    [[nodiscard]] float RailHeight() const{return m_railHeight;}
    [[nodiscard]] float KnobSize() const{return m_knobSize;}
    [[nodiscard]] bool FillRailToValue() const{return m_fillRailToValue;}
    void SetOnChanged(Changed value){m_changed=std::move(value);}
    void HandleEvent(UIEvent& event) override;
    bool PerformAccessibilityAction(std::string_view action,
                                    std::string_view value = {}) override;
protected:Vec2 MeasureOverride(Vec2 available) override;void DrawSelf(graphics::Renderer2D& renderer,const Theme& theme) override;
private:void SetFromPosition(float x);double m_min=0,m_max=1,m_step=0,m_value=0;Changed m_changed;
    std::string m_railPath,m_railHoverPath,m_railPressedPath;
    std::string m_knobPath,m_knobHoverPath,m_knobPressedPath;
    float m_railHeight=6.0f,m_knobSize=14.0f;
    bool m_fillRailToValue=false;
    std::string m_optionKey;
};

class LineEdit : public Control {
public:
    using Submitted=std::function<void(const std::string&)>;
    explicit LineEdit(std::string text={},std::string name="LineEdit");
    [[nodiscard]] std::string_view TypeName() const override{return "LineEdit";}
    [[nodiscard]] bool CapturesTextInput() const override { return true; }
    void SetText(std::string value){m_text=std::move(value);m_cursor=m_text.size();m_selectionAnchor=m_cursor;InvalidateLayout();}
    [[nodiscard]] const std::string& Text() const{return m_text;}
    [[nodiscard]] std::size_t CaretByteOffset() const { return m_cursor; }
    [[nodiscard]] std::size_t SelectionStartByteOffset() const { return std::min(m_cursor, m_selectionAnchor); }
    [[nodiscard]] std::size_t SelectionEndByteOffset() const { return std::max(m_cursor, m_selectionAnchor); }
    void SetSelectionBytes(std::size_t start, std::size_t end);
    void SetPlaceholder(std::string value){m_placeholder=std::move(value);}
    [[nodiscard]] const std::string& Placeholder() const{return m_placeholder;}
    void SetOnSubmitted(Submitted value){m_submitted=std::move(value);}
    // Escape while focused runs this (a name prompt cancels); without a
    // handler Escape passes on.
    void SetOnCancelled(std::function<void()> value){m_cancelled=std::move(value);}
    // Text size in pixels; 0 uses the theme's.
    void SetFontSize(int value){m_fontSize=std::max(0,value);InvalidateLayout();}
    [[nodiscard]] int FontSize() const{return m_fontSize;}
    // Most characters (grapheme clusters) typing or pasting may leave; 0: no limit.
    void SetMaxLength(std::size_t value){m_maxLength=value;}
    [[nodiscard]] std::size_t MaxLength() const{return m_maxLength;}
    // Authored colours; without them the theme's are used.
    void SetTextColor(std::optional<Color> value){m_textColor=value;}
    void SetFocusColor(std::optional<Color> value){m_focusColor=value;}
    // The caret's rectangle in layout coordinates (for an IME's candidate window).
    [[nodiscard]] Rect CaretRect() const;
    void Update(float deltaSeconds) override;
    void HandleEvent(UIEvent& event) override;
    [[nodiscard]] AccessibilitySemantics DescribeAccessibility() const override;
    bool PerformAccessibilityAction(std::string_view action,
                                    std::string_view value = {}) override;
protected:Vec2 MeasureOverride(Vec2 available) override;void DrawSelf(graphics::Renderer2D& renderer,const Theme& theme) override;
private:
    void MoveCaret(std::size_t value, bool extend);
    bool DeleteSelection();
    void SetCaretFromPoint(Vec2 point, bool extend);
    // Inserts typed or pasted text at the caret, cut to MaxLength.
    void InsertText(std::string_view value);
    [[nodiscard]] int EffectiveFontSize() const{return m_fontSize>0?m_fontSize:m_themeFontSize;}
    std::string m_text,m_placeholder;
    std::size_t m_cursor=0;
    std::size_t m_selectionAnchor=0;
    bool m_pointerSelecting=false;
    Submitted m_submitted;
    std::function<void()> m_cancelled;
    int m_fontSize=0;
    int m_themeFontSize=24;
    std::size_t m_maxLength=0;
    std::optional<Color> m_textColor,m_focusColor;
    // Where the last draw put the text, relative to the field (the side
    // padding scales with its height; scrolled so the caret stays inside).
    Vec2 m_textOffset{10.0f,8.0f};
    float m_lineHeight=24.0f;
    float m_scroll=0.0f;
    Vec2 m_caret{};
    // Caret blink clock, restarted by every edit or caret move.
    float m_caretClock=0.0f;
};

// Story text with its inline tags ([b], [i], [u], [s], [color], [size],
// [ruby]) drawn styled in `area`, vertically centred, as a Button caption
// draws them. `plainInk` draws every run in `color` (a shadow).
void DrawStyledText(graphics::Renderer2D& renderer, std::string_view markup, Rect area, const std::string& font,
                    int size, Color color, bool centred, bool plainInk = false);

class RichTextLabel : public Label {
public:
    explicit RichTextLabel(std::string markup={},std::string name="RichTextLabel");
    [[nodiscard]] std::string_view TypeName() const override{return "RichTextLabel";}
    void SetMarkup(std::string markup);
    [[nodiscard]] const std::string& Markup() const{return m_markup;}
    void SetVertical(bool value){m_vertical=value;InvalidateLayout();}
    [[nodiscard]] bool Vertical() const{return m_vertical;}
    void SetVerticalRows(std::size_t value){m_verticalRows=value;InvalidateLayout();}
    [[nodiscard]] std::size_t VerticalRows() const{return m_verticalRows;}
    // Line to line as a multiple of the font size (1.5 reads well in CJK and
    // Latin alike); 0, the default, keeps the font's own spacing.
    void SetLineHeight(float value) {
        value = std::isfinite(value) ? std::clamp(value, 0.0f, 4.0f) : 0.0f;
        if (value == m_lineHeight) return;
        m_lineHeight = value;
        InvalidateLayout();
    }
    [[nodiscard]] float LineHeight() const override { return m_lineHeight; }
    [[nodiscard]] AccessibilitySemantics DescribeAccessibility() const override;
    // The whole line's markup while a typewriter shows a prefix of it, so
    // styled and ruby lines wrap the same way at every step of the reveal.
    void SetLayoutReferenceMarkup(std::string_view markup);
protected:
    Vec2 MeasureOverride(Vec2 available) override;
    void DrawSelf(graphics::Renderer2D& renderer,const Theme& theme) override;
private:
    // Styled and ruby text uses the run layout (UAX #14 with 禁則), which
    // places readings over their bases; plain text uses Label's reflow.
    [[nodiscard]] bool UsesRunLayout() const {
        return !m_vertical && (!m_runs.empty() || !m_ruby.empty() || m_lineHeight > 0.0f);
    }
    float m_lineHeight = 0.0f;
public:
    // The Story [link=target] drawn at `point` (screen coordinates) when the
    // label was last drawn; empty when there is none.
    [[nodiscard]] std::string LinkAt(Vec2 point) const {
        for (const auto& [area, link] : m_linkAreas)
            if (point.x >= area.x && point.x <= area.x + area.w && point.y >= area.y &&
                point.y <= area.y + area.h)
                return link;
        return {};
    }
    [[nodiscard]] bool HasLinks() const { return !m_linkAreas.empty(); }
    // The link under the pointer, drawn brighter with a heavier underline.
    void SetHoveredLink(std::string target) { m_hoveredLink = std::move(target); }
    // Where the shown text ends when the label was last drawn (screen
    // coordinates: the right edge and the bottom of its last glyph's line);
    // empty for vertical or empty text. The HUD sets its click-wait mark there.
    [[nodiscard]] std::optional<Rect> TextEnd() const { return m_textEnd; }
private:
    std::optional<Rect> m_textEnd;
    std::string m_textEndKey;
    std::vector<std::pair<Rect, std::string>> m_linkAreas;
    std::string m_hoveredLink;
    void DrawStyled(graphics::Renderer2D& renderer, const Theme& theme, int baseSize, const FittedText& fit);
    // The fit of styled or vertical text (plain horizontal text fits in Label).
    [[nodiscard]] FittedText FitRich(graphics::Renderer2D& renderer, const std::string& font, int size,
                                     bool runLayout);
    std::string m_markup;
    // The plain text m_markup parsed to, and the reference markup last set
    // with what it parsed to: the HUD sets both every frame, and parsing
    // unchanged markup each time was wasted work.
    std::string m_markupPlain;
    std::string m_referenceMarkup;
    std::string m_referencePlain;
    // Text tags that move glyphs count `t` from when this text appeared.
    std::string m_glyphClockKey;
    double m_glyphClockStart = 0.0;
    struct RubyDraw{std::string prefix,base,reading;};
    std::vector<RubyDraw> m_ruby;
    // Inline [font]/[size]/[color]/[b]/[i] runs over Text(); empty when unstyled.
    std::vector<text::TextRun> m_runs;
    std::vector<text::TextRun> m_referenceRuns;
    bool m_vertical=false;
    std::size_t m_verticalRows=0;
};

class NinePatchRect : public Control {
public:
    explicit NinePatchRect(std::string path={},std::string name="NinePatchRect")
        :Control(std::move(name)),m_path(std::move(path)){SetMouseFilter(MouseFilter::Ignore);}
    [[nodiscard]] std::string_view TypeName() const override{return "NinePatchRect";}
    void SetPath(std::string value){m_path=std::move(value);}
    [[nodiscard]] const std::string& Path()const{return m_path;}
    void CollectImageDependencies(std::vector<std::string>& paths) const override;
    void SetPatchMargins(Rect value){m_margins=value;}
    [[nodiscard]] Rect PatchMargins()const{return m_margins;}
    void SetDrawCenter(bool value){m_drawCenter=value;}
    [[nodiscard]] bool DrawCenter()const{return m_drawCenter;}
    // The border is drawn this many times its size in the image (0.5 for an
    // image made at twice the layout's resolution).
    void SetPatchScale(float value){m_patchScale=value;}
    [[nodiscard]] float PatchScale()const{return m_patchScale;}
protected:void DrawSelf(graphics::Renderer2D& renderer,const Theme& theme)override;
private:std::string m_path;Rect m_margins{16,16,16,16};bool m_drawCenter=true;float m_patchScale=1.0f;
};

class TextEdit : public Control {
public:
    explicit TextEdit(std::string text={},std::string name="TextEdit");
    [[nodiscard]] std::string_view TypeName()const override{return "TextEdit";}
    [[nodiscard]] bool CapturesTextInput() const override { return true; }
    void SetText(std::string value){m_text=std::move(value);m_cursor=m_text.size();m_selectionAnchor=m_cursor;InvalidateLayout();}
    [[nodiscard]] const std::string& Text()const{return m_text;}
    [[nodiscard]] std::size_t CaretByteOffset() const { return m_cursor; }
    [[nodiscard]] std::size_t SelectionStartByteOffset() const { return std::min(m_cursor, m_selectionAnchor); }
    [[nodiscard]] std::size_t SelectionEndByteOffset() const { return std::max(m_cursor, m_selectionAnchor); }
    void SetSelectionBytes(std::size_t start, std::size_t end);
    void SetPlaceholder(std::string value){m_placeholder=std::move(value);}
    [[nodiscard]] const std::string& Placeholder()const{return m_placeholder;}
    void SetReadOnly(bool value){m_readOnly=value;}
    [[nodiscard]] bool ReadOnly()const{return m_readOnly;}
    void HandleEvent(UIEvent& event)override;
    [[nodiscard]] AccessibilitySemantics DescribeAccessibility() const override;
    bool PerformAccessibilityAction(std::string_view action,
                                    std::string_view value = {}) override;
protected:Vec2 MeasureOverride(Vec2 available)override;void DrawSelf(graphics::Renderer2D& renderer,const Theme& theme)override;
private:
    void Changed();
    void MoveCaret(std::size_t value, bool extend);
    bool DeleteSelection();
    void SetCaretFromPoint(Vec2 point, bool extend);
    std::string m_text,m_placeholder;
    std::size_t m_cursor=0;
    std::size_t m_selectionAnchor=0;
    bool m_pointerSelecting=false;
    bool m_readOnly=false;
};

class OptionButton : public Button {
public:
    explicit OptionButton(std::string name="OptionButton");
    [[nodiscard]] std::string_view TypeName()const override{return "OptionButton";}
    void SetOptions(std::vector<std::string> options);
    [[nodiscard]] const std::vector<std::string>& Options()const{return m_options;}
    void SetSelected(int value);
    [[nodiscard]] int Selected()const{return m_selected;}
    void HandleEvent(UIEvent& event)override;
protected:void DrawSelf(graphics::Renderer2D& renderer,const Theme& theme)override;
private:void SelectFromUser(int value);std::vector<std::string> m_options;int m_selected=-1;
};

class SpinBox : public Control {
public:
    explicit SpinBox(std::string name="SpinBox");
    [[nodiscard]] std::string_view TypeName()const override{return "SpinBox";}
    void SetRange(double minimum,double maximum,double step=1.0);
    void SetValue(double value);
    [[nodiscard]] double Minimum()const{return m_minimum;}
    [[nodiscard]] double Maximum()const{return m_maximum;}
    [[nodiscard]] double Step()const{return m_step;}
    [[nodiscard]] double Value()const{return m_value;}
    void HandleEvent(UIEvent& event)override;
protected:Vec2 MeasureOverride(Vec2 available)override;void DrawSelf(graphics::Renderer2D& renderer,const Theme& theme)override;
private:void ChangeFromUser(double value);double m_minimum=0,m_maximum=100,m_step=1,m_value=0;
};

class RadioButton : public CheckBox {
public:
    explicit RadioButton(std::string text={},std::string name="RadioButton"):CheckBox(std::move(text),std::move(name)){}
    [[nodiscard]] std::string_view TypeName()const override{return "RadioButton";}
    void SetGroup(std::string value){m_group=std::move(value);}
    [[nodiscard]] const std::string& Group()const{return m_group;}
    void HandleEvent(UIEvent& event)override;
protected:void DrawSelf(graphics::Renderer2D& renderer,const Theme& theme)override;
private:void ClearGroup();std::string m_group;
};

enum class SeparatorOrientation{Horizontal,Vertical};
class Separator : public Control {
public:
    explicit Separator(std::string name="Separator"):Control(std::move(name)){SetMouseFilter(MouseFilter::Ignore);}
    [[nodiscard]] std::string_view TypeName()const override{return "Separator";}
    void SetOrientation(SeparatorOrientation value){m_orientation=value;InvalidateLayout();}
    [[nodiscard]] SeparatorOrientation Orientation()const{return m_orientation;}
protected:Vec2 MeasureOverride(Vec2 available)override;void DrawSelf(graphics::Renderer2D& renderer,const Theme& theme)override;
private:SeparatorOrientation m_orientation=SeparatorOrientation::Horizontal;
};

class ScrollBar : public Slider {
public:
    explicit ScrollBar(std::string name="ScrollBar"):Slider(std::move(name)){}
    [[nodiscard]] std::string_view TypeName()const override{return "ScrollBar";}
    void SetVertical(bool value){m_vertical=value;InvalidateLayout();}
    [[nodiscard]] bool Vertical()const{return m_vertical;}
    void SetPage(double value){m_page=std::max(0.0,value);}
    [[nodiscard]] double Page()const{return m_page;}
    void HandleEvent(UIEvent& event)override;
protected:Vec2 MeasureOverride(Vec2 available)override;void DrawSelf(graphics::Renderer2D& renderer,const Theme& theme)override;
private:void SetFromPosition(Vec2 position);bool m_vertical=true;double m_page=0.1;
};

class VideoRect : public Control {
public:
    struct Playback {
        std::function<bool(std::string_view)> open;
        std::function<void()> close;
        std::function<void(float)> update;
        std::function<bool()> playing;
        std::function<graphics::TextureHandle()> texture;
        std::function<Vec2()> size;
    };
    explicit VideoRect(std::string path={},std::string name="VideoRect"):Control(std::move(name)),m_path(std::move(path)){SetMouseFilter(MouseFilter::Ignore);}
    [[nodiscard]] std::string_view TypeName()const override{return "VideoRect";}
    void SetPath(std::string value);
    [[nodiscard]] const std::string& Path()const{return m_path;}
    void SetPoster(std::string value){m_poster=std::move(value);}
    [[nodiscard]] const std::string& Poster()const{return m_poster;}
    void CollectImageDependencies(std::vector<std::string>& paths) const override;
    void SetAutoplay(bool value);
    [[nodiscard]] bool Autoplay()const{return m_autoplay;}
    void SetLoop(bool value){m_loop=value;}
    [[nodiscard]] bool Loop()const{return m_loop;}
    void SetPlaying(bool value);
    [[nodiscard]] bool Playing()const{return m_playing;}
    void SetPlayback(Playback playback);
    void Update(float deltaSeconds)override;
protected:Vec2 MeasureOverride(Vec2 available)override;void DrawSelf(graphics::Renderer2D& renderer,const Theme& theme)override;
private:std::string m_path,m_poster;bool m_autoplay=true,m_loop=false,m_playing=false;Playback m_playback;
};

}  // namespace px::ui
