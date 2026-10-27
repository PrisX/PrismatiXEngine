#include "Applications/Player/PlayerAppInternal.h"

#include "Applications/Player/PlayerControls.h"

#include "Engine/UI/Widgets.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

namespace px::player {

void PlayerApp::SetStoryAuto(std::optional<StoryAuto> value) {
    m_storyAuto = std::move(value);
    m_autoMode = m_storyAuto.has_value();
    if (m_storyAuto) m_skipMode = false;
    m_autoTimerStart = 0;
    if (m_session)
        m_session->VM().SetDefaultTextSpeed(m_storyAuto && m_storyAuto->textSpeedMs >= 0
                                                ? m_storyAuto->textSpeedMs
                                                : m_settings.textSpeedMs);
}

Status PlayerApp::DefineDialogData() {
    if (const Status defined = m_ui.DefineUiData("dialog.visible", Variant(false)); !defined)
        return defined;
    if (const Status defined = m_ui.DefineUiData("dialog.skipNext", Variant(false)); !defined)
        return defined;
    for (const std::string& kind : m_dialogKinds)
        if (const Status defined = m_ui.DefineUiData(
                "dialog.kind." + kind, Variant(false)); !defined)
            return defined;
    return Status::Ok();
}

void PlayerApp::PublishDialog() {
    for (const std::string& kind : m_dialogKinds)
        (void)m_ui.UpdateUiData("dialog.kind." + kind,
                                Variant(m_dialog && m_dialog->kind == kind));
    (void)m_ui.UpdateUiData("dialog.skipNext", Variant(m_dialogSkipNext));
    (void)m_ui.UpdateUiData("dialog.visible", Variant(m_dialog.has_value()));
}

// Whether `operation` would show the authored dialog: the project lists it
// and the mounted route has a ConfirmDialog to ask with.
bool PlayerApp::AsksBefore(const std::string_view operation) const {
    return m_confirmations.contains(operation) && m_ui.HasControlNamed("ConfirmDialog");
}

// Runs `accept` now when the project does not ask before `operation`, the
// player chose not to be asked again or the mounted route has no dialog to
// ask with; otherwise shows the dialog and runs it on "yes".
void PlayerApp::RequestConfirm(const std::string_view operation, std::function<void()> accept) {
    if (m_dialog) return;
    const auto confirm = m_confirmations.find(operation);
    if (!AsksBefore(operation) ||
        (!confirm->second.dontAskOption.empty() &&
         OptionValue(confirm->second.dontAskOption) != 0)) {
        accept();
        return;
    }
    m_dialog = PendingDialog{confirm->second.kind, confirm->second.dontAskOption,
                             std::move(accept)};
    m_dialogSkipNext = false;
    PublishDialog();
    // Land the cursor on the yes button when the player asked for it.
    if (m_dialogCursorWarp)
        if (const auto* yes = FindUiControlNamed<ui::Control>(m_ui.Root(), "DialogYes")) {
            const auto area = yes->LayoutRect();
            if (area.w > 0.0f && area.h > 0.0f)
                WarpCursorTo(area.x + area.w / 2.0f, area.y + area.h / 2.0f);
        }
}

int PlayerApp::OptionValue(const std::string_view name) const {
    const auto spec = m_optionSpecs.find(name);
    if (spec == m_optionSpecs.end()) return 0;
    const auto stored = m_settings.options.find(name);
    return stored == m_settings.options.end()
        ? spec->second.def : std::clamp(stored->second, spec->second.min, spec->second.max);
}

void PlayerApp::PublishMuteData() {
    (void)m_ui.UpdateUiData("settings.muted.master", Variant(m_settings.masterMuted));
    (void)m_ui.UpdateUiData("settings.muted.bgm", Variant(m_settings.bgmMuted));
    (void)m_ui.UpdateUiData("settings.muted.se", Variant(m_settings.seMuted));
    (void)m_ui.UpdateUiData("settings.muted.voice", Variant(m_settings.voiceMuted));
    for (const std::string& id : m_voiceProfileIds) {
        const auto found = m_settings.voiceProfileMuted.find(id);
        (void)m_ui.UpdateUiData("settings.profileMuted." + std::string(id),
            Variant(found != m_settings.voiceProfileMuted.end() && found->second));
    }
}

void PlayerApp::UpdateCursorVisibility(const std::uint64_t now) {
    auto& input = m_runtime.GetInput();
    if (input.MouseX() != m_lastMouseX || input.MouseY() != m_lastMouseY ||
        input.LeftClick() || input.RightClick()) {
        m_lastMouseX = input.MouseX();
        m_lastMouseY = input.MouseY();
        m_cursorActiveAt = now;
    }
    const int hideAfter = m_cursorHideDelayMs;
    const bool hide = hideAfter > 0 && now - m_cursorActiveAt >= static_cast<std::uint64_t>(hideAfter);
    if (hide != m_cursorHidden) {
        m_cursorHidden = hide;
        if (hide) SDL_HideCursor(); else SDL_ShowCursor();
    }
}

void PlayerApp::WarpCursorTo(const float logicalX, const float logicalY) {
    int logicalW = 0, logicalH = 0, windowW = 0, windowH = 0;
    m_runtime.Renderer().GetLogicalSize(logicalW, logicalH);
    SDL_Window* window = m_runtime.GetWindow().Handle();
    if (logicalW <= 0 || logicalH <= 0 || !SDL_GetWindowSize(window, &windowW, &windowH)) return;
    SDL_WarpMouseInWindow(window, logicalX * static_cast<float>(windowW) / static_cast<float>(logicalW),
                          logicalY * static_cast<float>(windowH) / static_cast<float>(logicalH));
}

void PlayerApp::PublishDock() {
    const auto& input = m_runtime.GetInput();
    // An unpinned toolbar shows while the pointer is over the HUD control
    // named DockArea (usually an invisible rectangle), or player.dockArea.
    bool valid = m_dockArea.valid;
    float x = m_dockArea.x, y = m_dockArea.y, width = m_dockArea.width, height = m_dockArea.height;
    if (!m_dockPinned)
        if (const auto* region = FindUiControlNamed<ui::Control>(m_ui.Root(), "DockArea")) {
            const Rect rect = region->LayoutRect();
            valid = true;
            x = rect.x; y = rect.y; width = rect.w; height = rect.h;
        }
    const bool inside = valid &&
        input.MouseX() >= x && input.MouseX() < x + width &&
        input.MouseY() >= y && input.MouseY() < y + height;
    const bool shown = m_dockPinned || !m_choiceTexts.empty() || inside;
    if (shown == m_dockShown) return;
    m_dockShown = shown;
    (void)m_ui.UpdateUiData("hud.dockShown", Variant(shown));
}

Status PlayerApp::DefineOptionData() {
    if (const Status defined = m_ui.DefineUiData("hud.dockShown", Variant(true)); !defined)
        return defined;
    for (const std::string_view bus : {"master", "bgm", "se", "voice"})
        if (const Status defined = m_ui.DefineUiData(
                "settings.muted." + std::string(bus), Variant(false)); !defined)
            return defined;
    for (const std::string& id : m_voiceProfileIds)
        if (const Status defined = m_ui.DefineUiData(
                "settings.profileMuted." + std::string(id), Variant(false)); !defined)
            return defined;
    for (const auto& [name, spec] : m_optionSpecs) {
        const std::string path = "options." + name;
        const int value = OptionValue(name);
        if (const Status defined = m_ui.DefineUiData(path, Variant(std::to_string(value))); !defined)
            return defined;
        for (const int choice : spec.choices)
            if (const Status defined = m_ui.DefineUiData(
                    path + ".is" + std::to_string(choice), Variant(choice == value)); !defined)
                return defined;
    }
    return Status::Ok();
}

void PlayerApp::PublishOption(const std::string_view name) {
    const auto spec = m_optionSpecs.find(name);
    if (spec == m_optionSpecs.end()) return;
    const std::string path = "options." + std::string(name);
    const int value = OptionValue(name);
    (void)m_ui.UpdateUiData(path, Variant(std::to_string(value)));
    for (const int choice : spec->second.choices)
        (void)m_ui.UpdateUiData(path + ".is" + std::to_string(choice), Variant(choice == value));
}

bool PlayerApp::SetOption(const std::string_view name, int value) {
    const auto spec = m_optionSpecs.find(name);
    if (spec == m_optionSpecs.end()) return false;
    value = std::clamp(value, spec->second.min, spec->second.max);
    if (!spec->second.choices.empty() &&
        std::ranges::find(spec->second.choices, value) == spec->second.choices.end())
        return false;
    if (value == spec->second.def) {
        if (const auto stored = m_settings.options.find(name); stored != m_settings.options.end())
            m_settings.options.erase(stored);
    } else {
        m_settings.options[std::string(name)] = value;
    }
    PublishOption(name);
    ApplyOption(name, value);
    return true;
}

std::optional<PlayerApp::OptionBinding> PlayerApp::ParseOptionBinding(const std::string_view name) {
    static constexpr std::pair<std::string_view, OptionBinding> kBindings[] = {
        {"textSpeed", OptionBinding::TextSpeed},
        {"autoWait", OptionBinding::AutoWait},
        {"skipUnread", OptionBinding::SkipUnread},
        {"messageWindowOpacity", OptionBinding::MessageWindowOpacity},
        {"dimReadText", OptionBinding::DimReadText},
        {"uiEffects", OptionBinding::UiEffects},
        {"font", OptionBinding::Font},
        {"keepSkipAfterChoice", OptionBinding::KeepSkipAfterChoice},
        {"keepAutoAfterChoice", OptionBinding::KeepAutoAfterChoice},
        {"cursorHideDelay", OptionBinding::CursorHideDelay},
        {"dialogCursorWarp", OptionBinding::DialogCursorWarp},
        {"dockPinned", OptionBinding::DockPinned},
        {"messageFace", OptionBinding::MessageFace},
    };
    for (const auto& [key, binding] : kBindings)
        if (key == name) return binding;
    return std::nullopt;
}

// Hands a bound option to the behaviour it names, as `value * scale + offset`
// in that behaviour's unit; switches are on when the result is non-zero.
void PlayerApp::ApplyOption(const std::string_view name, const int value) {
    const auto spec = m_optionSpecs.find(name);
    if (spec == m_optionSpecs.end() || spec->second.binding == OptionBinding::None) return;
    const double mapped = value * spec->second.scale + spec->second.offset;
    const int bound = static_cast<int>(std::clamp(std::round(mapped), -1.0e9, 1.0e9));
    const bool on = bound != 0;
    switch (spec->second.binding) {
    case OptionBinding::TextSpeed:
        // Milliseconds per character; 0 shows the line at once.
        m_settings.textSpeedMs = std::clamp(bound, 0, 120);
        if (m_session) m_session->VM().SetDefaultTextSpeed(m_settings.textSpeedMs);
        break;
    case OptionBinding::AutoWait:
        m_settings.autoWaitMs = std::clamp(bound, 0, 60'000);
        break;
    case OptionBinding::SkipUnread:
        m_settings.skipReadOnly = !on;
        (void)m_ui.UpdateUiData("settings.skipReadOnly", Variant(!on));
        (void)m_ui.UpdateUiData("settings.skipAll", Variant(on));
        break;
    case OptionBinding::MessageWindowOpacity:
        m_messageWindowOpacity = static_cast<float>(std::clamp(bound, 0, 100)) / 100.0f;
        break;
    case OptionBinding::DimReadText: m_dimReadText = on; break;
    case OptionBinding::UiEffects: m_uiEffects = on; break;
    case OptionBinding::Font:
        // 1-based index into `player.fonts`; anything else keeps the theme font.
        if (bound >= 1 && static_cast<std::size_t>(bound) <= m_fontChoices.size())
            (void)m_ui.SetDefaultFont(m_fontChoices[static_cast<std::size_t>(bound) - 1]);
        break;
    case OptionBinding::KeepSkipAfterChoice: m_keepSkipAfterChoice = on; break;
    case OptionBinding::KeepAutoAfterChoice: m_keepAutoAfterChoice = on; break;
    case OptionBinding::CursorHideDelay:
        m_cursorHideDelayMs = std::clamp(bound, 0, 3'600'000);
        break;
    case OptionBinding::DialogCursorWarp: m_dialogCursorWarp = on; break;
    case OptionBinding::DockPinned: m_dockPinned = on; break;
    case OptionBinding::MessageFace: m_messageFaceMode = std::clamp(bound, 0, 2); break;
    case OptionBinding::None: break;
    }
}

void PlayerApp::ApplyAllOptions() {
    for (const auto& [name, spec] : m_optionSpecs) {
        PublishOption(name);
        ApplyOption(name, OptionValue(name));
    }
}

void PlayerApp::UpdateSettingsPreview(const std::uint64_t now) {
    if (m_ui.CurrentScreen() != ui::GalgameUI::Screen::Settings) {
        m_previewStart = 0;
        return;
    }
    const std::string sample = ProductText(m_langTable, "player.settings.preview",
        "文字以這個速度出現，自動模式會在句尾停留這麼久。");
    std::vector<std::size_t> ends;  // byte end of each code point
    for (std::size_t index = 0; index < sample.size(); ++index)
        if (index + 1 == sample.size() ||
            (static_cast<unsigned char>(sample[index + 1]) & 0xC0) != 0x80)
            ends.push_back(index + 1);
    const int speed = std::max(0, m_settings.textSpeedMs);
    // A hold this short would only flicker; Auto never waits less per line.
    const int wait = std::max(300, m_settings.autoWaitMs);
    // A changed speed or wait restarts the line, so the player sees it at once.
    if (m_previewStart == 0 || speed != m_previewSpeedMs || wait != m_previewWaitMs) {
        m_previewStart = now;
        m_previewSpeedMs = speed;
        m_previewWaitMs = wait;
    }
    const std::uint64_t typing = static_cast<std::uint64_t>(speed) * ends.size();
    if (now - m_previewStart >= typing + static_cast<std::uint64_t>(wait)) m_previewStart = now;
    const std::uint64_t elapsed = now - m_previewStart;
    const std::size_t shown = speed == 0 ? ends.size()
        : std::min<std::size_t>(ends.size(), static_cast<std::size_t>(elapsed / speed));
    std::string text = sample.substr(0, shown == 0 ? 0 : ends[shown - 1]);
    const bool waiting = shown == ends.size();
    if (text != m_previewShown) {
        m_previewShown = std::move(text);
        (void)m_ui.UpdateUiData("settings.preview", Variant(m_previewShown));
    }
    if (waiting != m_previewWaiting) {
        m_previewWaiting = waiting;
        (void)m_ui.UpdateUiData("settings.previewWaiting", Variant(waiting));
    }
}

}  // namespace px::player
