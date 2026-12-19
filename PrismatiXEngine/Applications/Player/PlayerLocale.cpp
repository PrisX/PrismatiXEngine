#include "Applications/Player/PlayerAppInternal.h"

#include "Applications/Player/PlayerLocaleText.h"
#include "Applications/Player/PlayerSupport.h"

#include "Engine/UI/Binding.h"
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
        // An empty translation is none: the source language shows.
        if (!it.value().get_ref<const std::string&>().empty())
            candidate.emplace(it.key(), it.value().get<std::string>());
    }
    // A UI string the language lacks shows in the source language, never
    // as an empty label (Story lines fall back per line in the VM).
    if (locale != m_defaultLocale) {
        std::size_t fallbacks = 0;
        if (const auto sourceText = m_runtime.VFS().ReadText("Content/Localization/" + m_defaultLocale + ".json")) {
            const auto source = nlohmann::json::parse(*sourceText, nullptr, false);
            if (source.is_object() && source.contains("strings") && source["strings"].is_object())
                for (auto it = source["strings"].begin(); it != source["strings"].end(); ++it)
                    if (it.value().is_string() && !it.value().get_ref<const std::string&>().empty() &&
                        !it.key().starts_with("story-") && candidate.emplace(it.key(), it.value().get<std::string>()).second)
                        ++fallbacks;
        }
        if (fallbacks > 0 && m_boot.development)
            diag::Emit(diag::Diagnostic{.severity = diag::Severity::Warning,
                                        .code = "PXPLAYER5034",
                                        .category = "Player.Localization",
                                        .message = std::to_string(fallbacks) + " UI string(s) have no " + locale +
                                                   " text and show in " + m_defaultLocale,
                                        .details = localePath});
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
    std::optional<progress::RollbackHistory> localizedRollback;
    if (replacingRunningProgram) {
        auto state = m_session->CaptureState();
        if (!RelocalizeRuntimeState(state, runtimeProgram, runtimePath,
                                    candidate, m_session->Variables(), locale, nullptr,
                                    m_session->VM().GetLineFilter())) {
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
                                    candidate, m_session->Variables(), locale, nullptr,
                                    m_session->VM().GetLineFilter()))
            return false;
        localizedNvl = std::move(nvlState.backlog);
        const auto& liveBacklog = m_session->Backlog().Entries();
        localizedRollback = m_rollback.Rewritten(
            [&](progress::SaveSnapshot& step, const progress::RollbackHistory::Step& meta) {
                return PlaceRollbackStep(step, meta, runtimeProgram, runtimePath, candidate, locale,
                                         liveBacklog, false);
            });
        if (!localizedRollback) {
            diag::Emit(diag::Diagnostic{
                .severity = diag::Severity::Error,
                .code = "PXPLAYER5019",
                .category = "Player.Localization",
                .message = "Rollback history cannot be mapped to the requested locale",
                .details = runtimePath});
            return false;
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

    // The new language's strings and list separator are in place before the
    // restore, which asks a pending choice again in it.
    std::swap(m_langTable, candidate);
    const std::string previousTextLocale = m_session->Variables().TextLocale();
    m_session->Variables().SetTextLocale(locale);
    if (preparedRuntime &&
        !m_session->CommitRestore(std::move(*preparedRuntime))) {
        std::swap(m_langTable, candidate);
        m_session->Variables().SetTextLocale(previousTextLocale);
        return false;
    }
    m_session->DeferSourceMap(
        sourceMapPath,
        runtimeProgram ? runtimeProgram->documentId : std::string{});

    m_settings.language = std::move(locale);
    m_variablesQuiet = true;
    // After the language is set: the stock screens' words follow it.
    PublishLocaleStrings();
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
    if (localizedRollback) m_rollback = std::move(*localizedRollback);
    // Controls without a font use the locale's first font unless the project
    // chose one (player.uiFont), so a game need not ship the stock UI font.
    if (!fontChain.empty() && !m_uiFontAuthored) (void)m_ui.SetDefaultFont(fontChain.front());
    // A development (or QA) game draws a missing picture as a labelled
    // stand-in; a shipped game never has one (build and pack refuse it).
    m_session->Stage().SetMissingPicturePlaceholders(m_boot.development || m_qa != nullptr,
                                                     fontChain.empty() ? std::string{} : fontChain.front());
    m_session->Stage().SetDirectionDefaults(m_directionDefaults);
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
        case ui::GalgameUI::Screen::Licenses:
            (void)m_ui.ShowLicenses(LicenseLines());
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
        // A translated line's key (story-<id>) is no UI path: it is read by
        // the Story, not bound by screens, so it is not published.
        if (!ui::IsValidPropertyPath(path)) continue;
        if (m_uiStringPaths.contains(path)) (void)m_ui.UpdateUiData(path, Variant(text));
        else if (m_ui.DefineUiData(path, Variant(text))) m_uiStringPaths.insert(path);
    }
    for (const auto& path : m_uiStringPaths)
        if (!m_langTable.contains(path.substr(std::string_view("strings.").size())))
            (void)m_ui.UpdateUiData(path, Variant(std::string{}));
    // The stock screens in the player's language; a project's locale string
    // `ui.<key>` replaces the engine's wording.
    m_ui.SetStockTextLocale(m_settings.language, [this](const std::string_view key) {
        const auto found = m_langTable.find("ui." + std::string(key));
        return found == m_langTable.end() ? std::string{} : found->second;
    });
}

}  // namespace px::player
