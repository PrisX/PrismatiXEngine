#include "Applications/Player/PlayerAppInternal.h"

#include "Applications/Player/PlayerSupport.h"

#include "Engine/Diagnostics/Diagnostic.h"
#include "Engine/Native/NativePluginHost.h"
#include "Engine/Support/Logger.h"
#include "Engine/UI/Widgets.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <optional>
#include <set>
#include <utility>

namespace px::player {

namespace {
const vn::Command* FindOperation(const vn::Program& program,
                                 const std::string_view operationId) {
    const auto found = std::ranges::find_if(
        program.code, [operationId](const vn::Command& command) {
            return command.operationId == operationId;
        });
    return found == program.code.end() ? nullptr : &*found;
}

std::string LocalizedCommandText(
    const vn::Command& command, const std::string_view field,
    const std::unordered_map<std::string, std::string>& translations,
    const vn::VariableStore& variables) {
    const std::string textId = command.Get("textId", command.sourceId);
    const auto translated = translations.find(textId);
    return variables.Substitute(translated == translations.end()
                                    ? command.Get(field)
                                    : translated->second);
}

bool LocaleProgramsAlign(const vn::Program& current,
                         const vn::Program& candidate) {
    if (current.documentId != candidate.documentId ||
        current.code.size() != candidate.code.size())
        return false;
    for (std::size_t index = 0; index < current.code.size(); ++index) {
        const auto& before = current.code[index];
        const auto& after = candidate.code[index];
        if (before.operationId != after.operationId ||
            before.sourceId != after.sourceId || before.type != after.type)
            return false;
    }
    return true;
}
}  // namespace

bool RelocalizeRuntimeState(
    RuntimeSession::GameState& state,
    std::shared_ptr<const vn::Program> candidate,
    const std::string& candidatePath,
    const std::unordered_map<std::string, std::string>& translations,
    const vn::VariableStore& currentVariables) {
    if (!state.runtimeProgram || !candidate ||
        !LocaleProgramsAlign(*state.runtimeProgram, *candidate))
        return false;

    vn::VariableStore variables;
    for (const auto& [name, entry] : currentVariables.Values())
        if (entry.scope == vn::VariableScope::Profile)
            variables.SetValue(name, entry.value.Clone(), entry.scope);
    for (const auto& [name, value] : state.typedVariables)
        variables.SetValue(name, value.Clone(), vn::VariableScope::Session);

    const auto replacePath = [](std::string& value,
                                const std::string_view before,
                                const std::string_view after) {
        if (!before.empty() && value == before) value = after;
    };
    for (std::size_t index = 0; index < state.runtimeProgram->code.size();
         ++index) {
        const auto& before = state.runtimeProgram->code[index];
        const auto& after = candidate->code[index];
        if (before.type == "bg") {
            const std::string oldPath = before.Get("file");
            const std::string newPath = after.Get("file", oldPath);
            replacePath(state.stage.background, oldPath, newPath);
            replacePath(state.stage.previousBackground, oldPath, newPath);
            replacePath(state.stage.ruleOldBackground, oldPath, newPath);
            replacePath(state.stage.ruleNewBackground, oldPath, newPath);
        } else if (before.type == "char") {
            const std::string oldPath = before.Get("file");
            const std::string newPath = after.Get("file", oldPath);
            for (auto& actor : state.stage.actors) {
                replacePath(actor.imagePath, oldPath, newPath);
                replacePath(actor.previousImagePath, oldPath, newPath);
            }
            for (auto& layer : state.stage.layers)
                replacePath(layer.imagePath, oldPath, newPath);
        } else if (before.type == "bgm") {
            const std::string oldPath = before.Get("file");
            const std::string newPath = after.Get("file", oldPath);
            replacePath(state.audio.music.path, oldPath, newPath);
            replacePath(state.audio.pendingMusicLoop, oldPath, newPath);
        } else if (before.type == "se") {
            const std::string oldPath = before.Get("file");
            const std::string newPath = after.Get("file", oldPath);
            for (auto& channel : state.audio.seChannels)
                replacePath(channel.track.path, oldPath, newPath);
        } else if (before.type == "voice") {
            const std::string oldPath = before.Get("file");
            const std::string newPath = after.Get("file", oldPath);
            replacePath(state.audio.voice.path, oldPath, newPath);
            for (auto& entry : state.backlog)
                replacePath(entry.voice, oldPath, newPath);
        }
    }

    for (auto& choice : state.vm.choices) {
        const vn::Command* command = FindOperation(*candidate,
                                                   choice.operationId);
        if (!command || command->type != "choice") return false;
        choice.text = LocalizedCommandText(*command, "text", translations,
                                           variables);
    }
    // A line a game update removed (or turned into another kind of command)
    // keeps the text the save recorded: the backlog is a record of what the
    // player read.
    for (auto& entry : state.backlog) {
        if (entry.operationId.empty()) continue;  // pre-release development save
        const vn::Command* command = FindOperation(*candidate,
                                                   entry.operationId);
        if (!command) continue;
        if (entry.isChoice && command->type == "choice") {
            entry.text = LocalizedCommandText(*command, "text", translations,
                                              variables);
        } else if (!entry.isChoice && command->type == "say") {
            entry.speaker = command->Get("speaker");
            entry.text = LocalizedCommandText(*command, "value", translations,
                                              variables);
        }
    }

    int current = state.vm.pc;
    if ((state.vm.state == vn::VMState::WaitingClick ||
         state.vm.state == vn::VMState::WaitingTimer ||
         state.vm.state == vn::VMState::WaitingVideo ||
         state.vm.state == vn::VMState::WaitingExternal) &&
        current > 0)
        --current;
    if (current >= 0 && current < static_cast<int>(candidate->code.size())) {
        const auto& command = candidate->code[static_cast<std::size_t>(current)];
        if (command.type == "say" && !state.dialogue.state.fullText.empty()) {
            vn::Dialogue localizedDialogue;
            localizedDialogue.RestoreState(state.dialogue);
            const std::string speaker = command.Get("speaker",
                                                    state.dialogue.state.speaker);
            localizedDialogue.Relocalize(
                speaker, LocalizedCommandText(command, "value", translations,
                                              variables));
            state.dialogue = localizedDialogue.CaptureState();
            state.vm.speaker = speaker;
        }
    }
    state.runtimeProgram = std::move(candidate);
    state.vm.scriptPath = candidatePath;
    return true;
}

bool PlayerApp::LoadLocale(std::string locale, const bool refreshPresentation) {
    if (std::find(m_supportedLocales.begin(), m_supportedLocales.end(), locale) ==
        m_supportedLocales.end()) {
        diag::Emit(diag::Diagnostic{.severity = diag::Severity::Error,
                                    .code = "PXPLAYER5013",
                                    .category = "Player.Localization",
                                    .message = "Requested locale is not supported",
                                    .details = locale});
        return false;
    }

    const std::string localePath = "Content/Localization/" + locale + ".json";
    const auto langText = m_runtime.VFS().ReadText(localePath);
    if (!langText) {
        diag::Emit(diag::Diagnostic{.severity = diag::Severity::Error,
                                    .code = "PXPLAYER5012",
                                    .category = "Player.Localization",
                                    .message = "Selected locale document is missing",
                                    .details = localePath});
        return false;
    }
    const auto document = nlohmann::json::parse(*langText, nullptr, false);
    if (document.is_discarded() || !document.is_object() ||
        document.value("format", std::string{}) != "PrismatiXLocale" ||
        document.value("schemaRevision", 0) != 1 ||
        document.value("locale", std::string{}) != locale ||
        !document.contains("strings") || !document["strings"].is_object()) {
        diag::Emit(diag::Diagnostic{.severity = diag::Severity::Error,
                                    .code = "PXPLAYER5010",
                                    .category = "Player.Localization",
                                    .message = "Canonical locale document is invalid",
                                    .details = localePath});
        return false;
    }

    std::unordered_map<std::string, std::string> candidate;
    for (auto it = document["strings"].begin(); it != document["strings"].end(); ++it) {
        if (!it.value().is_string()) {
            diag::Emit(diag::Diagnostic{.severity = diag::Severity::Error,
                                        .code = "PXPLAYER5011",
                                        .category = "Player.Localization",
                                        .message = "Locale strings must contain only text values",
                                        .details = it.key()});
            return false;
        }
        candidate.emplace(it.key(), it.value().get<std::string>());
    }
    std::vector<std::string> fontChain;
    if (const auto fonts = document.find("fontChain");
        fonts != document.end()) {
        if (!fonts->is_array() || fonts->size() > 16) {
            diag::Emit(diag::Diagnostic{.severity = diag::Severity::Error,
                                        .code = "PXPLAYER5014",
                                        .category = "Player.Localization",
                                        .message = "Locale fontChain must be a bounded array",
                                        .details = localePath});
            return false;
        }
        std::set<std::string> uniqueFonts;
        for (const auto& value : *fonts) {
            if (!value.is_string()) {
                diag::Emit(diag::Diagnostic{
                    .severity = diag::Severity::Error,
                    .code = "PXPLAYER5015",
                    .category = "Player.Localization",
                    .message = "Locale fallback font entries must be paths",
                    .details = localePath});
                return false;
            }
            const auto safe = SafeVfsRelativePath(value.get<std::string>());
            if (!safe || (!safe->ends_with(".ttf") &&
                          !safe->ends_with(".otf")) ||
                !m_runtime.VFS().Exists(*safe) ||
                !uniqueFonts.insert(*safe).second) {
                diag::Emit(diag::Diagnostic{.severity = diag::Severity::Error,
                                            .code = "PXPLAYER5015",
                                            .category = "Player.Localization",
                                            .message = "Locale fallback font is missing, unsafe, duplicated, or unsupported",
                                            .details = value.is_string() ? value.get<std::string>() : localePath});
                return false;
            }
            fontChain.push_back(*safe);
        }
    }

    const std::string runtimePath = LocaleRuntimeIrPath(locale);
    const std::string sourceMapPath = LocaleSourceMapPath(locale);
    // Do not mutate deferred source-map state while an earlier locale is still
    // compiling on the preload worker. Keep a matching ready future so New
    // Game can consume it; discard a stale locale before starting its
    // replacement below.
    if (m_runtimePreload.valid()) {
        m_runtimePreload.wait();
        if (m_runtimePreloadPath != runtimePath) {
            try {
                (void)m_runtimePreload.get();
            } catch (const std::exception& error) {
                PX_LOG_WARN("Discarding failed Runtime IR preload: {}",
                            error.what());
            }
            m_runtimePreloadPath.clear();
        }
    }
    // Packaging validates the Runtime IR/source-map pair exhaustively. The
    // title and splash presentation do not execute Story code, so compile it
    // in the background before New Game (or synchronously when a running game
    // changes language and must preserve its exact state).
    if (!m_runtime.VFS().Exists(runtimePath) ||
        !m_runtime.VFS().Exists(sourceMapPath)) {
        diag::Emit(diag::Diagnostic{
            .severity = diag::Severity::Error,
            .code = "PXPLAYER5016",
            .category = "Player.Localization",
            .message = "Locale-specific RuntimeIR or source map is missing",
            .details = runtimePath});
        return false;
    }

    const bool replacingRunningProgram =
        m_appState == AppState::Game && m_session->RuntimeProgramIdentity();
    std::shared_ptr<const vn::Program> runtimeProgram;
    if (replacingRunningProgram) {
        // Clear any previously materialized locale map before compiling the
        // replacement program so diagnostics never resolve through stale
        // metadata.
        m_session->DeferSourceMap(sourceMapPath);
        runtimeProgram = m_session->PrepareRuntimeIr(runtimePath);
        if (!runtimeProgram) return false;
    }

    std::optional<RuntimeSession::PreparedRestore> preparedRuntime;
    std::vector<vn::BacklogEntry> localizedNvl;
    std::deque<RollbackEntry> localizedRollback = m_rollback;
    if (replacingRunningProgram) {
        auto state = m_session->CaptureState();
        if (!RelocalizeRuntimeState(state, runtimeProgram, runtimePath,
                                    candidate, m_session->Variables())) {
            diag::Emit(diag::Diagnostic{
                .severity = diag::Severity::Error,
                .code = "PXPLAYER5018",
                .category = "Player.Localization",
                .message = "Localized Story topology does not match the running Story",
                .details = runtimePath});
            return false;
        }
        auto nvlState = state;
        nvlState.backlog = m_nvlLines;
        if (!RelocalizeRuntimeState(nvlState, runtimeProgram, runtimePath,
                                    candidate, m_session->Variables()))
            return false;
        localizedNvl = std::move(nvlState.backlog);
        for (auto& rollback : localizedRollback) {
            auto& snapshot = rollback.snap;
            RuntimeSession::GameState rollbackState;
            rollbackState.vm = snapshot.vm;
            rollbackState.dialogue = snapshot.dialogue;
            rollbackState.typedVariables = snapshot.typedVariables;
            rollbackState.stage = snapshot.stage;
            rollbackState.audio = snapshot.audio;
            rollbackState.backlog = snapshot.backlog;
            rollbackState.routes = snapshot.routes;
            rollbackState.timelines = snapshot.timelines;
            rollbackState.animationClips = snapshot.animationClips;
            rollbackState.ui = snapshot.ui;
            rollbackState.runtimeProgram = snapshot.runtimeProgram;
            if (!RelocalizeRuntimeState(rollbackState, runtimeProgram,
                                        runtimePath, candidate,
                                        m_session->Variables())) {
                diag::Emit(diag::Diagnostic{
                    .severity = diag::Severity::Error,
                    .code = "PXPLAYER5019",
                    .category = "Player.Localization",
                    .message = "Rollback history cannot be mapped to the requested locale",
                    .details = snapshot.anchor.operationId});
                return false;
            }
            snapshot.vm = rollbackState.vm;
            snapshot.dialogue = rollbackState.dialogue;
            snapshot.backlog = rollbackState.backlog;
            snapshot.runtimeProgram = rollbackState.runtimeProgram;
            snapshot.scriptPath = runtimePath;
            snapshot.pc = rollbackState.vm.pc;
            auto rollbackNvl = rollbackState;
            rollbackNvl.backlog = snapshot.nvlLines;
            if (!RelocalizeRuntimeState(rollbackNvl, runtimeProgram,
                                        runtimePath, candidate,
                                        m_session->Variables()))
                return false;
            snapshot.nvlLines = std::move(rollbackNvl.backlog);
        }
        auto prepared = m_session->PrepareRestore(
            state, m_runtime.GetClock().NowMs());
        if (!prepared) {
            for (const auto& diagnostic : prepared.Diagnostics())
                diag::Emit(diagnostic);
            return false;
        }
        preparedRuntime = prepared.TakeValue();
    }

    if (preparedRuntime &&
        !m_session->CommitRestore(std::move(*preparedRuntime)))
        return false;
    m_session->DeferSourceMap(
        sourceMapPath,
        runtimeProgram ? runtimeProgram->documentId : std::string{});

    m_langTable = std::move(candidate);
    PublishLocaleStrings();
    m_settings.language = std::move(locale);
    m_session->VM().SetCharacterLocale(m_settings.language);
    m_script = runtimePath;
    // At boot too: the story loads while the rest of the game boots, once the
    // extensions have registered their commands (StartBootPresentation starts
    // it otherwise). Prepared earlier, an extension command would reach its
    // handler as one untyped `value` instead of its parameters.
    if (!replacingRunningProgram && m_extensionCommandsRegistered &&
        (m_appState == AppState::Title || m_appState == AppState::BootSplash) &&
        m_runtimePreloadPath != m_script)
        BeginRuntimeIrPreload();
    if (!localizedNvl.empty() || m_nvlLines.empty())
        m_nvlLines = std::move(localizedNvl);
    m_rollback = std::move(localizedRollback);
    // Controls without a font use the locale's first font unless the project
    // chose one (player.uiFont), so a game need not ship the stock UI font.
    if (!fontChain.empty() && !m_uiFontAuthored) (void)m_ui.SetDefaultFont(fontChain.front());
    m_runtime.Renderer().SetTextLocale(m_settings.language,
                                       std::move(fontChain));
    // Locale and font-chain changes invalidate both render and measurement
    // layouts before the next UI transaction.
    m_ui.SetTextRenderer(&m_runtime.Renderer());
    m_session->VM().SetTextFilter(
        [this](const std::string& textId, const std::string& fallback) {
            const auto found = m_langTable.find(textId);
            return found == m_langTable.end() ? fallback : found->second;
        });
    PX_LOG_INFO("Localization: {} entries for '{}'", m_langTable.size(),
                m_settings.language);

    if (!refreshPresentation) return true;
    switch (m_ui.CurrentScreen()) {
        case ui::GalgameUI::Screen::HUD:
            (void)m_ui.ShowHUD(DialogueUI());
            break;
        case ui::GalgameUI::Screen::Backlog:
            (void)m_ui.ShowBacklog(BacklogEntries(), BacklogItems());
            break;
        case ui::GalgameUI::Screen::Save:
            (void)m_ui.ShowSaveLoad(true, SaveItems(true));
            break;
        case ui::GalgameUI::Screen::Load:
            (void)m_ui.ShowSaveLoad(false, SaveItems(false));
            break;
        case ui::GalgameUI::Screen::Gallery:
            (void)m_ui.ShowGallery(GalleryItems());
            break;
        case ui::GalgameUI::Screen::Settings:
            (void)m_ui.ShowSettings(SettingsUI());
            break;
        case ui::GalgameUI::Screen::Title:
            (void)m_ui.ShowTitle();
            break;
        case ui::GalgameUI::Screen::Video:
        case ui::GalgameUI::Screen::Custom:
            break;
    }
    return true;
}

// Locale strings are UI data too: a TSX `textKey="save.error"` binds its text
// to strings.save.error, and switching language updates every bound label.
void PlayerApp::PublishLocaleStrings() {
    for (const auto& [key, text] : m_langTable) {
        const std::string path = "strings." + key;
        if (m_uiStringPaths.contains(path)) (void)m_ui.UpdateUiData(path, Variant(text));
        else if (m_ui.DefineUiData(path, Variant(text))) m_uiStringPaths.insert(path);
    }
    for (const auto& path : m_uiStringPaths)
        if (!m_langTable.contains(path.substr(std::string_view("strings.").size())))
            (void)m_ui.UpdateUiData(path, Variant(std::string{}));
}

}  // namespace px::player
