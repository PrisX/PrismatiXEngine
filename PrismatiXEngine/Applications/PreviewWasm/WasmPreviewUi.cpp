// WasmPreview: built-in and authored screens, overlays and the UI actions
// they run.
#include "Applications/PreviewWasm/WasmPreview.h"

#include "Engine/VN/Runtime/Backlog.h"

namespace px::preview_wasm {

px::Status WasmPreview::EnsurePreviewRoute(const std::string_view route) {
    if (route.empty())
        return UiFailure("PXWASM-UI-ROUTE-001",
                         "Runtime route id cannot be empty.");
    const std::string id(route);
    if (m_registeredRoutes.contains(id)) return px::Status::Ok();
    const auto registered = m_session->Routes().Register(
        id, [id]() -> px::Result<std::unique_ptr<px::ui::Control>> {
            return px::Result<std::unique_ptr<px::ui::Control>>::Success(
                std::make_unique<px::ui::Control>("PreviewRoute:" + id));
        });
    if (registered) m_registeredRoutes.insert(id);
    return registered;
}

void WasmPreview::PublishStoryData(const std::vector<px::vn::CatalogVariable>& variables, const bool define) {
    // A screen's sample values win for the variables they name, also once
    // the Story has played lines; the rest are the Story's.
    if (m_sample) px::preview::FillSampleVariables(*m_sample, variables, m_sampleVariables, nullptr, &m_session->Variables());
    m_variableData.Publish(m_hud, variables, m_sample ? &m_sampleVariables : &m_session->Variables(),
                           m_session->Variables().TextLocale(), define, m_sample.has_value());
    if (m_sample) px::preview::PublishSampleExtensionData(*m_sample, m_hud, m_sampleExtensionData);
}

px::Status WasmPreview::PresentSampleScreen(const std::string& screen) {
    if (!m_sample) return UiFailure("PXWASM-UI-SAMPLE-001", "No screen preview is active.");
    const auto& sample = *m_sample;
    // Behind a HUD or an overlay: the sample's picture, still.
    if (screen != "title" && !sample.background.empty() && m_runtime.VFS().Exists(sample.background))
        m_session->Stage().SetBackground(sample.background, false);
    const auto view = [&](const bool withChoices, const bool nvl) {
        auto data = sample;
        data.nvl = nvl || data.nvl;
        auto presentation = px::preview::SampleDialogue(data, withChoices);
        presentation.reducedMotion = m_core.ReducedMotion();
        presentation.textScale = m_previewSettings.textScale;
        return presentation;
    };
    m_hudHidden = false;
    if (px::preview::IsHudState(screen)) {
        // The HUD as the Player shows it in a passing state.
        auto shown = px::preview::PresentHudState(m_hud, screen, sample, view(false, false), m_confirmKinds);
        if (!shown) return px::Status::Fail(shown.Diagnostics());
        m_hudHidden = shown.Value().hidden;
        if (!shown.Value().notes.empty()) {
            Json notes = Json::array();
            for (const auto& note : shown.Value().notes)
                notes.push_back({{"severity", px::diag::ToString(note.severity)},
                                 {"code", note.code},
                                 {"category", note.category},
                                 {"message", note.message},
                                 {"quickFix", note.quickFix},
                                 {"source", {{"property", note.source.property}}}});
            m_protocol.Emit("diagnostics", Json{{"diagnostics", std::move(notes)}}.dump());
        }
        return px::Status::Ok();
    }
    px::preview::ResetHudStates(m_hud, m_confirmKinds);
    if (screen == "title") return m_hud.ShowTitle();
    if (screen == "hud" || screen == "dialogue") return m_hud.ShowHUD(view(false, false));
    if (screen == "choice" || screen == "choices") return m_hud.ShowHUD(view(true, false));
    if (screen == "nvl") return m_hud.ShowHUD(view(false, true));
    if (screen == "save" || screen == "load")
        return m_hud.ShowSaveLoad(screen == "save", PreviewSaveItems(screen == "save"));
    if (screen == "backlog")
        return m_hud.ShowBacklog(px::preview::SampleBacklogEntries(sample), PreviewBacklogItems());
    if (screen == "gallery") return m_hud.ShowGallery(PreviewGalleryItems());
    if (screen == "settings") {
        // What the screen shows; the preview's own motion stays as set.
        m_previewSettings = sample.settings;
        if (m_previewSettings.language.empty()) m_previewSettings.language = sample.locale;
        return m_hud.ShowSettings(m_previewSettings);
    }
    if (screen == "licenses")
        return m_hud.ShowLicenses({{"license-1", "PrismatiX Engine — MIT License", "", "", false, "", ""},
                                   {"license-2", "SDL 3 — zlib License", "", "", false, "", ""},
                                   {"license-3", "FreeType — The FreeType Project License", "", "", false, "", ""},
                                   {"license-4", "HarfBuzz — Old MIT License", "", "", false, "", ""},
                                   {"license-5", "Noto Sans CJK — SIL Open Font License 1.1", "", "", false, "", ""}});
    // An authored route of the project's.
    if (const auto shown = m_hud.ShowRoute(screen); !shown)
        return UiFailure("PXWASM-UI-ROUTE-002",
                         "This project has no screen called " + screen + " to preview.",
                         "uiScreen=" + screen,
                         "Use title, hud, dialogue, choice, nvl, input, confirm, auto, skip, hidden, save, load, backlog, "
                         "gallery, settings, licenses or "
                         "a route listed in the project's uiEntryPoints.");
    return px::Status::Ok();
}

px::Status WasmPreview::PresentPreviewScreen(const std::string_view requestedRoute) {
    const std::string route = requestedRoute == "saveload"
                                  ? "load"
                                  : std::string(requestedRoute);
    if (m_sample && (route == "save" || route == "load" || route == "settings" || route == "backlog" ||
                     route == "gallery"))
        return PresentSampleScreen(route);
    if (route == "save")
        return m_hud.ShowSaveLoad(true, PreviewSaveItems(true));
    if (route == "load")
        return m_hud.ShowSaveLoad(false, PreviewSaveItems(false));
    if (route == "settings")
        return m_hud.ShowSettings(m_previewSettings);
    if (route == "backlog") {
        auto items = PreviewBacklogItems();
        if (items.empty())
            return UiFailure(
                "PXWASM-UI-BACKLOG-001",
                "The Preview backlog is empty.", {},
                "Advance dialogue before opening the backlog.");
        return m_hud.ShowBacklog({}, std::move(items));
    }
    if (route == "gallery") {
        auto items = PreviewGalleryItems();
        if (items.empty())
            return UiFailure(
                "PXWASM-UI-GALLERY-001",
                "No gallery entries are present in the active Preview dependency graph.",
                {},
                "Add a referenced gallery resource, then restart Preview.");
        return m_hud.ShowGallery(std::move(items));
    }
    if (route == "title") return m_hud.ShowTitle();
    if (route == "hud" || route == "game") {
        m_uiPreviewActive = false;
        return m_hud.ShowHUD(CurrentDialogueView());
    }
    // A screen of the project's own (an extension's map or TIPS), where the
    // Story or an extension opens it.
    if (m_authoredRoutes.contains(route)) {
        // A chapter card pushed right after [chapter] binds its title.
        if (!m_uiPreviewActive) m_hud.PublishChapterTitle(m_session->VM().Chapter());
        return m_hud.ShowRoute(route);
    }
    return UiFailure(
        "PXWASM-UI-ROUTE-002",
        "The active WASM Preview bundle has no presentation for Runtime route: " +
            route,
        "route=" + route,
        "Add the route UI scene to the active Preview dependency graph.");
}

px::Status WasmPreview::OpenPreviewOverlay(const std::string_view route) {
    if (const auto ensured = EnsurePreviewRoute(route); !ensured)
        return ensured;
    if (const auto routed = m_session->Routes().ShowModal(route); !routed)
        return routed;
    return PresentPreviewScreen(route);
}

void WasmPreview::PresentPreviewRoute(const std::string_view route,
                                      const std::string_view operation) {
    std::string target(route);
    if (operation == "back") {
        const auto& router = m_session->Routes();
        target = router.CurrentModalRoute().empty()
                     ? std::string(router.CurrentRoute())
                     : std::string(router.CurrentModalRoute());
        if (target.empty()) target = m_uiPreviewActive ? "title" : "hud";
    }
    const auto status = PresentPreviewScreen(target);
    if (!status)
        EmitStatusDiagnostics(status, "PXWASM-UI-ROUTE-003");
}

std::optional<std::string> WasmPreview::InvocationArgument(
    const px::ui::ActionInvocation& invocation,
    const std::string_view name) {
    const auto found = invocation.arguments.find(std::string(name));
    if (found == invocation.arguments.end()) return std::nullopt;
    const auto& value = found->second;
    if (const auto* text = value.TryGet<std::string>()) return *text;
    if (const auto* integer = value.TryGet<std::int64_t>())
        return std::to_string(*integer);
    if (const auto* number = value.TryGet<double>())
        return std::to_string(*number);
    if (const auto* boolean = value.TryGet<bool>())
        return *boolean ? "true" : "false";
    if (const auto* resource = value.TryGet<px::ResourceRefValue>())
        return resource->lastKnownPath;
    return std::nullopt;
}

px::Status WasmPreview::UiFailure(std::string code, std::string message,
                                  std::string details,
                                  std::string quickFix) const {
    px::diag::Diagnostic diagnostic;
    diagnostic.severity = px::diag::Severity::Error;
    diagnostic.code = std::move(code);
    diagnostic.category = "Preview.UI";
    diagnostic.message = std::move(message);
    diagnostic.details = std::move(details);
    diagnostic.quickFix = std::move(quickFix);
    diagnostic.source.resourceId = m_protocol.DocumentId();
    return px::Status::Fail(std::move(diagnostic));
}

px::Status WasmPreview::UnsupportedUiCapability(
    const std::string_view action, const std::string_view capability,
    const std::string_view message, const bool nativeCheckAvailable,
    const std::string_view suggestion) {
    m_protocol.Emit(
        "unsupported",
        Json{{"code", "PXWASM-UI-CAPABILITY-001"},
             {"category", "Preview.UI"},
             {"message", message},
             {"actionId", action},
             {"capability", capability},
             {"nativeCheckAvailable", nativeCheckAvailable},
             {"suggestion", suggestion},
             {"source", {{"documentId", m_protocol.DocumentId()}}}}
            .dump());
    return UiFailure(
        "PXWASM-UI-CAPABILITY-001", std::string(message),
        "action=" + std::string(action) + "; capability=" +
            std::string(capability) + "; nativeCheckAvailable=" +
            (nativeCheckAvailable ? "true" : "false"),
        std::string(suggestion));
}

px::ui::DialoguePresentation WasmPreview::CurrentDialogueView() const {
    auto view = px::preview::DialogueView(*m_session, m_choices, &m_catalog);
    view.autoMode = m_autoMode;
    view.skipMode = m_skipMode;
    view.textScale = m_previewSettings.textScale;
    view.reducedMotion = m_core.ReducedMotion();
    return view;
}

std::vector<px::ui::GalgameItem> WasmPreview::PreviewSaveItems(
    const bool saveMode) const {
    if (m_sample) return px::preview::SampleSaveItems(*m_sample, saveMode);
    std::vector<px::ui::GalgameItem> items;
    for (int slot = 0; slot < 6; ++slot) {
        const auto saved = m_previewSaves.find(slot);
        const bool exists = saved != m_previewSaves.end();
        std::string label = "空白存檔";
        std::string subtitle = "只保留在本次 WASM Preview 工作階段";
        if (exists) {
            label = saved->second.vm.chapter.empty()
                        ? "未命名章節"
                        : saved->second.vm.chapter;
            subtitle = "記憶體存檔 · 不會寫入正式遊戲存檔";
        }
        items.push_back(
            {"preview-slot-" + std::to_string(slot),
             "#" + std::to_string(slot + 1) + "  " + label,
             std::move(subtitle), "", !saveMode && !exists,
             saveMode ? "save.slot" : "load.slot",
             std::to_string(slot)});
    }
    return items;
}

std::vector<px::ui::GalgameItem> WasmPreview::PreviewBacklogItems() const {
    if (m_sample) return px::preview::SampleBacklogItems(*m_sample);
    std::vector<px::ui::GalgameItem> items;
    const auto& entries = m_session->Backlog().Entries();
    items.reserve(entries.size());
    for (std::size_t index = 0; index < entries.size(); ++index) {
        const auto& entry = entries[index];
        const std::string speaker =
            entry.isChoice ? "▶ 選擇" : entry.speaker;
        const bool hasVoice = !entry.voice.empty();
        items.push_back(
            {"preview-backlog-" + std::to_string(index),
             speaker.empty() ? entry.text
                             : speaker + "　" + entry.text,
             hasVoice ? "♪ 點擊重播語音"
                      : "此行沒有可重播的語音",
             "", !hasVoice, "backlog.voice",
             std::to_string(index)});
    }
    return items;
}

std::vector<px::ui::GalgameItem> WasmPreview::PreviewGalleryItems() const {
    // A screen preview: the Studio's gallery, else the project's (its later
    // half locked, to show both looks), else the built-in one.
    if (m_sample) {
        if (m_sample->galleryGiven || m_catalog.Gallery().empty())
            return px::preview::SampleGalleryItems(*m_sample);
        std::vector<px::ui::GalgameItem> items;
        const auto& entries = m_catalog.Gallery();
        for (std::size_t index = 0; index < entries.size(); ++index) {
            const auto& entry = entries[index];
            const bool locked = entries.size() > 1 && index >= (entries.size() + 1) / 2;
            items.push_back({entry.id, locked ? std::string("？？？") : entry.title, "",
                             locked ? std::string{} : (entry.thumbnail.empty() ? entry.image : entry.thumbnail),
                             locked, "cg.view", entry.image});
        }
        return items;
    }
    std::vector<px::ui::GalgameItem> items;
    items.reserve(m_catalog.Gallery().size());
    for (const auto& entry : m_catalog.Gallery()) {
        items.push_back(
            {entry.id, entry.title, "WASM Preview 資源", entry.thumbnail,
             false, "cg.view", entry.image});
    }
    return items;
}

void WasmPreview::EmitUiActionApplied(
    const std::string_view action, const std::string_view argument,
    const px::ui::ActionContext* context) {
    Json event{{"scope", "ui"},
               {"stream", "runtime"},
               {"level", "info"},
               {"message", "UI action applied: " + std::string(action)},
               {"actionId", action},
               {"argument", argument}};
    if (context) {
        event["nodeId"] = context->sourceNode.ToString();
        event["signal"] = context->signal;
    }
    m_protocol.Emit("output", event.dump());
}

px::Status WasmPreview::ExecuteUiAction(
    const px::ui::ActionInvocation& invocation) {
    std::string_view argumentName;
    if (invocation.action == "choice.select" ||
        invocation.action == "backlog.voice" ||
        invocation.action == "backlog.rollback")
        argumentName = "index";
    else if (invocation.action == "load.slot" ||
             invocation.action == "save.slot")
        argumentName = "slot";
    else if (invocation.action == "cg.view")
        argumentName = "resource";
    else if (invocation.action.ends_with(".value"))
        argumentName = "value";

    std::string argument;
    if (!argumentName.empty()) {
        const auto converted = InvocationArgument(invocation, argumentName);
        if (!converted)
            return UiFailure(
                "PXWASM-UI-ACTION-002",
                "WASM Preview could not read the typed UI action argument.",
                invocation.action + "." + std::string(argumentName),
                "Fix the Action argument in UI Designer and try again.");
        argument = *converted;
    }
    return ExecuteUiAction(invocation.action, argument,
                           &invocation.context);
}

px::Status WasmPreview::ExecuteUiAction(
    const std::string_view action, const std::string& argument,
    const px::ui::ActionContext* context) {
    if (!m_session)
        return UiFailure("PXWASM-UI-ACTION-003",
                         "WASM Preview has no active Runtime session.");
    const auto complete = [&](px::Status status) {
        if (status) EmitUiActionApplied(action, argument, context);
        return status;
    };

    if (action == "advance") {
        const auto advanced = m_core.Preview()->Advance();
        if (!advanced.accepted)
            return UiFailure(
                "PXWASM-UI-ACTION-ADVANCE-001",
                advanced.diagnostics.empty()
                    ? "Preview could not advance."
                    : advanced.diagnostics.front().message);
        return complete(px::Status::Ok());
    }
    if (action == "choice.select") {
        const auto index = ParseInteger(argument);
        if (!index || *index < 0 ||
            *index >= static_cast<int>(m_session->VM().Choices().size()))
            return UiFailure(
                "PXWASM-UI-ACTION-004",
                "The selected choice no longer exists in this Runtime revision.",
                "index=" + argument,
                "Refresh Preview and select a current choice.");
        const auto selected = m_core.Preview()->SelectChoice(*index);
        if (!selected.accepted)
            return UiFailure(
                "PXWASM-UI-ACTION-CHOICE-001",
                selected.diagnostics.empty()
                    ? "Preview could not select the choice."
                    : selected.diagnostics.front().message);
        m_skipMode = false;
        m_autoTimerStartedAtMs = 0;
        return complete(px::Status::Ok());
    }
    if (action == "save.open")
        return complete(OpenPreviewOverlay("save"));
    if (action == "load.open")
        return complete(OpenPreviewOverlay("load"));
    if (action == "save.slot") {
        const auto slot = ParseInteger(argument);
        if (!slot || *slot < 0 || *slot >= 6)
            return UiFailure("PXWASM-UI-SAVE-001",
                             "Preview save slot is invalid.",
                             "slot=" + argument);
        m_previewSaves.insert_or_assign(*slot,
                                        m_session->CaptureState());
        return complete(
            m_hud.ShowSaveLoad(true, PreviewSaveItems(true)));
    }
    if (action == "load.slot") {
        const auto slot = ParseInteger(argument);
        if (!slot || !m_previewSaves.contains(*slot))
            return UiFailure(
                "PXWASM-UI-SAVE-002",
                "This Preview save slot is empty.", "slot=" + argument,
                "Choose a slot saved during the current Preview session.");
        // A Preview save loads like a Player save: transitions at their end,
        // music by the load policy.
        auto saved = m_previewSaves.at(*slot);
        saved.loadedFromSave = true;
        const auto restored = m_session->RestoreState(saved, m_runtime.GetClock().NowMs());
        if (!restored) return restored;
        m_paused = false;
        m_autoTimerStartedAtMs = 0;
        const auto shown = m_uiPreviewActive
                               ? m_hud.ShowTitle()
                               : m_hud.ShowHUD(CurrentDialogueView());
        if (shown) EmitFocus(true);
        return complete(shown);
    }
    if (action == "settings.open")
        return complete(OpenPreviewOverlay("settings"));
    if (action == "set.language.value") {
        if (m_previewSettings.languages.size() != 1 ||
            argument != m_previewSettings.languages.front())
            return UiFailure(
                "PXWASM-UI-SETTINGS-003",
                "The requested locale is not installed in this Preview session.",
                "locale=" + argument,
                "Select a locale in Studio to rebuild the canonical Preview artifact.");
        m_previewSettings.language = argument;
        m_runtime.Renderer().SetTextLocale(argument);
        m_session->VM().SetCharacterLocale(argument);
        return complete(m_hud.ShowSettings(m_previewSettings));
    }
    if (action == "set.bgm.value" || action == "set.se.value" ||
        action == "set.voice.value" || action == "set.speed.value" ||
        action == "set.textscale.value") {
        const auto value = ParseInteger(argument);
        if (!value)
            return UiFailure("PXWASM-UI-SETTINGS-001",
                             "The Preview setting value is invalid.",
                             std::string(action) + "=" + argument);
        if (action == "set.bgm.value") {
            m_previewSettings.bgm = std::clamp(*value, 0, 128);
            m_runtime.Audio().SetBGMVolume(m_previewSettings.bgm);
        } else if (action == "set.se.value") {
            m_previewSettings.se = std::clamp(*value, 0, 128);
            m_runtime.Audio().SetSEVolume(m_previewSettings.se);
        } else if (action == "set.voice.value") {
            m_previewSettings.voice = std::clamp(*value, 0, 128);
            m_runtime.Audio().SetVoiceVolume(m_previewSettings.voice);
        } else if (action == "set.speed.value") {
            m_previewSettings.textSpeedMs = std::clamp(*value, 0, 120);
            m_session->VM().SetDefaultTextSpeed(
                m_previewSettings.textSpeedMs);
        } else {
            m_previewSettings.textScale =
                std::clamp(*value / 100.0f, 0.75f, 2.0f);
        }
        return complete(px::Status::Ok());
    }
    if (action == "set.bgm.up" || action == "set.bgm.down" ||
        action == "set.se.up" || action == "set.se.down" ||
        action == "set.voice.up" || action == "set.voice.down" ||
        action == "set.speed.up" || action == "set.speed.down") {
        const int direction = action.ends_with(".up") ? 1 : -1;
        if (action.starts_with("set.bgm.")) {
            m_previewSettings.bgm = std::clamp(
                m_previewSettings.bgm + direction * 8, 0, 128);
            m_runtime.Audio().SetBGMVolume(m_previewSettings.bgm);
        } else if (action.starts_with("set.se.")) {
            m_previewSettings.se = std::clamp(
                m_previewSettings.se + direction * 8, 0, 128);
            m_runtime.Audio().SetSEVolume(m_previewSettings.se);
        } else if (action.starts_with("set.voice.")) {
            m_previewSettings.voice = std::clamp(
                m_previewSettings.voice + direction * 8, 0, 128);
            m_runtime.Audio().SetVoiceVolume(m_previewSettings.voice);
        } else {
            m_previewSettings.textSpeedMs = std::clamp(
                m_previewSettings.textSpeedMs + direction * 4, 0, 120);
            m_session->VM().SetDefaultTextSpeed(
                m_previewSettings.textSpeedMs);
        }
        const auto shown = m_hud.ShowSettings(m_previewSettings);
        return complete(shown);
    }
    if (action == "set.skipread.value" ||
        action == "set.highcontrast.value" ||
        action == "set.reducedmotion.value") {
        const auto value = ParseBoolean(argument);
        if (!value)
            return UiFailure("PXWASM-UI-SETTINGS-002",
                             "The Preview setting toggle is invalid.",
                             std::string(action) + "=" + argument);
        if (action == "set.skipread.value")
            m_previewSettings.skipReadOnly = *value;
        else if (action == "set.highcontrast.value")
            m_previewSettings.highContrast = *value;
        else {
            // As in the Player: the setting moves the Stage and the HUD too.
            m_previewSettings.reducedMotion = *value;
            m_core.SetReducedMotion(*value);
        }
        return complete(px::Status::Ok());
    }
    if (action == "set.skipread.toggle") {
        m_previewSettings.skipReadOnly =
            !m_previewSettings.skipReadOnly;
        return complete(m_hud.ShowSettings(m_previewSettings));
    }
    if (action == "set.fullscreen.value" ||
        action == "set.fullscreen.toggle")
        return UnsupportedUiCapability(
            action, "window.fullscreen",
            "Studio Preview is embedded in a canvas and cannot change the native window fullscreen state.",
            true,
            "Use Ship > Native Check to verify fullscreen behavior.");
    if (action == "set.selfvoicing.value")
        return UnsupportedUiCapability(
            action, "speech.platform",
            "Platform self-voicing is not available in WASM Preview.",
            true,
            "Use Ship > Native Check to verify platform speech.");
    if (action == "mode.auto") {
        m_autoMode = !m_autoMode;
        if (m_autoMode) m_skipMode = false;
        m_autoTimerStartedAtMs = 0;
        if (!m_uiPreviewActive)
            (void)m_hud.RefreshHUD(CurrentDialogueView());
        return complete(px::Status::Ok());
    }
    if (action == "mode.skip") {
        m_skipMode = !m_skipMode;
        if (m_skipMode) m_autoMode = false;
        m_autoTimerStartedAtMs = 0;
        if (!m_uiPreviewActive)
            (void)m_hud.RefreshHUD(CurrentDialogueView());
        return complete(px::Status::Ok());
    }
    if (action == "backlog.open") {
        return complete(OpenPreviewOverlay("backlog"));
    }
    if (action == "backlog.voice") {
        const auto index = ParseInteger(argument);
        const auto& entries = m_session->Backlog().Entries();
        if (!index || *index < 0 ||
            static_cast<std::size_t>(*index) >= entries.size() ||
            entries[static_cast<std::size_t>(*index)].voice.empty())
            return UiFailure(
                "PXWASM-UI-BACKLOG-002",
                "The selected backlog entry has no playable voice.");
        std::string path = entries[static_cast<std::size_t>(*index)].voice;
        if (path.find('/') == std::string::npos)
            path = m_session->VM().Config().voiceDir + path;
        if (!m_runtime.VFS().Exists(path))
            return UiFailure(
                "PXWASM-UI-BACKLOG-003",
                "The selected backlog voice is missing from the active Preview asset graph.",
                path,
                "Reimport the voice asset or repair its reference.");
        m_runtime.Audio().PlayVoice(path);
        return complete(px::Status::Ok());
    }
    if (action == "backlog.rollback")
        return UiFailure(
            "PXWASM-UI-BACKLOG-004",
            "Backlog rollback is not exposed until the Preview checkpoint history is available.",
            "capability=preview.checkpointHistory; nativeCheckAvailable=true",
            "Use Writer history navigation or Ship > Native Check.");
    if (action == "gallery.open") {
        return complete(OpenPreviewOverlay("gallery"));
    }
    if (action == "cg.view") {
        if (argument.empty() || !m_runtime.VFS().Exists(argument))
            return UiFailure(
                "PXWASM-UI-GALLERY-002",
                "The selected gallery image is missing from Preview MEMFS.",
                argument,
                "Repair the asset reference and restart Preview.");
        m_session->Stage().SetBackground(argument, false);
        m_uiPreviewActive = false;
        return complete(m_hud.ShowHUD(CurrentDialogueView()));
    }
    if (action == "game.start") {
        m_uiPreviewActive = false;
        m_paused = false;
        m_autoTimerStartedAtMs = 0;
        const auto routed = m_session->Routes().Replace("hud");
        return complete(routed ? m_hud.ShowHUD(CurrentDialogueView())
                               : routed);
    }
    if (action == "overlay.close") {
        auto routeState = m_session->Routes().CaptureState();
        if (!routeState.modals.empty()) {
            const auto closed = m_session->Routes().CloseModal();
            if (!closed) return closed;
        } else if (const std::string_view current = m_session->Routes().CurrentRoute();
                   current != "hud" && current != "game" && routeState.stack.size() > 1 && !m_uiPreviewActive) {
            // A screen the Story pushed over the HUD (a chapter card).
            const auto back = m_session->Routes().Back();
            if (!back) return back;
        }
        const std::string target =
            m_session->Routes().CurrentModalRoute().empty()
                ? std::string(m_session->Routes().CurrentRoute())
                : std::string(m_session->Routes().CurrentModalRoute());
        const auto shown = target.empty()
                               ? (m_uiPreviewActive
                                      ? m_hud.ShowTitle()
                                      : m_hud.ShowHUD(CurrentDialogueView()))
                               : PresentPreviewScreen(target);
        return complete(shown);
    }
    if (action == "hud.toolbar.pin")
        return complete(m_hud.ToggleHudToolbarPinned());
    if (action == "app.quit")
        return UnsupportedUiCapability(
            action, "window.lifecycle",
            "Studio Preview cannot close the Studio process.", true,
            "Use Ship > Native Check to verify application quit behavior.");

    return UiFailure(
        "PXWASM-UI-ACTION-005",
        "This built-in UI action has no WASM Preview handler: " +
            std::string(action),
        "action=" + std::string(action),
        "Use a supported typed Action or verify it with Native Check.");
}

}  // namespace px::preview_wasm
