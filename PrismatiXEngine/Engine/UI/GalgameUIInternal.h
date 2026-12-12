// Helpers shared by GalgameUI.cpp and GalgameUIScreens.cpp; not part of the
// UI interface.
#pragma once

#include "Engine/Diagnostics/Diagnostic.h"
#include "Engine/Graphics/Renderer2D.h"
#include "Engine/UI/GalgameUI.h"
#include "Engine/UI/VirtualizedView.h"
#include "Engine/UI/Theme.h"
#include "Engine/UI/Widgets.h"

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace px::ui::galgame {

inline Status GalgameFailure(std::string code, std::string message) {
    diag::Diagnostic d{.severity = diag::Severity::Error,
                       .code = std::move(code),
                       .category = "UI.Galgame",
                       .message = std::move(message)};
    diag::Emit(d);
    return Status::Fail(std::move(d));
}

class CardButton final : public Button {
public:
    using Button::Button;
    void SetImage(std::string value) {
        m_image = std::move(value);
    }
    void SetCaption(std::string title, std::string subtitle) {
        m_title = std::move(title);
        m_subtitle = std::move(subtitle);
        SetText(m_title);
        SetAccessibilityLabel(m_title);
        SetAccessibilityDescription(m_subtitle);
    }
    void CollectImageDependencies(std::vector<std::string>& paths) const override {
        if (!m_image.empty()) paths.push_back(m_image);
    }
protected:
    void DrawSelf(graphics::Renderer2D& renderer, const Theme& theme) override {
        const auto& style = theme.Resolve(*this);
        const auto& box = !Enabled() ? style.disabled : Pressed() ? style.pressed :
            Focused() ? style.focused : Hovered() ? style.hover : style.normal;
        const auto area = LayoutRect();
        renderer.DrawRoundedRect(area, box.cornerRadius, box.background);
        if (!m_image.empty()) renderer.DrawImage(m_image, LayoutRect(), Enabled() ? 210 : 70);
        if (box.borderWidth > 0) renderer.DrawBorder(area, box.borderWidth, box.cornerRadius, box.border);
        const auto color = Enabled() ? style.text : style.textDisabled;
        const Rect title{area.x + 12, area.y + 6, std::max(0.0f, area.w - 24), 28};
        const Rect subtitle{title.x, area.y + 36, title.w, std::max(0.0f, area.h - 42)};
        renderer.PushClip(area);
        renderer.DrawTextInRect(m_title, title, style.font, std::min(style.fontSize, 22), color,
            graphics::HorizontalAlignment::Left, graphics::VerticalAlignment::Top, true);
        renderer.DrawTextInRect(m_subtitle, subtitle, style.font, std::min(style.fontSize, 16), color,
            graphics::HorizontalAlignment::Left, graphics::VerticalAlignment::Top, true);
        renderer.PopClip();
    }
private:
    std::string m_image;
    std::string m_title;
    std::string m_subtitle;
};

// The stock Save and Load screens' slot: the save's picture at the left,
// then its number (or Quick / Auto), when it was saved, the chapter and the
// line on screen. Laid out from its own size, so a slot stays whole at any
// aspect ratio. Words it draws itself, in the player's language.
struct SlotCardText {
    std::string empty;
    std::string quick;
    std::string autoSave;
    // Delete mode: hovering or focusing a save shows it about to go.
    bool deleting = false;
};

class SlotCard final : public Button {
public:
    explicit SlotCard(SlotCardText text) : m_text(std::move(text)) {}
    void SetSlot(const GalgameItem& item);
    void CollectImageDependencies(std::vector<std::string>& paths) const override {
        if (!m_item.image.empty()) paths.push_back(m_item.image);
    }
protected:
    void DrawSelf(graphics::Renderer2D& renderer, const Theme& theme) override;
private:
    // `text` cut to `lines` lines of `width` at `size`, ending in an
    // ellipsis when it had to be cut; remembered until the inputs change.
    const std::string& Fit(graphics::Renderer2D& renderer, std::size_t which, const std::string& text,
                           const std::string& font, int size, float width, int lines);
    SlotCardText m_text;
    GalgameItem m_item;
    bool m_occupied = false;
    struct Fitted {
        std::string source;
        std::string font;
        int size = 0;
        float width = 0.0f;
        int lines = 0;
        std::string result;
    };
    Fitted m_fitted[2];
};

template <typename T>
T* FindNamed(Control* root, std::string_view name) {
    if (!root) return nullptr;
    if (root->Name() == name) return dynamic_cast<T*>(root);
    for (const auto& child : root->Children())
        if (auto* control = dynamic_cast<Control*>(child.get()))
            if (auto* found = FindNamed<T>(control, name)) return found;
    return nullptr;
}
inline bool UpdateChapterBanner(Control* root, std::string_view title) {
    auto* banner = FindNamed<Control>(root, "ChapterBanner");
    if (!banner) return false;
    constexpr std::string_view prefix = "CHAPTER ";
    const auto number = title.starts_with(prefix) ? title.substr(prefix.size()) : std::string_view{};
    const bool visible = !number.empty() && number.size() <= 4 &&
        std::ranges::all_of(number, [](char value) {
            return (value >= '0' && value <= '9') || value == '-';
        });
    banner->SetVisibility(visible ? Visibility::Visible : Visibility::Collapsed);
    if (auto* sprite = FindNamed<SpriteText>(banner, "ChapterNumber"))
        sprite->SetText(visible ? std::string(number) : std::string{});
    return visible;
}
inline void SetPresentationText(Label* label, std::string value) {
    if (auto* rich = dynamic_cast<RichTextLabel*>(label))
        rich->SetMarkup(std::move(value));
    else if (label)
        label->SetText(std::move(value));
}

}  // namespace px::ui::galgame

namespace px::ui {

// The items of a built-in list screen (backlog, save slots, gallery).
class GalgameUI::ItemSource final : public IVirtualItemSource {
public:
    ItemSource(std::vector<GalgameItem> items, GalgameUI& owner) : m_items(std::move(items)), m_owner(owner) {}
    std::size_t Count() const override {
        return m_items.size();
    }
    std::string StableKey(std::size_t index) const override {
        return m_items[index].key;
    }
    std::uint64_t Revision() const override {
        return m_revision;
    }
    Status Bind(std::size_t index, Control& item) override {
        if (index >= m_items.size()) {
            diag::Diagnostic d{.severity = diag::Severity::Error, .code = "PXUI2801", .category = "UI.Galgame",
                               .message = "Galgame list binding index is out of range"};
            diag::Emit(d);
            return Status::Fail(std::move(d));
        }
        auto* button = dynamic_cast<Button*>(&item);
        if (!button) {
            diag::Diagnostic d{.severity = diag::Severity::Error, .code = "PXUI2802", .category = "UI.Galgame",
                               .message = "Galgame virtual item factory must create Button controls"};
            diag::Emit(d);
            return Status::Fail(std::move(d));
        }
        const GalgameItem& value = m_items[index];
        // Each item has a name and an accessible name of its own ("slot-3",
        // "#3  Empty"), so assistive technology, journeys and the web's
        // semantic controls can tell two empty slots apart.
        if (!value.key.empty()) button->SetName(value.key);
        button->SetAccessibilityLabel(value.title + (value.subtitle.empty() ? "" : " " + value.subtitle));
        button->SetText(value.title + (value.subtitle.empty() ? "" : "\n" + value.subtitle));
        button->SetEnabled(!value.disabled);
        if (auto* card = dynamic_cast<galgame::CardButton*>(button)) {
            card->SetImage(value.image);
            card->SetCaption(value.title, value.subtitle);
        }
        if (auto* slot = dynamic_cast<galgame::SlotCard*>(button)) slot->SetSlot(value);
        button->SetOnActivated([this, index] {
            if (index < m_items.size()) m_owner.Emit(m_items[index].command, m_items[index].argument);
        });
        return Status::Ok();
    }
private:
    std::vector<GalgameItem> m_items;
    GalgameUI& m_owner;
    std::uint64_t m_revision = 1;
};

}  // namespace px::ui
