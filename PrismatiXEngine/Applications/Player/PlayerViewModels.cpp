#include "Applications/Player/PlayerAppInternal.h"
#include "Applications/Player/PlayerBuiltinText.h"

#include "Applications/Player/PlayerSupport.h"

#include "Engine/IO/FileSource.h"
#include "Engine/Support/Utf8Path.h"
#include "Engine/Text/Typography.h"
#include "Engine/Text/GlyphEffects.h"

#include <algorithm>
#include <ctime>

namespace px::player {

std::vector<ui::GalgameItem> PlayerApp::GalleryItems() {
    std::vector<ui::GalgameItem> items;
    for (const auto& cg : m_catalog.Gallery()) {
        const bool unlocked = m_profile.CGUnlocked(cg.id);
        const std::string thumb = cg.thumbnail.empty() ? cg.image : cg.thumbnail;
        const std::string title = ProductText(
            m_langTable, "gallery." + cg.id + ".title", cg.title);
        items.push_back({cg.id,
                         unlocked ? title
                                  : PlayerText("player.gallery.lockedTitle"),
                         unlocked ? PlayerText("player.gallery.unlocked")
                                  : PlayerText("player.gallery.locked"),
                         unlocked ? thumb : "", !unlocked, "cg.view", cg.image});
    }
    return items;
}

std::vector<ui::GalgameItem> PlayerApp::SaveItems(bool saveMode) {
    std::vector<ui::GalgameItem> items;
    const auto slotItem = [&](int slot, const std::string& action) {
        const progress::SlotInfo info = m_saves.Peek(slot);
        std::string label;
        std::string subtitle;
        std::string image;
        // An empty slot keeps an empty title (it is not "occupied"); the
        // save screen shows the stock text save.empty for it.
        if (info.exists) {
            label = info.chapter;
            if (info.timestamp != 0) {
                const std::time_t t = static_cast<std::time_t>(info.timestamp);
                char buf[32];
                std::tm localTime{};
#ifdef _WIN32
                const bool converted = localtime_s(&localTime, &t) == 0;
#else
                const bool converted = localtime_r(&t, &localTime) != nullptr;
#endif
                if (converted && std::strftime(buf, sizeof(buf), "  %m/%d %H:%M", &localTime)) {
                    subtitle = buf;
                }
            }
            // A story without chapters: the slot shows when it was saved.
            if (label.empty()) {
                label = subtitle.empty() ? PlayerText("player.save.untitled") : subtitle.substr(2);
                subtitle.clear();
            }
            if (!info.thumbnailPng.empty()) {
                const std::string key = "mem://save/" + std::to_string(slot);
                if (m_runtime.Assets().RegisterMemoryTexture(key, info.thumbnailPng.data(),
                                                             info.thumbnailPng.size())) {
                    image = key;
                }
            }
        }
        // While a copy or move waits for its target, every other slot can
        // receive it, in either screen. In delete mode every save, and only
        // a save, can be picked.
        const bool picking = m_slotOperation && slot != kAutoSaveSlot;
        const bool disabled = m_saveDeleteMode && !m_slotOperation
            ? !info.exists
            : !picking && ((saveMode && m_appState != AppState::Game) || (!saveMode && !info.exists));
        ui::GalgameItem item{"slot-" + std::to_string(slot), label, subtitle, image, disabled,
                             action, std::to_string(slot), info.comment,
                             m_slotOperation && m_slotOperation->slot == slot};
        if (info.exists) {
            if (info.timestamp != 0) {
                const std::time_t t = static_cast<std::time_t>(info.timestamp);
                std::tm localTime{};
#ifdef _WIN32
                const bool converted = localtime_s(&localTime, &t) == 0;
#else
                const bool converted = localtime_r(&t, &localTime) != nullptr;
#endif
                char buffer[32];
                if (converted && std::strftime(buffer, sizeof buffer, "%Y/%m/%d %H:%M", &localTime))
                    item.date = buffer;
            }
            item.chapter = info.chapter;
            // The line as the player read it: no Story markup, one paragraph.
            item.line = text::ParseRubyMarkup(info.line).plain;
            std::ranges::replace(item.line, '\n', ' ');
            item.speaker = text::ParseRubyMarkup(info.speaker).plain;
        }
        item.group = slot == kAutoSaveSlot ? "auto" : slot == 0 ? "quick" : "";
        items.push_back(std::move(item));
    };

    if (!saveMode && m_savePages == 1 && m_saveFirstSlot == 0) {
        slotItem(kAutoSaveSlot, "load.slot");
    }
    for (int row = 0; row < m_saveSlotsPerPage; ++row) {
        const int ordinal = m_saveSlotsPerPage == 8
            ? (row % 2) * 4 + row / 2 : row;
        const int slot = m_saveFirstSlot +
            (m_saveLoadPage - 1) * m_saveSlotsPerPage + ordinal;
        slotItem(slot, saveMode ? "save.slot" : "load.slot");
    }
    return items;
}

std::vector<ui::GalgameItem> PlayerApp::LicenseLines() const {
    // Notices/ as the Packager wrote it (Engine/SDK/PackagerNotices.cpp): the
    // engine's licence and credits first, then each shipped library's
    // licence (its folders named by notice-map.json), then the inventory.
    const auto source = io::PackageFileSource();
    std::vector<std::string> files;
    for (const char* name : {"LICENSE", "NOTICE.txt", "LGPL-SOURCE.txt"})
        if (source->IsFile(std::string("Notices/") + name)) files.push_back(std::string("Notices/") + name);
    // Notices/licenses/project/: the licences of the game's own fonts and
    // native extensions, which `prismatix release` copies there.
    std::set<std::string> ports{"project"};
    if (const auto map = io::ReadTextFile(*source, "Notices/notice-map.json", 1024 * 1024)) {
        const auto parsed = nlohmann::json::parse(*map, nullptr, false);
        if (parsed.is_object()) {
            for (const auto& port : parsed.value("player", nlohmann::json::array()))
                if (port.is_string()) ports.insert(port.get<std::string>());
            if (const auto libraries = parsed.find("libraries");
                libraries != parsed.end() && libraries->is_object())
                for (const auto& [library, carried] : libraries->items())
                    if (carried.is_array())
                        for (const auto& port : carried)
                            if (port.is_string()) ports.insert(port.get<std::string>());
        }
    }
    for (const auto& port : ports) {
        if (port.find_first_of("/\\:") != std::string::npos || port == "." || port == "..") continue;
        const std::string folder = "Notices/licenses/" + port;
        // A port the game does not ship has no folder here.
        if (const auto names = source->ListFiles(folder))
            for (const auto& name : *names) files.push_back(folder + "/" + name);
    }
    if (source->IsFile("Notices/THIRD_PARTY_NOTICES.md")) files.push_back("Notices/THIRD_PARTY_NOTICES.md");
    std::vector<ui::GalgameItem> lines;
    const auto add = [&lines](std::string text) {
        const auto index = std::to_string(lines.size());
        lines.push_back({"licenses-" + index, text.empty() ? std::string(" ") : std::move(text), "", "", false,
                         "", index});
    };
    if (files.empty()) add(PlayerText("player.licenses.none"));
    for (const auto& path : files) {
        const auto text = io::ReadTextFile(*source, path, 4 * 1024 * 1024);
        if (!text) continue;
        if (!lines.empty()) add({});
        add("━━ " + path.substr(std::string_view("Notices/").size()) + " ━━");
        std::size_t start = 0;
        while (start <= text->size()) {
            const auto end = text->find('\n', start);
            std::string line = text->substr(start, end == std::string::npos ? std::string::npos : end - start);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            for (std::size_t tab = line.find('\t'); tab != std::string::npos; tab = line.find('\t', tab))
                line.replace(tab, 1, "    ");
            add(std::move(line));
            if (end == std::string::npos) break;
            start = end + 1;
        }
    }
    return lines;
}

std::vector<ui::GalgameItem> PlayerApp::BacklogItems() {
    std::vector<ui::GalgameItem> items;
    const auto& entries = m_session->Backlog().Entries();
    items.reserve(entries.size());
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const auto& entry = entries[i];
        // An [extend] line is part of the message before it: one item.
        if (entry.continues && !entry.isChoice && !items.empty() && i > 0 && !entries[i - 1].isChoice) {
            items.back().title += entry.text;
            continue;
        }
        const std::string speaker = entry.isChoice
                                        ? PlayerText("player.backlog.choice")
                                        : entry.speaker;
        items.push_back({"backlog-" + std::to_string(entry.sequence), speaker.empty() ? entry.text : speaker + "　" + entry.text,
                         entry.voice.empty()
                             ? ""
                             : PlayerText("player.backlog.replayVoice"), "", false,
                         entry.voice.empty() ? "backlog.rollback" : "backlog.voice",
                         std::to_string(entry.sequence)});
    }
    return items;
}

std::vector<ui::BacklogEntryPresentation> PlayerApp::BacklogEntries() {
    std::vector<ui::BacklogEntryPresentation> entries;
    const auto& lines = m_session->Backlog().Entries();
    entries.reserve(lines.size());
    for (const auto& entry : lines) {
        // An [extend] line is part of the message before it: one entry,
        // which replays the voice of the part that has one.
        if (entry.continues && !entry.isChoice && !entries.empty() && !entries.back().choice) {
            entries.back().text += entry.text;
            if (!entry.voice.empty() && !entries.back().voice) {
                entries.back().voice = true;
                entries.back().sequence = entry.sequence;
            }
            continue;
        }
        entries.push_back({entry.sequence,
                           entry.isChoice ? PlayerText("player.backlog.choice")
                                          : entry.speaker,
                           entry.text, !entry.voice.empty(), entry.isChoice});
    }
    return entries;
}

ui::DialoguePresentation PlayerApp::DialogueUI() const {
    ui::DialoguePresentation view;
    const auto& dialogue = m_session->Dialogue().State();
    view.speaker = dialogue.speaker;
    view.text = dialogue.displayText;
    view.fullText = dialogue.fullText;
    // Imported KAG prose retains its literal speaker prefix so existing
    // authored operation identities and saves remain stable. Present that
    // prefix through the SDK HUD's distinct name field, including while the
    // typewriter has only revealed part of the line.
    constexpr std::string_view open = "【";
    constexpr std::string_view close = "】";
    if (view.speaker.empty() && dialogue.fullText.starts_with(open)) {
        const auto end = dialogue.fullText.find(close, open.size());
        if (end != std::string::npos) {
            const auto prefixLength = end + close.size();
            view.speaker = dialogue.fullText.substr(0, prefixLength);
            view.text = dialogue.displayText.size() > prefixLength
                ? dialogue.displayText.substr(prefixLength) : "";
            view.fullText = dialogue.fullText.substr(prefixLength);
        }
    }
    view.chapterTitle = m_session->VM().Chapter();
    // What the music bus plays, as the music room counts it: the Story's
    // [bgm] and an extension's ctx.audio.playBGM both name the track.
    const std::string& playingBgm=m_runtime.Audio().CurrentMusicPath();
    const std::string currentBgm=playingBgm.empty() ? m_session->VM().CurrentBgm() : playingBgm;
    if(!currentBgm.empty()){
        const std::string key="bgm."+px::PathStemUtf8(currentBgm);
        if(const auto translated=m_langTable.find(key);translated!=m_langTable.end())
            view.musicTitle=translated->second;
        else
            view.musicTitle=px::PathStemUtf8(currentBgm);
    }
    view.effect = m_session->Dialogue().State().effect;
    view.effectProgress = m_session->Dialogue().State().effectProgress;
    view.choices = m_choiceTexts;
    if (!m_choiceTexts.empty()) {
        const auto& vm = m_session->VM();
        for (const auto& choice : vm.Choices()) {
            view.choiceDisabled.push_back(choice.disabled);
            view.choiceReasons.push_back(choice.reason);
        }
        // A timed choice counts down only while the setting allows it.
        if (const auto& timer = vm.ChoiceTimer(); timer && vm.ChoiceTimeoutsEnabled() && timer->totalMs > 0) {
            view.choiceTimed = true;
            view.choiceTimeLeft = static_cast<float>(timer->remainingMs) / static_cast<float>(timer->totalMs);
            view.choiceSecondsLeft = static_cast<int>((timer->remainingMs + 999) / 1000);
        }
    }
    view.nvlMode = m_nvlMode;
    view.face = MessageFacePath();
    if (!view.speaker.empty() && !dialogue.faceCharacter.empty())
        if (const auto* character = m_catalog.FindCharacter(dialogue.faceCharacter))
            px::ui::ApplyCharacterNameStyle(view, character->nameColor, character->nameStyle);
    view.autoMode = m_autoMode;
    view.skipMode = m_skipMode;
    // No click-wait mark once the Story has finished: a click there does nothing.
    view.waiting = dialogue.finished && !dialogue.fullText.empty() &&
                   m_choiceTexts.empty() && !m_skipMode &&
                   m_session->VM().State() != vn::VMState::Finished;
    view.textScale=m_settings.textScale;view.reducedMotion=m_settings.reducedMotion;
    // Reduced motion also takes the Stage's automatic camera and slides away.
    m_session->Stage().SetReducedMotion(m_settings.reducedMotion);
    // and text tags ([wave], an extension's textTags) stand still.
    text::GlyphEffectRegistry::Global().SetReducedMotion(m_settings.reducedMotion);
    // Letterbox turns the stock window into a subtitle band; a caption keeps
    // clear of the window and is read by screen readers.
    const auto dressing = m_session->Stage().Dressing();
    view.letterbox = dressing.letterbox;
    view.letterboxColor = dressing.letterboxColor;
    view.caption = dressing.captionShown > 0.0f ? dressing.caption : std::string{};
    const auto safe = m_ui.CaptionSafeArea();
    m_session->Stage().SetCaptionSafeArea(safe.top, safe.bottom, safe.keepClear);
    view.windowOpacity = m_messageWindowOpacity;
    view.dimReadText = m_dimReadText && m_session->VM().CurrentLineSeen();
    const auto page = NvlPageLines(m_nvlLines);
    for (const auto& line : page) view.nvlLines.push_back(NvlLineText(line.speaker, line.text));
    // The newest line types out like ADV text.
    if (!view.nvlLines.empty() && m_session->Dialogue().State().fullText == page.back().text)
        view.nvlLines.back() = NvlLineText(m_session->Dialogue().State().speaker,
                                           m_session->Dialogue().State().displayText);
    return view;
}

// The speaker's face follows the expression shown on stage, else the
// character's default; a line's `face=` overrides both.
std::string PlayerApp::MessageFacePath() const {
    const auto& state = m_session->Dialogue().State();
    if (m_messageFaceMode == 0 || state.faceCharacter.empty() || state.faceExpression == "none")
        return {};
    const auto& catalog = m_catalog;
    const vn::CatalogCharacter* character = catalog.FindCharacter(state.faceCharacter);
    if (!character) return {};
    const auto onStage = m_session->Stage().CharacterImage(character->id);
    if (m_messageFaceMode == 2 && onStage) return {};
    const auto byId = [&](const std::string& id) -> const vn::CatalogCharacterExpression* {
        for (const auto& expression : character->expressions)
            if (expression.id == id) return &expression;
        return nullptr;
    };
    const vn::CatalogCharacterExpression* expression =
        state.faceExpression.empty() ? nullptr : byId(state.faceExpression);
    if (!expression && state.faceExpression.empty() && onStage) {
        for (const auto& candidate : character->expressions) {
            const std::string& image = candidate.image.lastKnownPath;
            if (!image.empty() && (*onStage == image || onStage->ends_with("/" + image))) {
                expression = &candidate;
                break;
            }
        }
    }
    if (!expression && state.faceExpression.empty()) expression = byId(character->defaultExpression);
    return expression ? expression->facePath : std::string{};
}

ui::SettingsPresentation PlayerApp::SettingsUI() const {
    ui::SettingsPresentation presentation;
    presentation.master = m_settings.masterVolume;
    presentation.bgm = m_settings.bgmVolume;
    presentation.se = m_settings.seVolume;
    presentation.voice = m_settings.voiceVolume;
    presentation.voiceProfiles = m_settings.voiceProfileVolumes;
    presentation.voiceProfileMuted = m_settings.voiceProfileMuted;
    presentation.masterMuted = m_settings.masterMuted;
    presentation.bgmMuted = m_settings.bgmMuted;
    presentation.seMuted = m_settings.seMuted;
    presentation.voiceMuted = m_settings.voiceMuted;
    presentation.duckBgmOnVoice = m_settings.duckBgmOnVoice;
    presentation.continueVoiceOnAdvance = m_settings.continueVoiceOnAdvance;
    presentation.textSpeedMs = m_settings.textSpeedMs;
    presentation.skipReadOnly = m_settings.skipReadOnly;
    presentation.fullscreen = m_settings.fullscreen;
    presentation.textScale = m_settings.textScale;
    presentation.highContrast = m_settings.highContrast;
    presentation.reducedMotion = m_settings.reducedMotion;
    presentation.selfVoicing = m_settings.selfVoicing;
    presentation.timedChoices = m_settings.timedChoices;
    presentation.language = m_settings.language;
    presentation.languages = m_supportedLocales;
    // Each language by its own name (日本語, English), not its tag.
    for (const auto& locale : m_supportedLocales)
        presentation.languageNames.emplace_back(LanguageDisplayName(locale));
    return presentation;
}

// The Player setting that turns timed Story choices off.
void PlayerApp::PublishTimedChoicesSetting() {
    m_session->VM().SetChoiceTimeoutsEnabled(m_settings.timedChoices);
    (void)m_ui.UpdateUiData("settings.timedChoices", Variant(m_settings.timedChoices));
}

}  // namespace px::player
