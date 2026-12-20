// GalgameUI: filling the built-in screens: the HUD (dialogue, speaker style,
// notices), the backlog, save and load slots and their confirmations, the
// gallery and the settings.
#include "Engine/UI/GalgameUI.h"
#include "Engine/UI/GalgameUIInternal.h"
#include "Engine/Text/Typography.h"
#include "Engine/UI/BuiltinUiPackage.h"
#include "Engine/UI/Actions/BuiltInActionProvider.h"

#include "Engine/Diagnostics/Diagnostic.h"
#include "Engine/Diagnostics/FrameProfiler.h"
#include "Engine/Graphics/Renderer2D.h"
#include "Engine/Platform/Input.h"
#include "Engine/Platform/PlatformInfo.h"
#include "Engine/UI/Layout.h"
#include "Engine/UI/UiApplication.h"
#include "Engine/UI/VirtualizedView.h"
#include "Engine/UI/Widgets.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdio>
#include <cmath>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <utility>


namespace px::ui {

namespace {
std::optional<Color> HexColor(const std::string& text) {
    if ((text.size() != 7 && text.size() != 9) || text[0] != '#') return std::nullopt;
    std::uint8_t channels[4]{0, 0, 0, 255};
    for (std::size_t at = 1, channel = 0; at < text.size(); at += 2, ++channel) {
        unsigned value = 0;
        const auto parsed = std::from_chars(text.data() + at, text.data() + at + 2, value, 16);
        if (parsed.ec != std::errc{} || parsed.ptr != text.data() + at + 2) return std::nullopt;
        channels[channel] = static_cast<std::uint8_t>(value);
    }
    return Color{channels[0], channels[1], channels[2], channels[3]};
}
}  // namespace

void ApplyCharacterNameStyle(DialoguePresentation& view, const std::string& nameColor,
                             const std::optional<sdk::CharacterNameStyle>& nameStyle) {
    view.speakerColor = HexColor(nameColor);
    if (!nameStyle) return;
    const sdk::CharacterNameStyle& source = *nameStyle;
    if (const auto color = HexColor(source.color)) view.speakerColor = color;
    SpeakerStyle style;
    style.outlineColor = HexColor(source.outlineColor);
    style.outlineSize = source.outlineSize;
    const auto from = HexColor(source.gradientFrom), to = HexColor(source.gradientTo);
    if (from && to) style.gradient = std::pair{*from, *to};
    style.gradientHorizontal = source.gradientHorizontal;
    style.shadowColor = HexColor(source.shadowColor);
    style.shadowOffset = {source.shadowX, source.shadowY};
    style.shadowBlur = source.shadowBlur;
    style.font = source.font;
    style.bold = source.bold;
    style.italic = source.italic;
    style.plate = source.plate;
    view.speakerStyle = std::move(style);
}

void GalgameUI::ApplySpeakerStyle(const std::optional<SpeakerStyle>& style) {
    if (!m_speaker || style == m_speakerStyle) return;
    m_speakerStyle = style;
    const SpeakerLook& base = m_speakerBaseLook;
    Label& label = *m_speaker;
    label.SetFontPath(style && !style->font.empty() ? style->font : base.font);
    label.SetOutlineSize(style && style->outlineSize ? *style->outlineSize : base.outlineSize);
    label.SetOutlineColor(style && style->outlineColor ? *style->outlineColor : base.outlineColor);
    if (style && style->shadowColor) {
        label.SetTextShadowColor(*style->shadowColor);
        label.SetTextShadowOffset(style->shadowOffset);
        label.SetTextShadowBlur(style->shadowBlur);
    } else {
        label.SetTextShadowColor(base.shadowColor);
        label.SetTextShadowOffset(base.shadowOffset);
        label.SetTextShadowBlur(base.shadowBlur);
    }
    if (style && style->gradient && !label.KeepColor()) {
        label.SetTextGradientFrom(style->gradient->first);
        label.SetTextGradientTo(style->gradient->second);
        label.SetTextGradientHorizontal(style->gradientHorizontal);
    } else {
        label.SetTextGradientFrom(base.gradientFrom);
        label.SetTextGradientTo(base.gradientTo);
        label.SetTextGradientHorizontal(base.gradientHorizontal);
    }
    // A negative bold (`bold: true`) is resolved from the name's size.
    label.SetFauxBold(style && style->bold ? *style->bold : base.bold);
    label.SetFauxItalic(style && style->italic ? *style->italic : base.italic);
}

Status GalgameUI::ShowHUD(const DialoguePresentation& p) {
    const Status status = InstallTemplate(Screen::HUD);
    if (!status) return status;
    return RefreshHUD(p);
}

void GalgameUI::ShowNotice(const std::string& text, const float seconds) {
    (void)m_viewModel.Write("notice.text", Variant(text));
    // A HUD without its own binding shows it where chapter titles appear.
    if (!m_noticePanel || !m_chapterNotice) return;
    galgame::SetPresentationText(m_chapterNotice, text);
    m_chapterNotice->SetVisibility(Visibility::Visible);
    if (m_musicNotice) m_musicNotice->SetVisibility(Visibility::Collapsed);
    m_noticePanel->RevealFor(seconds);
}

void GalgameUI::ShowSaveNotice(const std::string& text) {
    if (!m_saveNotice || !m_saveNoticeText) {
        // A HUD of the project's own: notice.text, and its NoticePanel briefly.
        ShowNotice(text, 2.0f);
        return;
    }
    (void)m_viewModel.Write("notice.text", Variant(text));
    galgame::SetPresentationText(m_saveNoticeText, text);
    // Long enough to read at a glance, short enough not to stay in the scene.
    m_saveNotice->RevealFor(1.6f);
}

Status GalgameUI::RefreshHUD(const DialoguePresentation& p) {
    if (m_screen != Screen::HUD || !m_context.Root()) return ShowHUD(p);
    if (m_speaker) m_speaker->SetText(p.speaker);
    if (m_messageWindow) m_messageWindow->SetOpacity(p.windowOpacity);
    if (m_dialogue && p.dimReadText != m_dialogueDimmed) {
        m_dialogueDimmed = p.dimReadText;
        // textaread_color in the original message table.
        // Read text keeps its hue but fades halfway to grey, so it stays
        // legible on light and dark message windows alike.
        const Color base = m_dialogueBaseColor;
        const auto toward = [](const std::uint8_t channel) {
            return static_cast<std::uint8_t>((static_cast<int>(channel) * 11 + 128 * 9) / 20);
        };
        m_dialogue->SetColor(m_dialogueDimmed ? Color{toward(base.r), toward(base.g), toward(base.b), base.a}
                                              : m_dialogueBaseColor);
    }
    if (m_dialogue) {
        galgame::SetPresentationText(m_dialogue, p.text);
        if (auto* rich = dynamic_cast<RichTextLabel*>(m_dialogue))
            rich->SetLayoutReferenceMarkup(p.fullText);
        else if (p.fullText != m_dialogueReferenceMarkup) {
            m_dialogueReferenceMarkup = p.fullText;
            m_dialogue->SetLayoutReference(text::ParseRubyMarkup(p.fullText).plain);
        }
        const int requested = static_cast<int>(std::lround(
            m_dialogueBaseFontSize * std::clamp(p.textScale, .75f, 2.0f)));
        const Rect bounds = m_dialogue->LayoutRect();
        const std::string& fitText = p.fullText.empty() ? p.text : p.fullText;
        if (m_dialogueFit.size == 0 || m_dialogueFit.requested != requested ||
            m_dialogueFit.bounds.w != bounds.w || m_dialogueFit.bounds.h != bounds.h ||
            m_dialogueFit.text != fitText) {
            m_dialogueFit = {fitText, requested, bounds,
                             m_dialogue->FontSizeToFit(fitText, requested,
                                                       bounds.w, bounds.h)};
        }
        m_dialogue->SetFontSize(m_dialogueFit.size);
        const std::string desiredEffect = p.reducedMotion ? std::string{} : p.effect;
        if (desiredEffect != m_activeDialogueEffect) {
            if (!m_activeDialogueEffect.empty())
                m_context.ResetAnimationPropertyOverrides("Dialogue");
            m_activeDialogueEffect = desiredEffect;
            m_dialogueEffectFinished = false;
        }
        const bool looping = desiredEffect == "wave" || desiredEffect == "rainbow";
        if (!desiredEffect.empty() &&
            (looping || !m_dialogueEffectFinished)) {
            const float elapsed = std::max(0.0f, p.effectProgress) / 0.6f;
            const float progress = looping ? std::fmod(elapsed, 1.0f)
                                           : std::min(elapsed, 1.0f);
            animation::TrackBinding binding{
                .kind = animation::TargetKind::Text,
                .target = "Dialogue",
                .property = desiredEffect};
            if (const Status applied =
                    m_context.ApplyAnimationProperty(binding, Variant(progress));
                !applied)
                return applied;
            m_dialogueEffectFinished = !looping && progress >= 1.0f;
        }
    }
    if (m_speaker) {
        // A Speaker label that keeps its colour (keepColor) shows every
        // name in the screen's own colour, e.g. on a coloured name plate.
        const bool ownColor = m_speaker->KeepColor();
        if (p.speakerColor && !ownColor) m_speaker->SetColor(*p.speakerColor);
        else if (m_speakerHasBaseColor) m_speaker->SetColor(m_speakerBaseColor);
        else m_speaker->ClearColor();
        ApplySpeakerStyle(p.speakerStyle);
    }
    const std::string plate = p.speakerStyle ? p.speakerStyle->plate : std::string{};
    (void)m_viewModel.Write("dialogue.speakerPlate", Variant(plate));
    (void)m_viewModel.Write("dialogue.hasSpeakerPlate", Variant(!plate.empty()));
    (void)m_viewModel.Write("dialogue.speaker", Variant(p.speaker));
    (void)m_viewModel.Write("dialogue.text", Variant(p.text));
    (void)m_viewModel.Write("chapter.title", Variant(p.chapterTitle));
    m_publishedChapterTitle = p.chapterTitle;
    (void)m_viewModel.Write("music.title", Variant(p.musicTitle));
    const bool chapterChanged = p.chapterTitle != m_lastChapterTitle;
    const bool musicChanged = p.musicTitle != m_lastMusicTitle;
    const bool chapterBannerVisible = chapterChanged &&
        galgame::UpdateChapterBanner(m_context.Root(), p.chapterTitle);
    if (m_noticePanel && (chapterChanged || musicChanged)) {
        const bool showChapter = chapterChanged && !chapterBannerVisible && !p.chapterTitle.empty();
        const bool showMusic = !showChapter && musicChanged && !p.musicTitle.empty();
        // Authored HUDs may deliberately leave notice labels empty and feed
        // them from the runtime presentation model.  View-model writes only
        // update controls that carry an explicit binding, so also update the
        // conventional named controls just as we already do for dialogue.
        if (m_chapterNotice) galgame::SetPresentationText(m_chapterNotice, p.chapterTitle);
        if (m_musicNotice) galgame::SetPresentationText(m_musicNotice, p.musicTitle);
        if (m_chapterNotice)
            m_chapterNotice->SetVisibility(showChapter ? Visibility::Visible : Visibility::Collapsed);
        if (m_musicNotice)
            m_musicNotice->SetVisibility(showMusic ? Visibility::Visible : Visibility::Collapsed);
        if(showChapter||showMusic)m_noticePanel->RevealFor(5.0f);
    }
    m_lastChapterTitle = p.chapterTitle;
    m_lastMusicTitle = p.musicTitle;
    if (m_nvlText) galgame::SetPresentationText(m_nvlText, NvlPageMarkup(p.nvlLines));
    (void)m_viewModel.Write("dialogue.nvl", Variant(p.nvlMode));
    (void)m_viewModel.Write("dialogue.face", Variant(p.face));
    (void)m_viewModel.Write("dialogue.hasSpeaker", Variant(!p.speaker.empty() && !p.nvlMode));
    (void)m_viewModel.Write("dialogue.waiting", Variant(p.waiting));
    // The click-wait mark right after the last glyph, on that line's
    // baseline side, as commercial games place it; or where the HUD puts it.
    if (m_waitGlyph) {
        Vec2 offset{0.0f, 0.0f};
        if (m_waitMarkAtLineEnd && p.waiting && !p.nvlMode)
            if (const auto* rich = dynamic_cast<const RichTextLabel*>(m_dialogue))
                if (const auto end = rich->TextEnd()) {
                    const Rect at = m_waitGlyph->LayoutRect();
                    offset = {end->x + std::max(2.0f, end->h * 0.12f) - at.x,
                              end->y + end->h * 0.82f - at.h - at.y};
                }
        m_waitGlyphOffset = offset;
        const bool bob = m_stockHud && p.waiting && !p.nvlMode && !p.reducedMotion;
        if (!bob) m_waitBobSeconds = 0.0f;
        m_waitBob = bob;
        PlaceWaitGlyph();
    }
    (void)m_viewModel.Write("dialogue.choiceTimed", Variant(p.choiceTimed));
    (void)m_viewModel.Write("dialogue.choiceTimeLeft", Variant(static_cast<double>(p.choiceTimeLeft)));
    (void)m_viewModel.Write("dialogue.choiceTimePercent", Variant(static_cast<double>(p.choiceTimeLeft) * 100.0));
    (void)m_viewModel.Write("dialogue.choiceSecondsLeft", Variant(static_cast<std::int64_t>(p.choiceSecondsLeft)));
    (void)m_viewModel.Write("hud.auto", Variant(p.autoMode));
    (void)m_viewModel.Write("hud.skip", Variant(p.skipMode));
    if (auto* face = galgame::FindNamed<TextureRect>(m_context.Root(), "Face")) {
        if (!p.face.empty() && face->Path() != p.face) (void)face->SetPath(p.face);
        face->SetVisibility(!p.face.empty() && !p.nvlMode ? Visibility::Visible
                                                           : Visibility::Collapsed);
    }
    // NVL shows the page and hides the message window. A HUD with NVLPanel
    // and ADVPanel groups (the built-in one) switches those; an authored HUD
    // with its text controls side by side switches the controls themselves.
    const auto show = [](Control* control, const bool visible) {
        if (control) control->SetVisibility(visible ? Visibility::Visible : Visibility::Collapsed);
    };
    if (auto* page = galgame::FindNamed<Control>(m_context.Root(), "NVLPanel")) show(page, p.nvlMode);
    else show(m_nvlText, p.nvlMode);
    if (auto* window = galgame::FindNamed<Control>(m_context.Root(), "ADVPanel")) show(window, !p.nvlMode);
    else {
        show(m_dialogue, !p.nvlMode);
        show(m_speaker, !p.nvlMode);
        show(m_messageWindow, !p.nvlMode);
    }
    PresentCinema(p);
    if (m_mode) m_mode->SetText(std::string(p.autoMode ? "● AUTO  " : "") + (p.skipMode ? "▶▶ SKIP" : ""));
    if (auto* toolbar = galgame::FindNamed<EdgeRevealContainer>(m_context.Root(), "EdgeToolbar"))
        toolbar->SetReducedMotion(p.reducedMotion);
    const auto disabledAt = [&p](const std::size_t index) {
        return index < p.choiceDisabled.size() && p.choiceDisabled[index];
    };
    const auto reasonAt = [&p](const std::size_t index) {
        return index < p.choiceReasons.size() ? p.choiceReasons[index] : std::string{};
    };
    const bool choicesChanged = p.choices != m_presentedChoices ||
                                p.choiceDisabled != m_presentedChoiceDisabled;
    if (m_choiceList && choicesChanged) {
        // An authored ChoiceList draws the buttons from this data.
        VariantArray items;
        const auto count = p.choices.size();
        // Placed by the ChoiceList's choiceArea/choicePitch/choiceRows.
        ChoiceLayout layout;
        if (const auto* placed = dynamic_cast<const PlacedItemsView*>(m_choiceList);
            placed && placed->HasChoiceLayout()) {
            const Rect& area = placed->ChoiceArea();
            layout = {area.x, area.y, area.w, area.h, placed->ChoicePitch(),
                      ParseChoiceRows(placed->ChoiceRows()).value_or(
                          std::map<std::size_t, std::vector<double>>{})};
        }
        const auto row = layout.offsets.find(count);
        for (std::size_t i = 0; i < count; ++i) {
            double offset = static_cast<double>(i) - (static_cast<double>(count) - 1.0) / 2.0;
            if (row != layout.offsets.end() && i < row->second.size()) offset = row->second[i];
            items.emplace_back(VariantObject{
                {"key", Variant(static_cast<std::int64_t>(i))},
                {"text", Variant(p.choices[i])},
                // Story else=disabled: shown, greyed out and not selectable.
                {"enabled", Variant(!disabledAt(i))},
                {"disabled", Variant(disabledAt(i))},
                {"reason", Variant(reasonAt(i))},
                {"rect", Variant(VariantObject{
                    {"x", Variant(static_cast<double>(layout.x))},
                    {"y", Variant(static_cast<double>(layout.y) +
                                  std::floor(static_cast<double>(layout.halfPitch) * offset))},
                    {"width", Variant(static_cast<double>(layout.width))},
                    {"height", Variant(static_cast<double>(layout.height))}})}});
        }
        (void)m_viewModel.Write("dialogue.choices", Variant(std::move(items)));
        m_presentedChoices = p.choices;
        m_presentedChoiceDisabled = p.choiceDisabled;
    } else if (m_choices && !m_choiceList && choicesChanged) {
        for (std::size_t i = 0; i < p.choices.size(); ++i) {
            Button* button = i < m_choices->Children().size()
                                 ? dynamic_cast<Button*>(m_choices->Children()[i].get())
                                 : nullptr;
            if (!button) {
                if (auto status = Add(*m_choices, MakeMenuButton(
                        p.choices[i], "choice.select", std::to_string(i)));
                    !status)
                    return status;
                button = dynamic_cast<Button*>(m_choices->Children().back().get());
                // Stock choices: translucent black bars that lighten under the pointer.
                if (button) {
                    BoxDecoration box;
                    box.fill = {0, 0, 0, 150};
                    box.hoverFill = Color{255, 255, 255, 38};
                    box.pressedFill = Color{255, 255, 255, 64};
                    box.radius = 4.0f;
                    box.hoverText = Color{255, 255, 255, 255};
                    box.pressedText = Color{255, 255, 255, 222};
                    button->SetBoxDecoration(box);
                    button->SetCustomMinimumSize({0.0f, 48.0f});
                    // A long option (or one greyed out with its reason) takes
                    // two lines, smaller, and is cut with an ellipsis after.
                    button->SetMinFontSize(15);
                    button->SetMaxLines(2);
                    button->SetTextOverflow(TextOverflow::Ellipsis);
                }
            } else {
                button->SetText(p.choices[i]);
                button->SetOnActivated([this, i] {
                    Emit("choice.select", std::to_string(i));
                });
            }
            if (button) {
                // A greyed-out option says why after its text; focus and
                // clicks pass it by.
                const std::string reason = reasonAt(i);
                button->SetText(disabledAt(i) && !reason.empty() ? p.choices[i] + " — " + reason
                                                                  : p.choices[i]);
                button->SetEnabled(!disabledAt(i));
                if (const auto& box = button->GetBoxDecoration(); box) {
                    BoxDecoration decoration = *box;
                    decoration.disabledOpacity = 0.45f;
                    button->SetBoxDecoration(decoration);
                }
                button->SetVisibility(Visibility::Visible);
            }
        }
        for (std::size_t i = p.choices.size(); i < m_choices->Children().size(); ++i)
            if (auto* button = dynamic_cast<Button*>(m_choices->Children()[i].get()))
                button->SetVisibility(Visibility::Collapsed);
        m_presentedChoices = p.choices;
        m_presentedChoiceDisabled = p.choiceDisabled;
        m_choices->InvalidateLayout();
    }
    return Status::Ok();
}

// Letterbox with the stock HUD: the bars frame the picture like a film, so the
// message window does not sit half on a bar and half on the picture. It fades
// out and the line becomes a subtitle centred in the bottom bar (the band is
// at least 12% of the screen, two lines; a taller bar centres it), the
// speaker's name before the words in their colour. The quick menu goes with
// the window; keys and the right-click menu still work. Any HUD can follow
// the bars through stage.letterbox and stage.letterboxOn.
void GalgameUI::PresentCinema(const DialoguePresentation& p) {
    const bool on = p.letterbox > 0.001f;
    (void)m_viewModel.Write("stage.letterbox", Variant(static_cast<double>(p.letterbox)));
    (void)m_viewModel.Write("stage.letterboxOn", Variant(on));
    (void)m_viewModel.Write("stage.caption", Variant(p.caption));
    if (!m_cinemaBand || !m_cinemaLine) return;
    // Wholly a subtitle once the bars are half their usual 12% height.
    const float k = p.nvlMode ? 0.0f : std::clamp(p.letterbox / 0.06f, 0.0f, 1.0f);
    m_cinema = k;
    if (m_advPanel && !p.nvlMode) {
        m_advPanel->SetOpacity((1.0f - k) * std::clamp(p.windowOpacity, 0.0f, 1.0f));
        m_advPanel->SetVisibility(k >= 0.999f ? Visibility::Hidden : Visibility::Visible);
    }
    m_cinemaBand->SetVisibility(k > 0.0f ? Visibility::Visible : Visibility::Collapsed);
    m_cinemaBand->SetOpacity(k);
    if (k <= 0.0f) return;
    if (const auto& box = m_cinemaBand->GetBoxDecoration(); box && box->fill != p.letterboxColor) {
        BoxDecoration recoloured = *box;
        recoloured.fill = p.letterboxColor;
        m_cinemaBand->SetBoxDecoration(recoloured);
    }
    // Centred in a bar taller than the band.
    const float screen = m_context.Root() ? m_context.Root()->LayoutRect().h : static_cast<float>(m_context.Height());
    const float bar = p.letterbox * screen;
    // Not laid out yet on the frame it first shows: the stock band is 12%.
    const float band = m_cinemaBand->LayoutRect().h > 0.0f ? m_cinemaBand->LayoutRect().h : screen * 0.1194f;
    m_cinemaBand->SetTranslation({0.0f, -std::max(0.0f, bar - band) * 0.5f});
    std::string prefix;
    if (!p.speaker.empty()) {
        const Color name = p.speakerColor.value_or(Color{255, 255, 255, 178});
        char hex[8];
        std::snprintf(hex, sizeof hex, "%02X%02X%02X", name.r, name.g, name.b);
        prefix = "[color=#" + std::string(hex) + "]" + p.speaker + "[/color]　";
    }
    galgame::SetPresentationText(m_cinemaLine, prefix + p.text);
    const std::string full = prefix + (p.fullText.empty() ? p.text : p.fullText);
    if (auto* rich = dynamic_cast<RichTextLabel*>(m_cinemaLine)) rich->SetLayoutReferenceMarkup(full);
    const Rect bounds = m_cinemaLine->LayoutRect();
    const int requested = static_cast<int>(std::lround(m_cinemaBaseFont * std::clamp(p.textScale, .75f, 2.0f)));
    if (bounds.w > 0.0f && bounds.h > 0.0f)
        m_cinemaLine->SetFontSize(m_cinemaLine->FontSizeToFit(full, requested, bounds.w, bounds.h));
}

GalgameUI::CaptionArea GalgameUI::CaptionSafeArea() const {
    CaptionArea area{0.0f, m_context.Root() && m_context.Root()->LayoutRect().h > 0.0f
                               ? m_context.Root()->LayoutRect().h : static_cast<float>(m_context.Height())};
    if (m_screen != Screen::HUD || !m_context.Root()) return area;
    if (m_noticePanel && m_noticePanel->LayoutRect().w > 0.0f && m_noticePanel->LayoutRect().h > 0.0f)
        area.keepClear = m_noticePanel->LayoutRect();
    if (m_cinema > 0.0f && m_cinemaBand && m_cinemaBand->IsVisibleInTree()) {
        area.bottom = std::min(area.bottom, m_cinemaBand->LayoutRect().y + m_cinemaBand->Translation().y);
        return area;
    }
    const Control* window = m_advPanel ? m_advPanel : m_messageWindow;
    if (!window) window = m_dialogue;
    if (window && window->IsVisibleInTree() && window->Opacity() > 0.0f && window->LayoutRect().h > 0.0f)
        area.bottom = std::min(area.bottom, window->LayoutRect().y);
    return area;
}

void GalgameUI::PublishChapterTitle(const std::string& title) {
    if (m_publishedChapterTitle == title) return;
    m_publishedChapterTitle = title;
    (void)m_viewModel.Write("chapter.title", Variant(title));
}

Status GalgameUI::ShowBacklog(std::vector<BacklogEntryPresentation> entries,
                              std::vector<GalgameItem> stockItems) {
    VariantArray values;
    values.reserve(entries.size());
    for (const auto& entry : entries)
        values.emplace_back(VariantObject{
            {"key", Variant(static_cast<std::int64_t>(entry.sequence))},
            {"speaker", Variant(entry.speaker)},
            {"text", Variant(entry.text)},
            {"voice", Variant(entry.voice)},
            {"choice", Variant(entry.choice)},
        });
    if (const Status published = m_viewModel.Write("backlog.entries", Variant(std::move(values)));
        !published)
        return published;
    const Status installed = InstallTemplate(Screen::Backlog);
    if (!installed) return installed;
    auto* list = galgame::FindNamed<ListView>(m_context.Root(), "Entries");
    if (!list) return galgame::GalgameFailure("PXUI2805", "Backlog template requires a ListView named Entries");
    if (!list->HasSource()) {
        m_items = std::make_shared<ItemSource>(std::move(stockItems), *this);
        if (const Status bound = list->SetSource(m_items, [] {
                // A log reads from the left like the message it repeats.
                auto line = std::make_unique<Button>();
                line->SetHorizontalAlignment(HorizontalTextAlignment::Left);
                // A long line takes a second line, then shrinks, then ends in an ellipsis.
                line->SetMaxLines(2);
                line->SetMinFontSize(14);
                line->SetTextOverflow(TextOverflow::Ellipsis);
                return line;
            });
            !bound)
            return bound;
    } else {
        m_items.reset();
    }
    // A log opens on its newest line. Layout runs first so the clamp knows
    // the viewport height.
    (void)m_context.Update(Input{}, m_context.Width(), m_context.Height(), 0.0f);
    list->ScrollToEnd();
    return Status::Ok();
}

Status GalgameUI::ScrollBacklog(const int rows) {
    auto* list = m_screen == Screen::Backlog
        ? galgame::FindNamed<ListView>(m_context.Root(), "Entries") : nullptr;
    if (!list) return galgame::GalgameFailure("PXUI2805", "backlog.scroll needs the backlog's ListView named Entries");
    list->ScrollByRows(rows);
    return Status::Ok();
}

Status GalgameUI::ShowLicenses(std::vector<GalgameItem> lines) {
    const Status installed = InstallTemplate(Screen::Licenses);
    if (!installed) return installed;
    auto* list = galgame::FindNamed<ListView>(m_context.Root(), "Entries");
    if (!list) return galgame::GalgameFailure("PXUI2805", "Licenses template requires a ListView named Entries");
    if (list->HasSource()) {
        m_items.reset();
        return Status::Ok();
    }
    m_items = std::make_shared<ItemSource>(std::move(lines), *this);
    // Text reads from the left; each line takes focus, so arrow keys and a
    // gamepad's stick walk the text and the list follows them.
    // Reading size: 60% of the row (18 px in the stock screen's 30 px rows
    // at 720 lines, 27 px at 1080), as the rows scale with the canvas.
    const int size = std::max(14, static_cast<int>(std::lround(list->ItemExtent().y * 0.6)));
    return list->SetSource(m_items, [size] {
        auto line = std::make_unique<Button>();
        line->SetHorizontalAlignment(HorizontalTextAlignment::Left);
        // Running text, not a column of boxes: no fill or border, the
        // reading size of a document, a faint wash on the focused line.
        auto& style = line->StyleBinding();
        style.localOverrides["background.color"] = StyleValue::Literal(Variant(Color{0, 0, 0, 0}));
        style.localOverrides["border.width"] = StyleValue::Literal(Variant(0.0));
        style.localOverrides["padding"] = StyleValue::Literal(Variant(Vec2{8.0f, 0.0f}));
        style.localOverrideRevision += 1;
        line->SetFontSize(size);
        line->SetTextColor(Color{255, 255, 255, 214});
        return line;
    });
}

Status GalgameUI::ShowSaveLoad(bool saveMode, std::vector<GalgameItem> slots) {
    const Screen target = saveMode ? Screen::Save : Screen::Load;
    // Fresh slot data replaces a reveal still in progress (e.g. a page change).
    m_revealedSlots.reset();
    (void)SetSaveLoadConfirmation(SaveLoadPrompt::None);
    VariantArray slotValues;
    slotValues.reserve(slots.size());
    // The quick and auto tags in the player's language (stock text), for a
    // screen's own slot look: `item.groupLabel` as text, `item.isQuick` and
    // `item.isAuto` in conditions (a condition needs a boolean, not group).
    const auto tag = [this](const std::string_view group) -> std::string {
        if (group != "quick" && group != "auto") return {};
        if (auto text = m_viewModel.Read("stockText.save." + std::string(group)))
            if (const auto* value = text.Value().TryGet<std::string>()) return *value;
        return group == "quick" ? "QUICK" : "AUTO";
    };
    for (std::size_t index = 0; index < slots.size(); ++index) {
        const GalgameItem* item = &slots[index];
        std::int64_t slotNumber = 0;
        const auto* begin = item->argument.data();
        const auto* end = begin + item->argument.size();
        const auto [parsedEnd, error] = std::from_chars(begin, end, slotNumber);
        Variant key = error == std::errc{} && parsedEnd == end
            ? Variant(slotNumber) : Variant(item->argument);
        slotValues.emplace_back(VariantObject{
            {"key", std::move(key)},
            {"number", Variant(item->argument)},
            {"argument", Variant(item->argument)},
            {"image", Variant(item ? item->image : std::string{})},
            {"occupied", Variant(item && !item->title.empty())},
            {"title", Variant(item ? item->title : std::string{})},
            {"subtitle", Variant(item ? item->subtitle : std::string{})},
            {"comment", Variant(item->comment)},
            {"pending", Variant(item->pending)},
            {"enabled", Variant(item && !item->disabled)},
            {"date", Variant(item->date)},
            {"chapter", Variant(item->chapter)},
            {"line", Variant(item->line)},
            {"speaker", Variant(item->speaker)},
            {"group", Variant(item->group)},
            {"isQuick", Variant(item->group == "quick")},
            {"isAuto", Variant(item->group == "auto")},
            {"groupLabel", Variant(tag(item->group))},
        });
    }
    const Status populated = m_viewModel.Write("saveLoad.slots", Variant(std::move(slotValues)));
    if (!populated) return populated;
    const Status installed = InstallTemplate(target);
    if (!installed) return installed;
    auto* grid = galgame::FindNamed<GridView>(m_context.Root(), "Slots");
    if (!grid) return galgame::GalgameFailure("PXUI2806", "SaveLoad template requires a GridView named Slots");
    if (grid->HasSource()) {
        m_items.reset();
        return Status::Ok();
    }
    const auto stock = [this](const std::string_view key, std::string fallback) {
        if (auto text = m_viewModel.Read("stockText." + std::string(key)))
            if (const auto* value = text.Value().TryGet<std::string>(); value && !value->empty()) return *value;
        return fallback;
    };
    galgame::SlotCardText words{stock("save.empty", "—"), stock("save.quick", "QUICK"),
                                stock("save.auto", "AUTO"), false};
    if (auto mode = m_viewModel.Read("saveLoad.deleteMode"))
        if (const auto* on = mode.Value().TryGet<bool>()) words.deleting = *on;
    // An empty slot reads "#3  Empty" in the player's language.
    const std::string& empty = words.empty;
    for (auto& item : slots) {
        // A slot from a host that gives only a title and a subtitle (the
        // Preview's samples): its card shows them as chapter and date.
        if (!item.title.empty() && item.chapter.empty() && item.line.empty() && item.date.empty()) {
            item.chapter = item.title;
            item.date = item.subtitle;
            item.date.erase(0, item.date.find_first_not_of(' '));
        }
        std::string prefix = item.argument == "-1" ? "AUTO" : std::string{};
        for (std::size_t index = 0; index < 12 && prefix.empty(); ++index)
            if (item.argument == std::to_string(index))
                prefix = "#" + std::to_string(index + 1);
        if (!prefix.empty()) item.title = prefix + "  " + (item.title.empty() ? empty : item.title);
    }
    m_items = std::make_shared<ItemSource>(std::move(slots), *this);
    return grid->SetSource(m_items, [words] { return std::make_unique<galgame::SlotCard>(words); });
}

namespace galgame {
namespace {
Color Faded(Color color, const float opacity) {
    color.a = static_cast<std::uint8_t>(std::lround(static_cast<float>(color.a) * std::clamp(opacity, 0.0f, 1.0f)));
    return color;
}

// Whether the text is written in Han, kana or Hangul (its first letter).
bool EastAsian(const std::string_view text) {
    for (std::size_t at = 0; at < text.size();) {
        const auto lead = static_cast<unsigned char>(text[at]);
        if (lead < 0x80) {
            if (std::isalpha(lead)) return false;
            ++at;
            continue;
        }
        // Three-byte UTF-8 from U+1100: Hangul, CJK punctuation, kana, Han.
        return lead >= 0xE1 && lead <= 0xED;
    }
    return false;
}

}  // namespace

void SlotCard::SetSlot(const GalgameItem& item) {
    m_item = item;
    m_occupied = !item.chapter.empty() || !item.line.empty() || !item.date.empty() || !item.image.empty();
    // One line for its name ("#3  Chapter 1"); assistive technology reads
    // when it was saved and the line after it.
    SetText(item.title);
    SetAccessibilityLabel(item.title);
    std::string description = item.subtitle;
    description.erase(0, description.find_first_not_of(' '));
    if (!item.line.empty())
        description += (description.empty() ? "" : " ") +
                       (item.speaker.empty() ? item.line : item.speaker + " " + item.line);
    SetAccessibilityDescription(description);
}

const std::string& SlotCard::Fit(graphics::Renderer2D& renderer, const std::size_t which, const std::string& text,
                                 const std::string& font, const int size, const float width, const int lines) {
    Fitted& fitted = m_fitted[which];
    if (fitted.source == text && fitted.font == font && fitted.size == size &&
        fitted.width == width && fitted.lines == lines)
        return fitted.result;
    fitted = {text, font, size, width, lines, text};
    const int wrap = std::max(1, static_cast<int>(std::floor(width)));
    const float line = renderer.MeasureText("Ag中", font, size).y;
    const float allowed = line * static_cast<float>(lines) + line * 0.5f;
    const auto fits = [&](const std::string& candidate) {
        const Vec2 measured = renderer.MeasureText(candidate, font, size, lines > 1 ? wrap : 0);
        return measured.y <= allowed && (lines > 1 || measured.x <= width + 0.5f);
    };
    if (line <= 0.0f || fits(text)) return fitted.result;
    // Cut between grapheme clusters, so an emoji or an accented letter is
    // never split.
    const std::size_t cut = EllipsisCut(text, [&](const std::size_t end) {
        return fits(text.substr(0, end) + std::string(kTextEllipsis));
    });
    fitted.result = text.substr(0, cut) + std::string(kTextEllipsis);
    return fitted.result;
}

void SlotCard::DrawSelf(graphics::Renderer2D& renderer, const Theme& theme) {
    const auto& style = theme.Resolve(*this);
    const Rect area = LayoutRect();
    if (area.w <= 0.0f || area.h <= 0.0f) return;
    // Sizes are for a 376 x 100 slot of the 1280 x 720 design.
    const float s = std::max(0.5f, std::min(area.w / 376.0f, area.h / 100.0f));
    const auto u = [s](const float value) { return value * s; };
    const auto size = [s](const float value) { return std::max(10, static_cast<int>(std::lround(value * s))); };
    const bool enabled = Enabled();
    const bool lit = enabled && (Hovered() || Focused() || Pressed());
    const float opacity = enabled ? 1.0f : 0.42f;
    const bool deleting = m_text.deleting && m_occupied && enabled;
    const Color danger{229, 72, 77, 255};
    const Color gold{232, 194, 122, 255};

    // The card: a quiet glass panel that brightens under the pointer and
    // darkens a touch more while held.
    const float radius = u(4.0f);
    const Color fill = !enabled ? Color{255, 255, 255, 8}
        : Pressed() ? Color{255, 255, 255, 40}
        : lit ? Color{255, 255, 255, 26} : Color{255, 255, 255, 12};
    renderer.DrawRoundedRect(area, radius, fill);
    Color edge = m_item.pending ? gold
        : deleting && lit ? danger
        : lit ? Color{255, 255, 255, 96} : Color{255, 255, 255, 30};
    renderer.DrawRoundedBorder(area, std::max(1.0f, u(m_item.pending ? 1.5f : 1.0f)), radius, Faded(edge, opacity));
    // Keyboard and gamepad focus: a ring just outside the card.
    if (Focused() && enabled) {
        const float gap = std::max(2.0f, u(3.0f));
        const Rect ring{area.x - gap, area.y - gap, area.w + gap * 2.0f, area.h + gap * 2.0f};
        renderer.DrawRoundedBorder(ring, std::max(1.5f, u(2.0f)), radius + gap,
                                   deleting ? danger : Color{255, 255, 255, 220});
    }

    renderer.PushClip(area);
    const float pad = u(8.0f);
    float thumbH = area.h - pad * 2.0f;
    float thumbW = thumbH * 16.0f / 9.0f;
    if (thumbW > area.w * 0.42f) {
        thumbW = area.w * 0.42f;
        thumbH = thumbW * 9.0f / 16.0f;
    }
    const Rect thumb{area.x + pad, area.y + (area.h - thumbH) * 0.5f, thumbW, thumbH};
    const std::string bold = text::StyledFontPath(style.font, true, false);
    const std::string& regular = style.font;
    const std::string number = [this] {
        int slot = 0;
        const auto parsed = std::from_chars(m_item.argument.data(), m_item.argument.data() + m_item.argument.size(), slot);
        if (parsed.ec != std::errc{} || slot < 0) return std::string{};
        char buffer[16];
        std::snprintf(buffer, sizeof buffer, "%02d", slot + 1);
        return std::string(buffer);
    }();
    if (!m_occupied) {
        // An empty slot: a faint outlined frame where the picture goes.
        renderer.DrawRoundedRect(thumb, u(2.0f), Faded({255, 255, 255, 8}, opacity));
        renderer.DrawRoundedBorder(thumb, 1.0f, u(2.0f), Faded({255, 255, 255, lit ? std::uint8_t{70} : std::uint8_t{34}}, opacity));
        renderer.DrawTextInRect(m_text.empty, thumb, bold, size(12.0f), Faded({255, 255, 255, 110}, opacity),
                                graphics::HorizontalAlignment::Center, graphics::VerticalAlignment::Center, false);
    } else if (!m_item.image.empty()) {
        renderer.DrawRect(thumb, {0, 0, 0, 255});
        renderer.DrawImage(m_item.image, thumb,
                           static_cast<std::uint8_t>(std::lround((lit ? 255.0f : 215.0f) * opacity)));
    } else {
        // A save from before pictures were kept: a dark plate with its number.
        renderer.DrawRoundedRectGradient(thumb, u(2.0f), Faded({44, 46, 58, 255}, opacity),
                                         Faded({22, 23, 30, 255}, opacity));
        renderer.DrawTextInRect(number.empty() ? std::string("—") : number, thumb, bold, size(26.0f),
                                Faded({255, 255, 255, 56}, opacity), graphics::HorizontalAlignment::Center,
                                graphics::VerticalAlignment::Center, false);
    }

    // The words beside the picture.
    const float left = thumb.x + thumb.w + u(14.0f);
    const float width = std::max(0.0f, area.x + area.w - u(12.0f) - left);
    float y = area.y + u(9.0f);
    const int metaSize = size(13.0f);
    const float metaLine = renderer.MeasureText("Ag中", bold, metaSize).y;
    // The slot's name: its number, or a tag for the quick save and the autosave.
    const std::string& tag = m_item.group == "auto" ? m_text.autoSave
                             : m_item.group == "quick" ? m_text.quick : std::string{};
    float metaRight = left;
    if (!tag.empty()) {
        const Vec2 tagSize = renderer.MeasureText(tag, bold, size(11.5f));
        const Rect pill{left, y + (metaLine - tagSize.y - u(2.0f)) * 0.5f, tagSize.x + u(12.0f), tagSize.y + u(2.0f)};
        renderer.DrawRoundedRect(pill, pill.h * 0.5f, Faded({255, 255, 255, 225}, opacity));
        renderer.DrawTextInRect(tag, pill, bold, size(11.5f), Faded({14, 14, 18, 255}, opacity),
                                graphics::HorizontalAlignment::Center, graphics::VerticalAlignment::Center, false);
        metaRight = pill.x + pill.w;
    } else if (!number.empty()) {
        const std::string label = "No." + number;
        renderer.DrawTextInRect(label, {left, y, width, metaLine}, bold, metaSize,
                                Faded(deleting && lit ? danger : Color{255, 255, 255, 150}, opacity),
                                graphics::HorizontalAlignment::Left, graphics::VerticalAlignment::Center, false);
        metaRight = left + renderer.MeasureText(label, bold, metaSize).x;
    }
    if (m_occupied && !m_item.date.empty()) {
        const float dateLeft = metaRight + u(8.0f);
        renderer.DrawTextInRect(m_item.date, {dateLeft, y, std::max(0.0f, left + width - dateLeft), metaLine}, regular,
                                metaSize, Faded({255, 255, 255, 150}, opacity), graphics::HorizontalAlignment::Right,
                                graphics::VerticalAlignment::Center, false);
    }
    y += metaLine + u(4.0f);
    if (m_occupied) {
        const int chapterSize = size(16.0f);
        const float chapterLine = renderer.MeasureText("Ag中", bold, chapterSize).y;
        if (!m_item.chapter.empty()) {
            renderer.DrawText(Fit(renderer, 0, m_item.chapter, bold, chapterSize, width, 1), left, y, bold,
                              chapterSize, Faded(style.text, opacity));
            y += chapterLine + u(3.0f);
        }
        std::string said = m_item.line;
        if (!m_item.speaker.empty() && !said.empty()) {
            const bool eastAsian = EastAsian(m_item.speaker);
            said = eastAsian && EastAsian(said) ? m_item.speaker + "「" + said + "」"
                 : m_item.speaker + (eastAsian ? "：" : ": ") + said;
        }
        if (said.empty() && !m_item.comment.empty()) said = m_item.comment;
        const int lineSize = size(14.0f);
        const float lineHeight = renderer.MeasureText("Ag中", regular, lineSize).y;
        const float bottom = area.y + area.h - u(7.0f);
        const int lines = lineHeight > 0.0f
            ? std::clamp(static_cast<int>((bottom - y) / lineHeight), 0, 3) : 0;
        if (lines > 0 && !said.empty() && width > 0.0f)
            renderer.DrawText(Fit(renderer, 1, said, regular, lineSize, width, lines), left, y, regular, lineSize,
                              Faded({255, 255, 255, 178}, opacity), 255,
                              lines > 1 ? std::max(1, static_cast<int>(std::floor(width))) : 0);
    }
    renderer.PopClip();
}

}  // namespace galgame

void GalgameUI::RevealSaveSlot(const std::string_view argument) {
    const auto current = m_viewModel.Read("saveLoad.slots");
    if (!current) return;
    const auto* slots = current.Value().AsArray();
    if (!slots) return;
    // Arrays and objects are shared: rebuild the changed slot, so the kept
    // original still says occupied.
    VariantArray hidden = *slots;
    bool found = false;
    for (auto& slot : hidden) {
        const auto* fields = slot.AsObject();
        if (!fields) continue;
        const auto key = fields->find("argument");
        const auto* text = key == fields->end() ? nullptr : key->second.TryGet<std::string>();
        if (!text || *text != argument) continue;
        VariantObject changed = *fields;
        changed["occupied"] = Variant(false);
        slot = Variant(std::move(changed));
        found = true;
    }
    if (!found) return;
    m_revealedSlots = current.Value();
    // Two UI updates: one applies the hidden state, the next restores it.
    m_revealFrames = 2;
    (void)m_viewModel.Write("saveLoad.slots", Variant(std::move(hidden)));
}

bool GalgameUI::SupportsSaveLoadConfirmation() const {
    return (m_screen == Screen::Save || m_screen == Screen::Load) &&
           galgame::FindNamed<Control>(m_context.Root(), "SaveLoadConfirm") != nullptr;
}

bool GalgameUI::SupportsStockSlotConfirmation() const {
    return (m_screen == Screen::Save || m_screen == Screen::Load) &&
           galgame::FindNamed<Control>(m_context.Root(), "SlotConfirm") != nullptr &&
           galgame::FindNamed<Control>(m_context.Root(), "SaveLoadConfirm") == nullptr;
}

Status GalgameUI::SetSaveLoadConfirmation(const SaveLoadPrompt prompt) {
    for (const auto& [name, enabled] : {
             std::pair{"visible", prompt != SaveLoadPrompt::None},
             std::pair{"save", prompt == SaveLoadPrompt::Save},
             std::pair{"load", prompt == SaveLoadPrompt::Load},
             std::pair{"overwrite", prompt == SaveLoadPrompt::Overwrite},
             std::pair{"delete", prompt == SaveLoadPrompt::Delete}}) {
        const Status written = m_viewModel.Write(
            std::string("saveLoad.confirm.") + name, Variant(enabled));
        if (!written) return written;
    }
    // The stock panel: keyboard and gamepad start on its safe answer, and
    // go back to the slots once it is answered.
    if (m_screen == Screen::Save || m_screen == Screen::Load)
        if (auto* router = m_context.InputRouting()) {
            auto* panel = galgame::FindNamed<Control>(m_context.Root(), "SlotConfirm");
            if (panel && prompt != SaveLoadPrompt::None) {
                if (auto* cancel = galgame::FindNamed<Control>(panel, "SlotConfirmCancel"))
                    router->SetFocus(cancel);
            } else if (panel) {
                for (const scene::Node* at = router->Focused(); at; at = at->Parent())
                    if (at == panel) {
                        router->SetFocus(nullptr);
                        break;
                    }
            }
        }
    return Status::Ok();
}

bool GalgameUI::SupportsTitleConfirmation() const {
    return galgame::FindNamed<Control>(m_context.Root(), "TitleConfirm") != nullptr;
}

Status GalgameUI::SetTitleConfirmation(const bool visible) {
    return m_viewModel.Write("title.confirm.visible", Variant(visible));
}

bool GalgameUI::SupportsSystemConfirmation() const {
    return galgame::FindNamed<Control>(m_context.Root(), "SystemConfirm") != nullptr;
}

Status GalgameUI::SetSystemConfirmation(const SystemPrompt prompt) {
    for (const auto& [name, enabled] : {
             std::pair{"visible", prompt != SystemPrompt::None},
             std::pair{"reset", prompt == SystemPrompt::Reset},
             std::pair{"exit", prompt == SystemPrompt::Exit}}) {
        const Status written = m_viewModel.Write(
            std::string("system.confirm.") + name, Variant(enabled));
        if (!written) return written;
    }
    return Status::Ok();
}

Status GalgameUI::ShowGallery(std::vector<GalgameItem> entries) {
    VariantArray authoredItems;
    authoredItems.reserve(entries.size());
    for (const auto& entry : entries) {
        authoredItems.emplace_back(VariantObject{
            {"key", Variant(entry.key)},
            {"title", Variant(entry.title)},
            {"image", Variant(entry.image)},
            {"enabled", Variant(!entry.disabled)},
            {"locked", Variant(entry.disabled)},
        });
    }
    if (const Status populated = m_viewModel.Write("gallery.items", Variant(std::move(authoredItems)));
        !populated) return populated;
    const Status installed = InstallTemplate(Screen::Gallery);
    if (!installed) return installed;
    auto* grid = galgame::FindNamed<GridView>(m_context.Root(), "Items");
    if (!grid) return galgame::GalgameFailure("PXUI2807", "Gallery template requires a GridView named Items");
    // ApplyDocument installs authored itemSource grids before returning. A
    // pre-existing source is authoritative here; replacing it with the stock
    // galgame::CardButton source discards the authored CG cell subtree.
    if (grid->HasSource()) {
        m_items.reset();
        return Status::Ok();
    }
    m_items = std::make_shared<ItemSource>(std::move(entries), *this);
    return grid->SetSource(m_items, [] { return std::make_unique<galgame::CardButton>(); });
}

Status GalgameUI::ShowSettings(const SettingsPresentation& s) {
    (void)m_viewModel.Write("settings.fullscreen", Variant(s.fullscreen));
    (void)m_viewModel.Write("settings.windowed", Variant(!s.fullscreen));
    (void)m_viewModel.Write("settings.skipReadOnly", Variant(s.skipReadOnly));
    (void)m_viewModel.Write("settings.skipAll", Variant(!s.skipReadOnly));
    (void)m_viewModel.Write("settings.duckOn", Variant(s.duckBgmOnVoice));
    (void)m_viewModel.Write("settings.duckOff", Variant(!s.duckBgmOnVoice));
    (void)m_viewModel.Write("settings.voiceCarryOn", Variant(s.continueVoiceOnAdvance));
    (void)m_viewModel.Write("settings.voiceCarryOff", Variant(!s.continueVoiceOnAdvance));
    const auto percent = [](double value, double maximum) {
        return std::to_string(static_cast<int>(value*100.0/maximum+0.5));
    };
    // A muted bus keeps its level; its number reads "mute" until unmuted.
    (void)m_viewModel.Write("settings.masterValue", Variant(s.masterMuted ? "mute" : percent(s.master, 128)));
    (void)m_viewModel.Write("settings.bgmValue", Variant(s.bgmMuted ? "mute" : percent(s.bgm, 128)));
    (void)m_viewModel.Write("settings.seValue", Variant(s.seMuted ? "mute" : percent(s.se, 128)));
    (void)m_viewModel.Write("settings.voiceValue", Variant(s.voiceMuted ? "mute" : percent(s.voice, 128)));
    (void)m_viewModel.Write("settings.textSpeedValue", Variant(percent(s.textSpeedMs, 120)));
    const Status installed = InstallTemplate(Screen::Settings);
    if (!installed) return installed;
    // The authored track represents the percentage printed beside it. Keep
    // pointer movement at one-percent steps and convert only at the host edge.
    // label: the UI data the number beside the slider shows; shown: what one
    // step of the track is worth there (text size: 2%).
    auto slider = [this](const char* name, double value, double maximum,
                         const char* command, const char* label = nullptr, double shown = 1.0) {
        if (auto* control = galgame::FindNamed<Slider>(m_context.Root(), name)) {
            control->SetRange(0, 100, 1);
            control->SetValue(std::round(value * 100.0 / maximum));
            control->SetOnChanged([this, command, label, maximum, shown](double changed) {
                if (label)
                    (void)m_viewModel.Write(label, Variant(std::to_string(
                        static_cast<int>(std::round(changed * shown)))));
                Emit(command, std::to_string(static_cast<int>(std::round(
                    changed * maximum / 100.0))));
            });
        }
    };
    slider("Master", s.master, 128, "set.master.value", "settings.masterValue");
    slider("BGM", s.bgm, 128, "set.bgm.value", "settings.bgmValue");
    slider("SE", s.se, 128, "set.se.value", "settings.seValue");
    slider("Voice", s.voice, 128, "set.voice.value", "settings.voiceValue");
    slider("TextSpeed", s.textSpeedMs, 120, "set.speed.value", "settings.textSpeedValue");
    for (const auto& [name, muted] : std::initializer_list<std::pair<const char*, bool>>{
             {"MuteMasterLabel", s.masterMuted}, {"MuteBGMLabel", s.bgmMuted},
             {"MuteSELabel", s.seMuted}, {"MuteVoiceLabel", s.voiceMuted}})
        if (auto* label = galgame::FindNamed<Label>(m_context.Root(), name))
            label->SetText(muted ? "☑MUTE" : "□MUTE");
    const auto configureProfiles = [this, &s](auto&& self, Control* root) -> void {
        if (!root) return;
        constexpr std::string_view prefix = "VoiceProfile_";
        if (root->Name().starts_with(prefix)) {
            if (auto* control = dynamic_cast<Slider*>(root)) {
                const std::string id(root->Name().substr(prefix.size()));
                const auto stored = s.voiceProfiles.find(id);
                const int value = stored == s.voiceProfiles.end() ? 128 : stored->second;
                const int percent = static_cast<int>(std::round(value * 100.0 / 128.0));
                control->SetRange(0, 100, 1);
                const bool muted = s.voiceProfileMuted.contains(id) && s.voiceProfileMuted.at(id);
                control->SetValue(percent);
                if (auto* label = galgame::FindNamed<Label>(m_context.Root(), "VoiceProfileValue_" + id))
                    label->SetText(muted ? "mute" : std::to_string(percent));
                if (auto* label = galgame::FindNamed<Label>(m_context.Root(), "VoiceProfileMute_" + id + "Label"))
                    label->SetText(muted ? "☑MUTE" : "□MUTE");
                control->SetOnChanged([this, id](double changed) {
                    const int percent = static_cast<int>(std::round(changed));
                    if (auto* label = galgame::FindNamed<Label>(m_context.Root(), "VoiceProfileValue_" + id))
                        label->SetText(std::to_string(percent));
                    Emit("set.voiceProfile.value", id + ":" +
                        std::to_string(static_cast<int>(std::round(changed * 128.0 / 100.0))));
                });
            }
        }
        for (const auto& child : root->Children())
            if (auto* control = dynamic_cast<Control*>(child.get())) self(self, control);
    };
    configureProfiles(configureProfiles, m_context.Root());
    if (auto* skip = galgame::FindNamed<CheckBox>(m_context.Root(), "SkipRead")) {
        skip->SetChecked(s.skipReadOnly);
        skip->SetOnToggled([this](bool value) { Emit("set.skipread.value", value ? "true" : "false"); });
    }
    if (auto* full = galgame::FindNamed<CheckBox>(m_context.Root(), "Fullscreen")) {
        full->SetChecked(s.fullscreen);
        full->SetOnToggled([this](bool value) { Emit("set.fullscreen.value", value ? "true" : "false"); });
    }
    (void)m_viewModel.Write("settings.textScaleValue",
                            Variant(std::to_string(static_cast<int>(std::round(s.textScale * 100.0)))));
    slider("TextScale", s.textScale * 100.0, 200, "set.textscale.value", "settings.textScaleValue", 2.0);
    if (auto* value = galgame::FindNamed<CheckBox>(m_context.Root(), "HighContrast")) {
        value->SetChecked(s.highContrast);
        value->SetOnToggled(
            [this](bool changed) { Emit("set.highcontrast.value", changed ? "true" : "false"); });
    }
    if (auto* value = galgame::FindNamed<CheckBox>(m_context.Root(), "ReducedMotion")) {
        value->SetChecked(s.reducedMotion);
        value->SetOnToggled(
            [this](bool changed) { Emit("set.reducedmotion.value", changed ? "true" : "false"); });
    }
    if (auto* value = galgame::FindNamed<CheckBox>(m_context.Root(), "TimedChoices")) {
        value->SetChecked(s.timedChoices);
        value->SetOnToggled(
            [this](bool changed) { Emit("set.timedchoices.value", changed ? "true" : "false"); });
    }
    (void)m_viewModel.Write("settings.timedChoices", Variant(s.timedChoices));
    if (auto* value = galgame::FindNamed<CheckBox>(m_context.Root(), "SelfVoicing")) {
        value->SetChecked(s.selfVoicing);
        value->SetOnToggled(
            [this](bool changed) { Emit("set.selfvoicing.value", changed ? "true" : "false"); });
    }
    if (auto* value = galgame::FindNamed<OptionButton>(m_context.Root(), "Language")) {
        // The list shows each language by its own name (日本語, English), and
        // chooses by its tag.
        std::vector<std::string> shown;
        for (std::size_t index = 0; index < s.languages.size(); ++index)
            shown.push_back(index < s.languageNames.size() && !s.languageNames[index].empty()
                                ? s.languageNames[index] : s.languages[index]);
        value->SetOptions(std::move(shown));
        const auto selected = std::find(s.languages.begin(), s.languages.end(), s.language);
        value->SetSelected(selected == s.languages.end()
                               ? 0
                               : static_cast<int>(std::distance(s.languages.begin(), selected)));
        value->SetOnActivated([this, value, tags = s.languages]() {
            if (value->Selected() >= 0 && static_cast<std::size_t>(value->Selected()) < tags.size())
                Emit("set.language.value", tags[static_cast<std::size_t>(value->Selected())]);
        });
    }
    return Status::Ok();
}


}  // namespace px::ui
