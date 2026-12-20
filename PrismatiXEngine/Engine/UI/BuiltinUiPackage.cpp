#include "Engine/UI/BuiltinUiPackage.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>
#include <string>
#include <tuple>
#include <utility>

namespace px::ui {
namespace {

// Screens are designed on a 1280x720 canvas and scaled to the project's
// logical resolution when they are installed.
constexpr float kDesignWidth = 1280.0f;
constexpr float kDesignHeight = 720.0f;

// Minimal and monochrome: translucent black over the game, white text at a
// few opacities, text-only buttons and one hairline under each heading.
// Nothing competes with the game's own art.
constexpr char kTitleBackground[] = "#0C0C0EFF";
constexpr char kOverlay[] = "#000000D9";
// Notices and tags on the HUD.
constexpr char kWindowBottom[] = "#000000CC";
constexpr char kText[] = "#FFFFFFEB";
constexpr char kMuted[] = "#FFFFFF99";
// Muted text on the message window (the quick menu, the mode line).
constexpr char kHudMuted[] = "#FFFFFFB8";
constexpr char kFaint[] = "#FFFFFF66";
constexpr char kLine[] = "#FFFFFF24";
constexpr char kHover[] = "#FFFFFF14";
// Held down: a denser wash, the words a touch softer, as a pressed key.
constexpr char kPressed[] = "#FFFFFF29";
constexpr char kPressedText[] = "#FFFFFFD9";
constexpr char kFocus[] = "#FFFFFFCC";

// Stable node ids: 7<screen>000000-0000-4000-8000-<serial>.
std::string Id(const int screen, const int serial) {
    char buffer[40];
    std::snprintf(buffer, sizeof buffer, "7%d000000-0000-4000-8000-%012x", screen, serial);
    return buffer;
}

sdk::UiLayout Layout(const float x, const float y, const float width,
                     const float height, const bool fill = false) {
    sdk::UiLayout layout;
    layout.mode = sdk::UiLayoutMode::Free;
    layout.x = x;
    layout.y = y;
    layout.width = width;
    layout.height = height;
    layout.anchorRight = fill ? 1.0f : 0.0f;
    layout.anchorBottom = fill ? 1.0f : 0.0f;
    layout.alignment = fill ? "fill" : "start";
    layout.sizeRule = fill ? "fill" : "fixed";
    return layout;
}

// Builds one screen. Order values increase in authoring order, so later
// nodes draw over earlier siblings.
class Screen {
public:
    Screen(const int screen, std::string documentId, std::string name)
        : m_screen(screen), m_documentId(std::move(documentId)), m_name(std::move(name)) {}

    sdk::UiNode& Node(std::optional<std::string> parent, const sdk::UiNodeKind kind,
                      std::string runtimeType, std::string name,
                      const sdk::UiLayout& layout, std::string role = "group",
                      std::string label = {}) {
        sdk::UiNode node;
        node.id = Id(m_screen, ++m_serial);
        node.parentId = std::move(parent);
        node.order = static_cast<std::uint32_t>(m_serial);
        node.kind = kind;
        if (!runtimeType.empty()) node.runtimeType = std::move(runtimeType);
        node.name = std::move(name);
        node.layout = layout;
        node.accessibilityRole = std::move(role);
        node.accessibilityLabel = std::move(label);
        node.accessibilityFocusOrder = m_serial;
        m_nodes.push_back(std::move(node));
        return m_nodes.back();
    }

    // A UI slot (UiSlots.h): an empty row or column named "slot:<place>"
    // that the controls extensions and the project add for it go into.
    sdk::UiNode& Slot(const std::string& parent, const std::string& place, const sdk::UiLayout& layout,
                      const bool row, const bool alignEnd) {
        auto& node = Node(parent, sdk::UiNodeKind::Group, row ? "HBoxContainer" : "VBoxContainer",
                          "slot:" + place, layout, "group", {});
        node.runtimeProperties.emplace("separation", row ? 2.0 : 8.0);
        if (alignEnd) node.runtimeProperties.emplace("contentAlignment", std::string("End"));
        return node;
    }

    // A flat fill: a scrim, a band or a hairline.
    sdk::UiNode& Box(std::optional<std::string> parent, std::string name,
                     const sdk::UiLayout& layout, const char* color) {
        auto& node = Node(std::move(parent), sdk::UiNodeKind::Group, {}, std::move(name), layout);
        node.appearance.backgroundColor = color;
        return node;
    }

    sdk::UiNode& Label(const std::string& parent, std::string type, std::string name,
                       const sdk::UiLayout& layout, std::string text,
                       const std::int64_t fontSize, const char* color = kText,
                       std::string role = "text") {
        auto& node = Node(parent, sdk::UiNodeKind::Label, std::move(type), std::move(name),
                          layout, std::move(role), text);
        node.text = std::move(text);
        node.appearance.textColor = color;
        node.runtimeProperties.emplace("fontSize", fontSize);
        // Every stock label fits its box in any language; the dialogue and
        // the NVL page (rich text) are fitted by the HUD itself.
        const std::string& named = node.name;
        if (node.runtimeType == "Label" && named != "WaitGlyph" && named != "CaptionAnnouncer")
            Fit(node, ShrunkSize(fontSize));
        return node;
    }

    // Text too long for its box shrinks to `minimum`, then ends in an
    // ellipsis; `lines` caps its lines (0: as many as the box holds).
    static sdk::UiNode& Fit(sdk::UiNode& node, const std::int64_t minimum, const std::int64_t lines = 0) {
        node.runtimeProperties.insert_or_assign("minFontSize", minimum);
        node.runtimeProperties.insert_or_assign("textOverflow", std::string("ellipsis"));
        if (lines > 0) node.runtimeProperties.insert_or_assign("maxLines", lines);
        return node;
    }

    // How far stock text shrinks before it is cut: to 70%, never under 10 px.
    static std::int64_t ShrunkSize(const std::int64_t size) {
        return std::max<std::int64_t>(10, (size * 7 + 5) / 10);
    }

    // A text-only button: muted at rest, white on a faint wash when hovered.
    sdk::UiNode& TextButton(const std::string& parent, std::string name,
                            const sdk::UiLayout& layout, std::string text,
                            std::string action, const std::int64_t fontSize,
                            const bool alignLeft = false, const char* color = kMuted) {
        auto& node = Node(parent, sdk::UiNodeKind::Button, {}, std::move(name), layout,
                          "button", text);
        node.text = std::move(text);
        node.onClick = sdk::UiAction{.id = std::move(action)};
        node.appearance.backgroundColor = "#00000000";
        node.appearance.hoverBackgroundColor = kHover;
        node.appearance.textColor = color;
        node.appearance.hoverTextColor = "#FFFFFFFF";
        node.appearance.pressedBackgroundColor = kPressed;
        node.appearance.pressedTextColor = kPressedText;
        node.appearance.focusColor = kFocus;
        node.appearance.cornerRadius = 3.0f;
        node.runtimeProperties.emplace("focusMode", std::string("All"));
        node.runtimeProperties.emplace("fontSize", fontSize);
        // Buttons, names and headings in the font's bold; reading text in its regular.
        node.runtimeProperties.emplace("fontPath", std::string("|b"));
        if (alignLeft) node.runtimeProperties.emplace("horizontalAlignment", std::string("Left"));
        // A caption too long in a language shrinks, on one line, then is cut.
        Fit(node, ShrunkSize(fontSize), 1);
        return node;
    }

    // Translucent black over whatever the game shows.
    std::string Overlay(std::string name, std::string role, std::string label) {
        auto& root = Box(std::nullopt, std::move(name),
                         Layout(0, 0, kDesignWidth, kDesignHeight, true), kOverlay);
        root.accessibilityRole = std::move(role);
        root.accessibilityLabel = std::move(label);
        return root.id;
    }

    // The screen title and a hairline across the page.
    void Heading(const std::string& parent, std::string text, const std::string_view key) {
        auto& heading = Label(parent, "Label", "ScreenHeading", Layout(64, 40, 800, 40), std::move(text), 26,
                              kText, "heading");
        heading.runtimeProperties.emplace("fontPath", std::string("|b"));
        Localized(heading, key);
        Box(parent, "HeadingRule", Layout(64, 92, 1152, 1), kLine);
    }

    // The label shows the stock text `key` in the player's language.
    static sdk::UiNode& Localized(sdk::UiNode& node, const std::string_view key) {
        node.bindings.emplace("text", sdk::UiPropertyBinding{"stockText." + std::string(key), {}});
        // Assistive technology reads the shown, localized words.
        node.accessibilityLabel.clear();
        return node;
    }

    sdk::UiDocument Finish() {
        sdk::UiDocument document;
        document.id = m_documentId;
        document.revision = 1;
        document.name = m_name;
        document.width = static_cast<int>(kDesignWidth);
        document.height = static_cast<int>(kDesignHeight);
        document.rootId = m_nodes.front().id;
        document.nodes = std::move(m_nodes);
        document.theme = {
            {"dialogue.background", "Dialogue background", kWindowBottom},
            {"focus.color", "Focus color", kFocus}};
        return document;
    }

private:
    int m_screen;
    int m_serial = 0;
    std::string m_documentId;
    std::string m_name;
    std::vector<sdk::UiNode> m_nodes;
};

sdk::UiDocument Title() {
    Screen screen(1, "70000000-0000-4000-8000-000000000001", "PrismatiX Builtin Title");
    auto& root = screen.Box(std::nullopt, "TitleRoot",
                            Layout(0, 0, kDesignWidth, kDesignHeight, true), kTitleBackground);
    root.accessibilityRole = "window";
    root.accessibilityLabel = "Game title";
    const std::string id = root.id;
    auto& gameTitle = screen.Label(id, "Label", "GameTitle", Layout(96, 236, 1000, 70), "PrismatiX", 48, kText,
                                   "heading");
    gameTitle.runtimeProperties.emplace("fontPath", std::string("|b"));
    Screen::Fit(gameTitle, 28, 1);
    const std::pair<const char*, const char*> entries[]{
        {"title.start", "game.start"}, {"title.continue", "game.continue"},
        {"title.load", "load.open"}, {"title.gallery", "gallery.open"},
        {"title.settings", "settings.open"}, {"title.quit", "app.quit"}};
    const char* names[]{"Start", "Continue", "Load", "Gallery", "Settings", "Quit"};
    // The licences the game ships, quietly at the bottom right, as players
    // of commercial games find them.
    Screen::Localized(screen.TextButton(id, "Licenses", Layout(1056, 668, 200, 32), "Licenses",
                                        "licenses.open", 15, false, kMuted),
                      "licenses.title")
        .runtimeProperties.insert_or_assign("horizontalAlignment", std::string("Right"));
    for (std::size_t index = 0; index < std::size(entries); ++index)
        Screen::Localized(screen.TextButton(id, names[index],
                                            Layout(88, 336.0f + static_cast<float>(index) * 44.0f, 220, 36),
                                            names[index], entries[index].second, 18, true),
                          entries[index].first);
    screen.Label(id, "Label", "Credit", Layout(96, 676, 400, 20), "Made with PrismatiX", 12,
                 kFaint);
    // After a crash, once: an offer to save a report for the developer
    // (system.crashReport; logs.export saves it, logs.dismiss hides it).
    auto& crash = screen.Box(id, "CrashReport", Layout(736, 500, 480, 132), "#000000B3");
    crash.accessibilityRole = "alert";
    crash.appearance.cornerRadius = 4.0f;
    crash.bindings.emplace("visible", sdk::UiPropertyBinding{"system.crashReport", {}});
    const std::string offer = crash.id;
    auto& message = Screen::Localized(screen.Label(offer, "Label", "CrashMessage", Layout(20, 16, 440, 56),
                                                   "The game closed unexpectedly last time.", 15),
                                      "crash.message");
    message.runtimeProperties.emplace("wrap", true);
    Screen::Localized(screen.TextButton(offer, "CrashSave", Layout(12, 86, 200, 32), "Save report", "logs.export",
                                        15, true, kText),
                      "crash.save");
    Screen::Localized(screen.TextButton(offer, "CrashDismiss", Layout(224, 86, 140, 32), "Not now",
                                        "logs.dismiss", 15, true),
                      "crash.dismiss");
    // Last, so the nodes above keep their ids: the title.menu slot, under Quit.
    screen.Slot(id, "menu", Layout(88, 600, 220, 72), false, false);
    return screen.Finish();
}

sdk::UiDocument Hud() {
    Screen screen(2, "70000000-0000-4000-8000-000000000002", "PrismatiX Builtin HUD");
    const std::string root = screen.Node(std::nullopt, sdk::UiNodeKind::Group, "Container",
                                         "HUDRoot", Layout(0, 0, kDesignWidth, kDesignHeight, true),
                                         "window", "Game HUD").id;
    // Full-screen page for [nvl].
    const std::string nvl = screen.Box(root, "NVLPanel",
                                       Layout(0, 0, kDesignWidth, kDesignHeight), "#000000B3").id;
    auto& nvlText = screen.Label(nvl, "RichTextLabel", "NVLText",
                                 Layout(176, 72, 928, 576), "", 22, kText, "log");
    nvlText.runtimeProperties.emplace("wrap", true);
    nvlText.runtimeProperties.emplace("lineHeight", 1.5);
    // The message window: a dark band across the bottom that fades in from
    // the picture above it (WindowFade, WindowBody: drawn first, below).
    // The fade is long, so it reads as the picture darkening rather than a
    // box, and deep under the words: behind the dialogue a white sprite or
    // sky keeps at most a sixth of its brightness (an eighth by the last
    // line), so its shapes stay quiet under the text. Measured with WCAG 2
    // contrast against a white picture behind it (the worst case, colours
    // blended in sRGB): dialogue 11.7:1 on its first line and more below,
    // names 5.2:1 where the plate is brightest and quick menu 6.2:1 (the
    // middle of their row), click-wait mark 10:1. A soft shadow under the
    // name and the line keeps their edges against what is left of the
    // picture.
    auto& window = screen.Box(root, "ADVPanel", Layout(0, 474, 1280, 246), "#00000000");
    window.accessibilityLabel = "Dialogue panel";
    const std::string adv = window.id;
    // The speaker's name on its row, the line below it in reading size:
    // 24 px on the 720 design (36 px at 1080) with 1.5 line height for CJK
    // and Latin alike; three lines fit before the line is fitted smaller.
    auto& speaker = screen.Label(adv, "Label", "Speaker", Layout(164, 70, 420, 36), "", 21, kText, "heading");
    speaker.runtimeProperties.emplace("fontPath", std::string("|b"));
    speaker.runtimeProperties.emplace("verticalAlignment", std::string("Center"));
    auto& dialogue = screen.Label(adv, "RichTextLabel", "Dialogue",
                                  Layout(164, 114, 952, 118), "", 24);
    dialogue.runtimeProperties.emplace("wrap", true);
    dialogue.runtimeProperties.emplace("lineHeight", 1.5);
    for (sdk::UiNode* text : {&speaker, &dialogue}) {
        text->runtimeProperties.emplace("textShadowColor", sdk::UiValue{sdk::UiColorValue{"#000000A6"}});
        text->runtimeProperties.emplace("textShadowOffsetX", 0.0);
        text->runtimeProperties.emplace("textShadowOffsetY", 1.0);
        text->runtimeProperties.emplace("textShadowBlur", 2.0);
    }
    // Click-wait mark, shown once the line is complete, right after its last
    // glyph (GalgameUI moves it there and lets it bob gently).
    auto& glyph = screen.Label(adv, "Label", "WaitGlyph", Layout(1120, 200, 18, 18), "▼", 13,
                               "#FFFFFFD9", "status");
    glyph.visible = false;
    glyph.bindings.emplace("visible", sdk::UiPropertyBinding{"dialogue.waiting", {}});
    glyph.runtimeProperties.emplace("showTransitionSeconds", 0.3);
    glyph.runtimeProperties.emplace("showOffsetY", -4.0);
    // Quick menu on the name's row at the right, in the player's language
    // (stock text hud.*): 14 px bold at 78% white, white on a wash when
    // hovered, a ring when focused, deeper when pressed. Auto and Skip show
    // a bar beneath them while they are on.
    const std::tuple<const char*, const char*, const char*> actions[]{
        {"Auto", "mode.auto", "hud.auto"}, {"Skip", "mode.skip", "hud.skip"},
        {"Log", "backlog.open", "hud.log"}, {"Q.Save", "save.quick", "hud.quickSave"},
        {"Q.Load", "load.quick", "hud.quickLoad"}, {"Save", "save.open", "hud.save"},
        {"Load", "load.open", "hud.load"}, {"Config", "settings.open", "hud.config"},
        {"Hide", "hud.hide", "hud.hide"}};
    constexpr float quickPitch = 72.0f;
    const float firstX = 1280.0f - 24.0f - static_cast<float>(std::size(actions)) * quickPitch;
    for (std::size_t index = 0; index < std::size(actions); ++index) {
        const auto& [text, action, key] = actions[index];
        const float x = firstX + static_cast<float>(index) * quickPitch;
        Screen::Localized(
            screen.TextButton(adv, "Quick" + std::to_string(index), Layout(x, 72, quickPitch - 2, 32), text,
                              action, 14, false, "#FFFFFFC7"),
            key);
        if (index < 2) {
            // On: a short bar under the word.
            auto& on = screen.Box(adv, std::string(index == 0 ? "AutoOn" : "SkipOn"),
                                  Layout(x + 23, 104, quickPitch - 48, 2), kText);
            on.visible = false;
            on.bindings.emplace("visible", sdk::UiPropertyBinding{index == 0 ? "hud.auto" : "hud.skip", {}});
        }
    }
    // While letterbox bars are up the window gives way to a subtitle band in
    // the bottom bar (GalgameUI::PresentCinema): the line centred, at most two
    // lines at reading size, the speaker's name before it.
    auto& band = screen.Box(root, "CinemaBand", Layout(0, 634, 1280, 86), "#000000FF");
    // A plain Control: its fill is a panel GalgameUI recolours to the bars.
    band.runtimeType = "Control";
    band.visible = false;
    band.accessibilityLabel = "Subtitles";
    auto& cinemaLine = screen.Label(band.id, "RichTextLabel", "CinemaLine", Layout(176, 8, 928, 70), "", 22);
    cinemaLine.runtimeProperties.emplace("wrap", true);
    cinemaLine.runtimeProperties.emplace("horizontalAlignment", std::string("Center"));
    cinemaLine.runtimeProperties.emplace("verticalAlignment", std::string("Center"));
    // A Stage caption ([caption]) for screen readers: read, never drawn.
    auto& announcer = screen.Label(root, "Label", "CaptionAnnouncer", Layout(0, 0, 1280, 1), "", 12,
                                   "#00000000", "status");
    announcer.bindings.emplace("text", sdk::UiPropertyBinding{"stage.caption", {}});
    auto& choices = screen.Node(root, sdk::UiNodeKind::VBox, "VBoxContainer", "Choices",
                                Layout(340, 180, 600, 300), "listbox", "Choices");
    choices.runtimeProperties.emplace("separation", std::int64_t{10});
    // A timed choice's countdown: a thin bar just above the options that
    // empties as the time runs out.
    // A bar 10 px high on a dark track with a light rim, readable over any
    // background, its white fill shrinking toward the left.
    auto& timer = screen.Node(root, sdk::UiNodeKind::Control, "ProgressBar", "ChoiceTimer",
                              Layout(340, 156, 600, 10), "progressbar", "Time left");
    timer.visible = false;
    timer.appearance.backgroundColor = "#000000B3";
    timer.appearance.borderColor = "#FFFFFF59";
    timer.appearance.borderWidth = 1.0f;
    timer.appearance.cornerRadius = 5.0f;
    timer.appearance.focusColor = std::string("#FFFFFFF2");
    timer.bindings.emplace("visible", sdk::UiPropertyBinding{"dialogue.choiceTimed", {}});
    timer.bindings.emplace("value", sdk::UiPropertyBinding{"dialogue.choiceTimePercent", {}});
    auto& mode = screen.Label(root, "Label", "ModeState", Layout(1040, 20, 216, 20), "", 12, kHudMuted);
    mode.runtimeProperties.emplace("horizontalAlignment", std::string("Right"));
    // Player notices (a refused web link, a save that resumes earlier) and a
    // new chapter's or song's title: a plate in the name plate's style (a
    // dark wash, even under the words and fading out to the right after
    // them, NoticeTail, with a bright edge at its left, NoticeEdge; both
    // below) that slides in at the top left for a few seconds
    // (GalgameUI::ShowNotice finds these names).
    auto& notice = screen.Node(root, sdk::UiNodeKind::Group, "EdgeRevealContainer", "NoticePanel",
                               Layout(40, 28, 560, 40), "status", "Notice");
    notice.runtimeProperties.emplace("edge", std::string("Left"));
    notice.runtimeProperties.emplace("revealTrigger", std::string("Manual"));
    notice.runtimeProperties.emplace("revealDistance", 28.0);
    notice.runtimeProperties.emplace("fadeWithReveal", true);
    auto& pill = screen.Box(notice.id, "NoticePill", Layout(0, 0, 360, 40), "#000000BD");
    const std::string pillId = pill.id;
    const std::string noticeId = notice.id;
    for (const char* name : {"ChapterNotice", "MusicNotice"}) {
        auto& label = screen.Label(noticeId, "Label", name, Layout(22, 9, 520, 22), "", 16, kText, "status");
        label.runtimeProperties.emplace("horizontalAlignment", std::string("Left"));
        label.runtimeProperties.emplace("letterSpacing", 1.0);
        if (std::string_view(name) == "ChapterNotice") label.runtimeProperties.emplace("fontPath", std::string("|b"));
        label.runtimeProperties.emplace("textShadowColor", sdk::UiValue{sdk::UiColorValue{"#00000099"}});
        label.runtimeProperties.emplace("textShadowOffsetY", 1.0);
        label.runtimeProperties.emplace("textShadowBlur", 2.0);
    }
    // Story [input]: the game dims and a card rises with the prompt, a text
    // field holding the default (selected, so typing replaces it), Cancel
    // (the default, as Escape) and OK (as Enter). The Player needs only the
    // field's name and the input.visible / input.prompt data.
    auto& input = screen.Box(root, "TextInputPanel", Layout(0, 0, kDesignWidth, kDesignHeight),
                             "#00000099");
    input.visible = false;
    input.bindings.emplace("visible", sdk::UiPropertyBinding{"input.visible", {}});
    input.accessibilityRole = "dialog";
    input.accessibilityLabel = "Text input";
    input.runtimeProperties.emplace("showTransitionSeconds", 0.2);
    input.runtimeProperties.emplace("modalCapture", true);
    auto& card = screen.Box(input.id, "TextInputCard", Layout(380, 248, 520, 216), "#121216F5");
    card.appearance.cornerRadius = 10.0f;
    card.appearance.borderWidth = 1.0f;
    card.appearance.borderColor = kLine;
    card.appearance.shadowColor = "#000000B3";
    card.appearance.shadowBlur = 48.0f;
    card.appearance.shadowOffsetY = 16.0f;
    card.runtimeProperties.emplace("showTransitionSeconds", 0.32);
    card.runtimeProperties.emplace("showOffsetY", 12.0);
    card.runtimeProperties.emplace("showScale", 0.97);
    card.runtimeProperties.emplace("showTransitionEase", std::string("cubic"));
    const std::string cardId = card.id;
    auto& prompt = screen.Label(cardId, "Label", "TextInputPrompt",
                                Layout(32, 28, 456, 30), "", 19);
    prompt.bindings.emplace("text", sdk::UiPropertyBinding{"input.prompt", {}});
    auto& field = screen.Node(cardId, sdk::UiNodeKind::Control, "LineEdit", "TextInput",
                              Layout(32, 74, 456, 52), "textbox", "Text");
    field.appearance.backgroundColor = "#FFFFFF0D";
    field.appearance.cornerRadius = 6.0f;
    field.appearance.borderWidth = 1.0f;
    field.appearance.borderColor = "#FFFFFF2E";
    field.appearance.textColor = kText;
    field.appearance.focusColor = "#FFFFFFB3";
    field.runtimeProperties.emplace("fontSize", std::int64_t{22});
    Screen::Localized(screen.TextButton(cardId, "TextInputCancel", Layout(268, 150, 104, 40), "Cancel",
                                        "input.cancel", 16),
                      "input.cancel");
    auto& accept = Screen::Localized(screen.TextButton(cardId, "TextInputAccept", Layout(384, 150, 104, 40),
                                                       "OK", "input.accept", 16, false, "#0C0C0EFF"),
                                     "input.ok");
    accept.appearance.backgroundColor = "#FFFFFFE6";
    accept.appearance.hoverBackgroundColor = "#FFFFFFFF";
    accept.appearance.hoverTextColor = "#000000FF";
    accept.appearance.focusColor = "#FFFFFF80";
    accept.appearance.cornerRadius = 6.0f;
    // Last, so the nodes above keep their ids (saves hold them).
    // A quick save or load answers in a small dark tag just above the quick
    // menu that was clicked, rising a few pixels as it fades in and leaving
    // after a moment, in the player's language (stock text hud.quickSaved
    // and others; GalgameUI::ShowSaveNotice finds these names).
    auto& saveNotice = screen.Node(root, sdk::UiNodeKind::Group, "EdgeRevealContainer", "SaveNotice",
                                   Layout(1056, 492, 200, 32), "status", "Save notice");
    saveNotice.runtimeProperties.emplace("edge", std::string("Bottom"));
    saveNotice.runtimeProperties.emplace("revealTrigger", std::string("Manual"));
    saveNotice.runtimeProperties.emplace("revealDistance", 8.0);
    saveNotice.runtimeProperties.emplace("fadeWithReveal", true);
    const std::string saveNoticeId = saveNotice.id;
    auto& tag = screen.Box(saveNoticeId, "SaveNoticeTag", Layout(0, 0, 200, 32), kWindowBottom);
    tag.appearance.cornerRadius = 4.0f;
    tag.appearance.borderWidth = 1.0f;
    tag.appearance.borderColor = kLine;
    const std::string tagId = tag.id;
    auto& saveText = screen.Label(tagId, "Label", "SaveNoticeText", Layout(12, 6, 176, 20), "", 15, kText,
                                  "status");
    saveText.runtimeProperties.emplace("horizontalAlignment", std::string("Center"));
    saveText.runtimeProperties.emplace("fontPath", std::string("|b"));
    // The message window's backdrop and the name plate, added last so every
    // node above keeps its id; their sibling order (1 to 4, below the
    // Speaker's) draws them under the words.
    auto& fade = screen.Box(adv, "WindowFade", Layout(0, 0, 1280, 100), "#00000000");
    fade.appearance.gradientColor = "#020408D1";
    fade.order = 1;
    auto& body = screen.Box(adv, "WindowBody", Layout(0, 100, 1280, 146), "#020408D1");
    body.appearance.gradientColor = "#020408EB";
    body.order = 2;
    // The name plate: a wash that fades out to the right, a bright edge at
    // its left; both only while someone speaks.
    auto& plate = screen.Box(adv, "NamePlate", Layout(148, 70, 340, 36), "#FFFFFF26");
    plate.appearance.gradientColor = "#FFFFFF00";
    plate.appearance.gradientHorizontal = true;
    plate.order = 3;
    plate.visible = false;
    plate.bindings.emplace("visible", sdk::UiPropertyBinding{"dialogue.hasSpeaker", {}});
    auto& edge = screen.Box(adv, "NameEdge", Layout(148, 74, 3, 28), "#FFFFFFD9");
    edge.order = 4;
    edge.visible = false;
    edge.bindings.emplace("visible", sdk::UiPropertyBinding{"dialogue.hasSpeaker", {}});
    // The notice plate's fading tail and bright left edge, under its words.
    // Children of the plate, so they draw with it, before the words.
    auto& tail = screen.Box(pillId, "NoticeTail", Layout(360, 0, 200, 40), "#000000BD");
    tail.appearance.gradientColor = "#00000000";
    tail.appearance.gradientHorizontal = true;
    screen.Box(pillId, "NoticeEdge", Layout(0, 6, 3, 28), "#FFFFFFD9");
    // Last, so the nodes above keep their ids: the slots. hud.quick-menu is
    // the quick menu's row, growing to the left of its first word up to the
    // name plate (which ends at x 488): room for one quick-menu word;
    // hud.corner the top right of the screen, for a control that stays.
    screen.Slot(adv, "quick-menu", Layout(1280.0f - 24.0f - 9.0f * 72.0f - 118.0f, 72, 116, 32), true, true);
    screen.Slot(root, "corner", Layout(896, 16, 360, 40), true, true);
    return screen.Finish();
}

sdk::UiDocument Collection(const int screenNumber, const std::string& documentId,
                           std::string name, const std::string_view heading,
                           std::string runtimeType, std::string listName,
                           const float columns, const sdk::UiVec2Value extent,
                           const sdk::UiVec2Value gap) {
    Screen screen(screenNumber, documentId, "PrismatiX Builtin " + name);
    const std::string root = screen.Overlay(name + "Root", "dialog", name);
    screen.Heading(root, name, heading);
    const auto kind = runtimeType == "ListView" ? sdk::UiNodeKind::Control
                                                : sdk::UiNodeKind::Grid;
    auto& list = screen.Node(root, kind, std::move(runtimeType), std::move(listName),
                             Layout(64, 116, 1152, 528), "list", name + " entries");
    if (list.runtimeType != "ListView")
        list.runtimeProperties.emplace("columns", static_cast<double>(columns));
    list.runtimeProperties.emplace("itemExtent", extent);
    list.runtimeProperties.emplace("gap", gap);
    Screen::Localized(screen.TextButton(root, "Close", Layout(1136, 662, 80, 34), "Back", "overlay.close", 16),
                      "back");
    return screen.Finish();
}

// The Save and Load screens: the title, the page tabs when the game has
// more than one page, three columns of slot cards (GalgameUI's SlotCard draws
// each from the slot's data), Delete and Back along the bottom, and the panel
// that asks before a save is written over or deleted.
sdk::UiDocument SaveLoad(const bool save, const int pages) {
    const int number = save ? 4 : 8;
    const std::string name = save ? "Save" : "Load";
    Screen screen(number, save ? "70000000-0000-4000-8000-000000000004" : "70000000-0000-4000-8000-000000000008",
                  "PrismatiX Builtin " + name);
    auto& page = screen.Box(std::nullopt, name + "Root", Layout(0, 0, kDesignWidth, kDesignHeight, true),
                            "#06060AE6");
    page.appearance.gradientColor = "#0A0A10F7";
    page.accessibilityRole = "dialog";
    page.accessibilityLabel = name;
    const std::string root = page.id;
    auto& heading = screen.Label(root, "Label", "ScreenHeading", Layout(64, 34, 640, 44), name, 30, kText,
                                 "heading");
    heading.runtimeProperties.emplace("fontPath", std::string("|b"));
    Screen::Localized(heading, save ? "save.title" : "load.title");
    screen.Box(root, "HeadingRule", Layout(64, 90, 1152, 1), kLine);
    // The slots and Back keep the places (and node ids) the screen had
    // before it gained tabs, Delete and its question.
    auto& list = screen.Node(root, sdk::UiNodeKind::Grid, "GridView", "Slots", Layout(64, 108, 1152, 540), "list",
                             name + " entries");
    list.runtimeProperties.emplace("columns", 3.0);
    list.runtimeProperties.emplace("itemExtent", sdk::UiVec2Value{376, 100});
    list.runtimeProperties.emplace("gap", sdk::UiVec2Value{12, 10});
    Screen::Localized(screen.TextButton(root, "Close", Layout(1136, 662, 80, 34), "Back", "overlay.close", 16),
                      "back");
    // Page tabs, right-aligned on the title's line: the current page wears a
    // bar beneath its number (saveLoad.page<N>). Past ten pages, arrows and
    // "3 / 24" (saveLoad.pageText) instead.
    if (pages > 1 && pages <= 10) {
        constexpr float pitch = 44.0f;
        const float first = 1216.0f - static_cast<float>(pages) * pitch + 4.0f;
        for (int index = 1; index <= pages; ++index) {
            const float x = first + static_cast<float>(index - 1) * pitch;
            auto& tab = screen.TextButton(root, "Page" + std::to_string(index), Layout(x, 40, pitch - 4, 36),
                                          std::to_string(index), "saveLoad.page", 17);
            tab.onClick->arguments.emplace("argument", std::to_string(index));
            tab.accessibilityRole = "tab";
            auto& bar = screen.Box(root, "Page" + std::to_string(index) + "On", Layout(x + 10, 76, pitch - 24, 2), kText);
            bar.visible = false;
            bar.bindings.emplace("visible", sdk::UiPropertyBinding{"saveLoad.page" + std::to_string(index), {}});
        }
    } else if (pages > 10) {
        screen.TextButton(root, "PagePrevious", Layout(1040, 40, 40, 36), "‹", "saveLoad.page", 20)
            .onClick->arguments.emplace("argument", std::string("previous"));
        auto& where = screen.Label(root, "Label", "PageText", Layout(1084, 40, 88, 36), "", 17, kText, "status");
        where.runtimeProperties.emplace("horizontalAlignment", std::string("Center"));
        where.runtimeProperties.emplace("verticalAlignment", std::string("Center"));
        where.bindings.emplace("text", sdk::UiPropertyBinding{"saveLoad.pageText", {}});
        screen.TextButton(root, "PageNext", Layout(1176, 40, 40, 36), "›", "saveLoad.page", 20)
            .onClick->arguments.emplace("argument", std::string("next"));
    }
    // Delete mode: the button's words turn red with a bar beneath, and a
    // hint says what to do; picking a save then asks before deleting it.
    Screen::Localized(screen.TextButton(root, "DeleteMode", Layout(64, 662, 80, 34), "Delete",
                                        "saveLoad.deleteMode", 16),
                      "save.delete");
    auto& deleteOn = screen.Box(root, "DeleteModeOn", Layout(88, 694, 32, 2), "#E5484DFF");
    deleteOn.visible = false;
    deleteOn.bindings.emplace("visible", sdk::UiPropertyBinding{"saveLoad.deleteMode", {}});
    auto& hint = Screen::Localized(screen.Label(root, "Label", "DeleteHint", Layout(160, 662, 700, 34),
                                                "Choose a save to delete", 15, "#FF8A8EFF", "status"),
                                   "save.deleteHint");
    hint.runtimeProperties.emplace("verticalAlignment", std::string("Center"));
    hint.visible = false;
    hint.bindings.emplace("visible", sdk::UiPropertyBinding{"saveLoad.deleteMode", {}});
    // The question, over the slots: Cancel first (where focus lands), then
    // the answer that does it, white for writing over and red for deleting.
    auto& ask = screen.Box(root, "SlotConfirm", Layout(0, 0, kDesignWidth, kDesignHeight), "#000000A6");
    ask.visible = false;
    ask.bindings.emplace("visible", sdk::UiPropertyBinding{"saveLoad.confirm.visible", {}});
    ask.accessibilityRole = "dialog";
    ask.accessibilityLabel = "Confirm";
    ask.runtimeProperties.emplace("showTransitionSeconds", 0.15);
    ask.runtimeProperties.emplace("modalCapture", true);
    auto& card = screen.Box(ask.id, "SlotConfirmCard", Layout(400, 276, 480, 168), "#15151BF7");
    card.appearance.cornerRadius = 10.0f;
    card.appearance.borderWidth = 1.0f;
    card.appearance.borderColor = kLine;
    card.appearance.shadowColor = "#000000B3";
    card.appearance.shadowBlur = 48.0f;
    card.appearance.shadowOffsetY = 16.0f;
    card.runtimeProperties.emplace("showTransitionSeconds", 0.2);
    card.runtimeProperties.emplace("showOffsetY", 8.0);
    card.runtimeProperties.emplace("showScale", 0.98);
    card.runtimeProperties.emplace("showTransitionEase", std::string("cubic"));
    const std::string cardId = card.id;
    for (const auto& [control, key, when, words] :
         {std::tuple{"SlotConfirmOverwrite", "save.overwriteAsk", "saveLoad.confirm.overwrite", "Save over this save?"},
          std::tuple{"SlotConfirmDeleteAsk", "save.deleteAsk", "saveLoad.confirm.delete",
                     "Delete this save? This cannot be undone."}}) {
        auto& question = Screen::Localized(
            screen.Label(cardId, "RichTextLabel", control, Layout(32, 28, 416, 60), words, 19, kText, "text"), key);
        question.runtimeProperties.emplace("wrap", true);
        Screen::Fit(question, 14);
        question.visible = false;
        question.bindings.emplace("visible", sdk::UiPropertyBinding{when, {}});
    }
    Screen::Localized(screen.TextButton(cardId, "SlotConfirmCancel", Layout(212, 104, 116, 40), "Cancel",
                                        "saveLoad.confirm.cancel", 16),
                      "input.cancel");
    auto& overwrite = Screen::Localized(
        screen.TextButton(cardId, "SlotConfirmAccept", Layout(340, 104, 116, 40), "Save over",
                          "saveLoad.confirm.accept", 16, false, "#0C0C0EFF"),
        "save.overwrite");
    overwrite.appearance.backgroundColor = "#FFFFFFE6";
    overwrite.appearance.hoverBackgroundColor = "#FFFFFFFF";
    overwrite.appearance.hoverTextColor = "#000000FF";
    overwrite.appearance.pressedBackgroundColor = "#FFFFFFB3";
    overwrite.appearance.pressedTextColor = "#000000FF";
    overwrite.appearance.focusColor = "#FFFFFF80";
    overwrite.appearance.cornerRadius = 6.0f;
    overwrite.visible = false;
    overwrite.bindings.emplace("visible", sdk::UiPropertyBinding{"saveLoad.confirm.overwrite", {}});
    auto& erase = Screen::Localized(
        screen.TextButton(cardId, "SlotConfirmDelete", Layout(340, 104, 116, 40), "Delete",
                          "saveLoad.confirm.accept", 16, false, "#FFFFFFFF"),
        "save.delete");
    erase.appearance.backgroundColor = "#D93F45FF";
    erase.appearance.hoverBackgroundColor = "#E5484DFF";
    erase.appearance.hoverTextColor = "#FFFFFFFF";
    erase.appearance.pressedBackgroundColor = "#B8353AFF";
    erase.appearance.pressedTextColor = "#FFFFFFE6";
    erase.appearance.focusColor = "#FFFFFFCC";
    erase.appearance.cornerRadius = 6.0f;
    erase.visible = false;
    erase.bindings.emplace("visible", sdk::UiPropertyBinding{"saveLoad.confirm.delete", {}});
    return screen.Finish();
}

sdk::UiDocument Settings() {
    Screen screen(6, "70000000-0000-4000-8000-000000000006", "PrismatiX Builtin Settings");
    const std::string root = screen.Overlay("SettingsRoot", "dialog", "Settings");
    screen.Heading(root, "Settings", "settings.title");
    Screen::Localized(screen.Label(root, "Label", "SoundHeading", Layout(64, 116, 400, 24), "Sound and text", 15,
                                   kMuted),
                      "settings.soundText");
    // Each slider shows its value at its right end (text size in percent).
    const std::tuple<const char*, const char*, const char*> sliders[]{
        {"BGM", "settings.bgm", "settings.bgmValue"}, {"SE", "settings.se", "settings.seValue"},
        {"Voice", "settings.voice", "settings.voiceValue"},
        {"TextSpeed", "settings.textSpeed", "settings.textSpeedValue"},
        {"TextScale", "settings.textScale", "settings.textScaleValue"}};
    for (std::size_t index = 0; index < std::size(sliders); ++index) {
        const auto& [name, key, value] = sliders[index];
        const float y = 152.0f + static_cast<float>(index) * 56.0f;
        Screen::Localized(screen.Label(root, "Label", std::string(name) + "Label",
                                       Layout(64, y, 150, 32), name, 17, kText),
                          key);
        screen.Node(root, sdk::UiNodeKind::Control, "Slider", name,
                    Layout(220, y, 364, 32), "slider", name);
        auto& number = screen.Label(root, "Label", std::string(name) + "Value", Layout(592, y, 56, 32), "", 17,
                                    kText, "status");
        number.runtimeProperties.emplace("horizontalAlignment", std::string("Right"));
        number.bindings.emplace("text", sdk::UiPropertyBinding{value, {}});
    }
    Screen::Localized(screen.Label(root, "Label", "DisplayHeading", Layout(720, 116, 400, 24),
                                   "Display and accessibility", 15, kMuted),
                      "settings.display");
    Screen::Localized(screen.Label(root, "Label", "LanguageLabel", Layout(720, 152, 180, 32), "Language", 17,
                                   kText),
                      "settings.language");
    auto& language = screen.Node(root, sdk::UiNodeKind::Control, "OptionButton", "Language",
                                 Layout(908, 148, 308, 40), "combobox", "Language");
    language.runtimeProperties.emplace("fontSize", std::int64_t{17});
    const std::pair<const char*, const char*> checks[]{
        {"SkipRead", "settings.skipRead"}, {"Fullscreen", "settings.fullscreen"},
        {"HighContrast", "settings.highContrast"}, {"ReducedMotion", "settings.reducedMotion"},
        {"SelfVoicing", "settings.selfVoicing"}, {"TimedChoices", "settings.timedChoices"}};
    for (std::size_t index = 0; index < std::size(checks); ++index) {
        // The box at the left, its words after it, as a settings page reads.
        auto& check = screen.Node(root, sdk::UiNodeKind::Button, "CheckBox", checks[index].first,
                                  Layout(716, 208.0f + static_cast<float>(index) * 52.0f, 500, 42),
                                  "checkbox", checks[index].first);
        check.text = checks[index].first;
        check.appearance.focusColor = kFocus;
        check.runtimeProperties.emplace("fontSize", std::int64_t{17});
        check.runtimeProperties.emplace("focusMode", std::string("All"));
        check.runtimeProperties.emplace("horizontalAlignment", std::string("Left"));
        Screen::Localized(check, checks[index].second);
    }
    // The licences the game ships, from where players look for them.
    Screen::Localized(screen.TextButton(root, "Licenses", Layout(56, 662, 240, 34), "Licenses",
                                        "licenses.open", 16, true),
                      "licenses.title");
    // Recent logs (and a crash report) in a file the player can send.
    Screen::Localized(screen.TextButton(root, "ExportLogs", Layout(308, 662, 240, 34), "Export logs",
                                        "logs.export", 16, true),
                      "logs.export");
    auto& saved = screen.Label(root, "Label", "LogsSaved", Layout(64, 620, 1060, 30), {}, 13, kMuted, "status");
    saved.bindings.emplace("text", sdk::UiPropertyBinding{"logs.message", {}});
    saved.bindings.emplace("visible", sdk::UiPropertyBinding{"logs.exported", {}});
    Screen::Localized(screen.TextButton(root, "Close", Layout(1136, 662, 80, 34), "Done", "overlay.close", 16),
                      "settings.done");
    // Last, so the nodes above keep their ids: the settings.extra slot,
    // under the sliders.
    screen.Slot(root, "extra", Layout(64, 432, 584, 176), false, false);
    return screen.Finish();
}

sdk::UiDocument Video() {
    Screen screen(7, "70000000-0000-4000-8000-000000000007", "PrismatiX Builtin Video");
    const std::string root = screen.Node(std::nullopt, sdk::UiNodeKind::Group, "Container",
                                         "VideoRoot", Layout(0, 0, kDesignWidth, kDesignHeight, true),
                                         "window", "Video overlay").id;
    screen.Label(root, "Label", "SkipHint", Layout(960, 660, 280, 40), "", 16, kMuted);
    return screen.Finish();
}

void ScaleDocument(sdk::UiDocument& document, const int width, const int height) {
    const float sx = static_cast<float>(width) / kDesignWidth;
    const float sy = static_cast<float>(height) / kDesignHeight;
    const float sf = std::min(sx, sy);
    document.width = width;
    document.height = height;
    for (auto& node : document.nodes) {
        node.layout.x *= sx;
        node.layout.y *= sy;
        node.layout.width *= sx;
        node.layout.height *= sy;
        auto& box = node.appearance;
        box.cornerRadius *= sf;
        box.borderWidth = box.borderWidth > 0.0f ? std::max(1.0f, box.borderWidth * sf) : 0.0f;
        box.shadowBlur *= sf;
        box.shadowOffsetX *= sf;
        box.shadowOffsetY *= sf;
        for (auto& [name, value] : node.runtimeProperties) {
            if (name == "fontSize" || name == "separation") {
                if (auto* integer = std::get_if<std::int64_t>(&value))
                    *integer = std::max<std::int64_t>(
                        1, std::llround(static_cast<double>(*integer) * sf));
            } else if (name == "letterSpacing" || name == "showOffsetY" || name == "revealDistance" ||
                       name == "textShadowOffsetX" || name == "textShadowOffsetY" || name == "textShadowBlur") {
                if (auto* number = std::get_if<double>(&value)) *number *= sf;
            } else if (name == "itemExtent" || name == "gap") {
                if (auto* vector = std::get_if<sdk::UiVec2Value>(&value)) {
                    vector->x *= sx;
                    vector->y *= sy;
                }
            }
        }
    }
}

}  // namespace

std::vector<BuiltinUiEntry> CreateBuiltinUiPackage(const int width, const int height, const int savePages) {
    std::vector<BuiltinUiEntry> entries{
        {"title", Title()},
        {"hud", Hud()},
        {"backlog", Collection(3, "70000000-0000-4000-8000-000000000003", "Backlog", "backlog.title",
                               "ListView", "Entries", 1, {1152, 56}, {0, 4})},
        {"save", SaveLoad(true, savePages)},
        {"load", SaveLoad(false, savePages)},
        {"gallery", Collection(5, "70000000-0000-4000-8000-000000000005", "Gallery", "gallery.title",
                               "GridView", "Items", 4, {279, 160}, {12, 12})},
        {"settings", Settings()},
        {"video", Video()},
        // The game's Notices/: one line per row, read top to bottom.
        {"licenses", Collection(9, "70000000-0000-4000-8000-000000000009", "Licenses", "licenses.title",
                                "ListView", "Entries", 1, {1152, 30}, {0, 0})},
    };
    if (width > 0 && height > 0 &&
        (width != static_cast<int>(kDesignWidth) || height != static_cast<int>(kDesignHeight)))
        for (auto& entry : entries) ScaleDocument(entry.document, width, height);
    return entries;
}

}  // namespace px::ui
