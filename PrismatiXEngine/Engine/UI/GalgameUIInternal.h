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
    if (auto* sprite = FindNamed<SpriteText>(banner, "ChapterNumber")) {
        sprite->SetText(visible ? std::string(number) : std::string{});
        return visible;
    }
    // Older authored HUDs use one hidden TextureRect per character and slot.
    for (std::size_t slot = 0; slot < 4; ++slot) {
        for (const char glyph : std::string_view("0123456789-")) {
            const std::string name = "ChapterGlyph" + std::to_string(slot) + "-" +
                (glyph == '-' ? "dash" : std::string(1, glyph));
            if (auto* image = FindNamed<TextureRect>(banner, name))
                image->SetVisibility(visible && slot < number.size() && number[slot] == glyph
                    ? Visibility::Visible : Visibility::Collapsed);
        }
    }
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
