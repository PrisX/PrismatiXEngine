#include "Applications/Player/PlayerAppInternal.h"

#include "Engine/Platform/CrashHandler.h"
#include "Engine/Platform/PlatformInfo.h"
#include "Engine/Graphics/Screenshot.h"
#include "Engine/Diagnostics/Diagnostic.h"
#include "Engine/Diagnostics/FrameProfiler.h"
#include "Engine/Native/NativePluginHost.h"
#include "Engine/Progression/AwaitedWork.h"
#include "Engine/Progression/GlobalProfileStore.h"
#include "Engine/Progression/SaveResume.h"
#include "Engine/Support/Logger.h"
#include "Engine/Support/Utf8Path.h"
#include "Engine/UI/Widgets.h"

#include <SDL3/SDL.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <ctime>
#include <iterator>
#include <optional>
#include <utility>

namespace px::player {

bool PlayerApp::SaveProfileIfWritable() {
    diag::FrameProfiler::Instance().Note("profile-write");
    if (!m_profileWritable) {
        PX_LOG_ERROR(
            "Profile write suppressed because the existing file failed to load");
        return false;
    }
    if (m_profileWrite.valid()) m_profileTrusted = m_profileWrite.get() || m_profileTrusted;
    const std::string path = PathToUtf8(m_saveDirectory / "profile.dat");
    // The first write verifies that an existing file is ours before replacing
    // it; afterwards this process owns the file and can overwrite directly.
    const bool saved = m_profileTrusted
        ? progress::SaveGlobalProfile(m_profile, path, &m_saveKey)
        : progress::SaveGlobalProfilePreservingExisting(
              m_profile, path, &m_saveKey);
    if (saved) {
        m_profileTrusted = true;
        m_profileDirty = false;
        m_profileUrgent = false;
    }
    return saved;
}

void PlayerApp::MarkProfileDirty(const bool urgent) {
    if (!m_profileDirty) m_profileDirtySince = SDL_GetTicks();
    m_profileDirty = true;
    m_profileUrgent = m_profileUrgent || urgent;
}

void PlayerApp::FlushProfileIfDue() {
    if (m_profileWrite.valid()) {
        if (m_profileWrite.wait_for(std::chrono::seconds(0)) !=
            std::future_status::ready)
            return;
        if (m_profileWrite.get()) m_profileTrusted = true;
        else MarkProfileDirty(false);  // retried on the normal schedule
    }
    if (!m_profileDirty || !m_profileWritable) return;
    const std::uint64_t age = SDL_GetTicks() - m_profileDirtySince;
    if (age < (m_profileUrgent ? 2'000u : 30'000u)) return;
    if (!m_profileTrusted) {
        // The first write checks that an existing file is ours. It runs on the
        // persistence worker too: done inline it froze a frame for ~100 ms,
        // often in the middle of a screen fade.
        m_profileDirty = false;
        m_profileUrgent = false;
        m_profileWrite = m_persistenceWrites.Submit(
            [profile = m_profile, path = PathToUtf8(m_saveDirectory / "profile.dat"),
             key = m_saveKey] {
                return progress::SaveGlobalProfilePreservingExisting(profile, path, &key);
            });
        return;
    }
    nlohmann::json encoded;
    if (!m_profile.TryToJson(encoded)) return;
    m_profileDirty = false;
    m_profileUrgent = false;
    m_profileWrite = m_persistenceWrites.Submit(
        [path = PathToUtf8(m_saveDirectory / "profile.dat"),
         text = encoded.dump(), key = m_saveKey] {
            return progress::SaveJsonText(path, text, &key);
        });
}

bool PlayerApp::SaveSettingsIfWritable() {
    if (!m_settingsWritable) {
        PX_LOG_ERROR(
            "Settings write suppressed because the existing file failed to load");
        return false;
    }
    if (m_settingsWrite.valid()) (void)m_settingsWrite.get();
    return m_settings.SaveWithInputBindings(
        PathToUtf8(m_saveDirectory / "config.dat"),
        m_runtime.GetInput(), &m_saveKey);
}

void PlayerApp::SaveSettingsInBackground() {
    if (!m_settingsWritable) return;
    if (m_settingsWrite.valid()) (void)m_settingsWrite.get();
    // Input bindings are captured here, on the thread that owns Input.
    progress::GameSettings snapshot = m_settings;
    snapshot.CaptureInputBindings(m_runtime.GetInput());
    m_settingsWrite = m_persistenceWrites.Submit(
        [snapshot = std::move(snapshot),
         path = PathToUtf8(m_saveDirectory / "config.dat"), key = m_saveKey] {
            return snapshot.SavePreservingExisting(path, &key);
        });
}

bool PlayerApp::ApplyFullscreenSetting(bool fullscreen) {
    if (CurrentPlatform().mobile) fullscreen = true;
    SDL_Window* window = m_runtime.GetWindow().Handle();
    const bool actuallyFullscreen =
        (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0;
    if (m_settings.fullscreen == fullscreen && actuallyFullscreen == fullscreen)
        return true;
    if (!SDL_SetWindowFullscreen(window, fullscreen) || !SDL_SyncWindow(window)) {
        PX_LOG_WARN("Player fullscreen change rejected: {}", SDL_GetError());
        return false;
    }
    if (!fullscreen) {
        // SDL restores the size from before entering fullscreen. The Player is
        // initially created at the game's logical resolution, so that size can
        // itself cover the entire monitor. Restore the saved windowed size.
        if (!ShowWindowed(window, m_settings.windowWidth, m_settings.windowHeight)) {
            PX_LOG_WARN("Player windowed size change rejected: {}", SDL_GetError());
            return false;
        }
    }
    if (((SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0) != fullscreen) {
        PX_LOG_WARN("Player fullscreen change was not applied by the window manager");
        return false;
    }
    m_settings.fullscreen = fullscreen;
    (void)m_ui.UpdateUiData("settings.fullscreen", Variant(fullscreen));
    (void)m_ui.UpdateUiData("settings.windowed", Variant(!fullscreen));
    (void)SaveSettingsIfWritable();
    int width = 0, height = 0;
    SDL_GetWindowSize(window, &width, &height);
    PX_LOG_INFO("Player display mode applied fullscreen={} size={}x{}",
                fullscreen, width, height);
    return true;
}

bool PlayerApp::LoadSlot(int slot) {
    platform::SetCrashActivity("loading a save");
    m_variablesQuiet = true;  // a loaded value is not news: no variable notices
    HarvestBackgroundSave(true);
    auto snap = m_saves.Load(slot);
    if (!snap) {
        return false;
    }
    const bool fromPreviousGeneration = snap->fromPreviousGeneration;
    const std::string savedContentVersion = snap->contentVersion;
    const std::uint32_t savedSaveVersion = snap->saveVersion;
    m_hudFadeSnap = true;
    // A save made on the story's last screen (before [end] runs, or after it
    // while afterStoryEnd keeps the game on screen) loads back to that screen;
    // reaching the end from there answers afterStoryEnd again. After the story
    // returned to the title there is no game to save (save.open is ignored).
    m_storyEndHandled = false;
    // Any save of this game loads, whichever build wrote it; the position is
    // placed by stable line IDs below.
    auto admitted = progress::AdmitSave(
        std::move(*snap),
        {m_boot.gameId, m_boot.packageFingerprint, m_boot.contentVersion, m_boot.saveVersion},
        m_boot.saveMigrations, [this](const std::string_view asset) {
            return m_runtime.VFS().ReadText(std::string(asset));
        });
    if (!admitted) {
        for (const auto& diagnostic : admitted.Diagnostics()) diag::Emit(diagnostic);
        return false;
    }
    *snap = admitted.TakeValue();
    const bool migrated = snap->contentVersion != savedContentVersion || snap->saveVersion != savedSaveVersion;
    const std::string activeLocaleScript =
        LocaleRuntimeIrPath(m_settings.language);
    const std::string candidateScript =
        m_runtime.VFS().Exists(activeLocaleScript) ? activeLocaleScript
        : !snap->scriptPath.empty() && m_runtime.VFS().Exists(snap->scriptPath)
            ? snap->scriptPath
            : m_script;
    const auto runtimeProgram = m_session->PrepareRuntimeIr(candidateScript);
    if (!runtimeProgram) {
        diag::Emit(diag::Diagnostic{
            .severity = diag::Severity::Error,
            .code = "PXSAVE6112",
            .category = "Persistence.Save",
            .message = "The game's Story could not be prepared for this save",
            .details = candidateScript});
        return false;
    }
    // An update may have removed the saved line, its scene, or media the
    // save shows. The save still loads: by stable line IDs where it can, at
    // the nearest earlier label or scene start where it cannot. A call frame
    // into another script file is placed in that script as it ships now.
    const auto resume = progress::PlaceSaveInProgram(
        *runtimeProgram, *snap, [this](const std::string& script) { return m_session->VM().CompileScript(script); });
    const std::size_t forgottenMedia = progress::ForgetMissingMedia(
        *snap, [this](const std::string_view path) {
            return m_runtime.VFS().Exists(path);
        });
    // The call frames return into the program the save now runs in (a save
    // made in another language than the one shown now).
    for (auto& frame : snap->vm.callStack)
        if (frame.script == snap->vm.scriptPath) frame.script = candidateScript;
    snap->vm.scriptPath = candidateScript;
    RuntimeSession::GameState state;
    state.vm = snap->vm;
    state.dialogue = snap->dialogue;
    state.typedVariables = snap->typedVariables;
    state.stage = snap->stage;
    state.audio = snap->audio;
    state.backlog = snap->backlog;
    state.routes = snap->routes;
    state.timelines = snap->timelines;
    state.animationClips = snap->animationClips;
    state.ui = snap->ui;
    state.playtimeMs = snap->playtimeMs;
    state.runtimeProgram = runtimeProgram;
    state.loadedFromSave = true;
    if (!RelocalizeRuntimeState(state, runtimeProgram, candidateScript,
                                m_langTable, m_session->Variables(), m_settings.language, nullptr,
                                m_session->VM().GetLineFilter())) {
        diag::Emit(diag::Diagnostic{
            .severity = diag::Severity::Error,
            .code = "PXSAVE6114",
            .category = "Persistence.Save",
            .message = "Save Story state cannot be mapped to the active locale",
            .details = candidateScript});
        return false;
    }
    if (!progress::HasConsistentAwaitState(*snap)) {
        diag::Emit(diag::Diagnostic{.severity=diag::Severity::Error,.code="PXSAVE6110",
                                    .category="Persistence.Save",
                                    .message="Save has inconsistent script await state"});
        return false;
    }
    const std::uint64_t restoreNow = m_runtime.GetClock().NowMs();
    auto preparedRuntime = m_session->PrepareRestore(state, restoreNow);
    if (!preparedRuntime) {
        for (const auto& diagnostic : preparedRuntime.Diagnostics())
            diag::Emit(diagnostic);
        return false;
    }
    script::PendingCommandsState previousPending;
    script::PendingActionsState previousActions;
    script::ExtensionStates previousExtensionState;
    const ui::UIRuntimeState previousUi = m_ui.CaptureRuntimeState();
    const auto rollbackPresentation = [this, &previousPending, &previousActions,
                                       &previousExtensionState, &previousUi] {
        if (m_scriptHost) {
            (void)m_scriptHost->RestoreCheckpoint(previousPending, previousActions,
                                                  std::nullopt);
            (void)m_scriptHost->RestoreExtensionState(previousExtensionState);
        }
        (void)m_ui.RestoreRuntimeState(previousUi);
    };
    if (m_scriptHost) {
        previousPending = m_scriptHost->CapturePending();
        previousActions = m_scriptHost->CapturePendingActions();
        auto capturedExtensionState = m_scriptHost->CaptureExtensionState();
        if (!capturedExtensionState) {
            for (const auto& diagnostic : capturedExtensionState.Diagnostics())
                diag::Emit(diagnostic);
            return false;
        }
        previousExtensionState = capturedExtensionState.TakeValue();
        const Status scriptStatus = m_scriptHost->RestoreCheckpoint(
            snap->scriptPending, snap->scriptActions,
            script::CancellationReason::Load, &snap->extensionState);
        if (!scriptStatus) {
            rollbackPresentation();
            return false;
        }
        const Status extensionStatus =
            m_scriptHost->RestoreExtensionState(snap->extensionState);
        if (!extensionStatus) {
            rollbackPresentation();
            return false;
        }
    }
    if (!m_session->CommitRestore(preparedRuntime.TakeValue())) {
        rollbackPresentation();
        return false;
    }
    m_nvlMode = snap->nvlMode;
    RuntimeSession::GameState nvlState = state;
    nvlState.backlog = snap->nvlLines;
    if (RelocalizeRuntimeState(nvlState, runtimeProgram, candidateScript,
                               m_langTable, m_session->Variables(), m_settings.language,
                               &state.backlog, m_session->VM().GetLineFilter()))
        m_nvlLines = std::move(nvlState.backlog);
    else
        m_nvlLines = snap->nvlLines;
    // The rollback steps the save keeps, each placed in this program by its
    // line's stable identity like the save itself. A step whose line is gone
    // is left out: restoring it would run its effects again. Steps from
    // before a save migration are not kept (their state is the old game's).
    m_rollback.clear();
    if (!snap->rollback.empty() && !migrated) {
        const auto saved = progress::RollbackHistory::FromSaved(snap->rollback, runtimeProgram);
        const auto& backlog = m_session->Backlog().Entries();
        auto placed = !saved ? std::nullopt
            : saved->Rewritten([&](progress::SaveSnapshot& step, const progress::RollbackHistory::Step& meta) {
                  return PlaceRollbackStep(step, meta, runtimeProgram, candidateScript, m_langTable,
                                           m_settings.language, backlog, true);
              });
        if (placed) m_rollback = std::move(*placed);
        else PX_LOG_WARN("Slot {}: its rollback steps could not be read; rollback starts at the saved line", slot);
    }
    m_lastBacklogSequence = m_session->Backlog().LastSequence();
    m_playtimeBaseMs = snap->playtimeMs;
    m_playtimeStartedAtMs = m_runtime.GetClock().NowMs();
    m_script = candidateScript;
    m_appState = AppState::Game;
    m_autoMode = m_skipMode = m_hudHidden = false;
    m_textInput.reset();
    (void)m_ui.UpdateUiData("input.visible", Variant(false));
    m_skipDisabled = snap->skipDisabled;
    SetStoryAuto(snap->storyAuto ? std::optional<StoryAuto>(StoryAuto{
        snap->storyAutoSpeedMs, snap->storyAutoWaitMs, snap->storyAutoLocked}) : std::nullopt);
    m_storyHudVisible = true;
    if (m_ui.CurrentRoute() == "hud" || m_ui.CurrentRoute() == "game")
        (void)m_ui.RefreshHUD(DialogueUI());
    if (resume.kind != progress::SaveResumeKind::Exact || forgottenMedia > 0)
        ShowUpdatedSaveNotice(resume.kind, forgottenMedia);
    if (fromPreviousGeneration) ShowPreviousGenerationNotice(true);
    if (m_scriptHost) m_scriptHost->Emit("save.loaded", VariantObject{{"slot", std::to_string(slot)}});
    EmitStateRestored("load");
    PX_LOG_INFO("Loaded slot {}", slot);
    return true;
}

void PlayerApp::RequestQuickLoad() {
    // A quick save still being written counts as there.
    HarvestBackgroundSave(true);
    if (!m_saves.Peek(0).exists) {
        m_ui.ShowSaveNotice(PlayerText("ui.hud.noQuickSave"));
        return;
    }
    RequestConfirm("quickLoad", [this] {
        // After the load, so the HUD it shows is the one that says it.
        if (LoadSlot(0)) m_ui.ShowSaveNotice(PlayerText("ui.hud.quickLoaded"));
        else m_ui.ShowSaveNotice(PlayerText("ui.hud.loadFailed"));
    });
}

void PlayerApp::ShowUpdatedSaveNotice(const progress::SaveResumeKind kind,
                                      const std::size_t forgottenMedia) {
    const char* where = "";
    switch (kind) {
        case progress::SaveResumeKind::Exact: where = "at the saved line"; break;
        case progress::SaveResumeKind::Label: where = "at the nearest earlier label"; break;
        case progress::SaveResumeKind::SceneStart: where = "at the start of the scene"; break;
        case progress::SaveResumeKind::StoryStart: where = "at the start of the story"; break;
        case progress::SaveResumeKind::CallStart: where = "at the subroutine call it was in"; break;
        case progress::SaveResumeKind::NextLine: where = "at the next line"; break;
        case progress::SaveResumeKind::Menu: where = "at the choice"; break;
        case progress::SaveResumeKind::AfterChoice: where = "after the choice"; break;
    }
    diag::Emit(diag::Diagnostic{
        .severity = diag::Severity::Info,
        .code = "PXSAVE6116",
        .category = "Persistence.Save",
        .message = std::string("The game changed since this save; it continues ") + where,
        .details = forgottenMedia == 0
                       ? std::string{}
                       : std::to_string(forgottenMedia) +
                             " image or sound reference(s) the game no longer has were left out"});
    // The Player words it in the locale's language; a project's strings win.
    const char* key = kind == progress::SaveResumeKind::Exact ? "player.saveUpdated"
                                                               : "player.saveResumedEarlier";
    m_ui.ShowNotice(PlayerText(key));
}

void PlayerApp::ShowPreviousGenerationNotice(const bool save) {
    // The Player words it in the locale's language; a project's strings win.
    const char* key = save ? "player.saveRestoredPrevious" : "player.profileRestoredPrevious";
    m_ui.ShowNotice(PlayerText(key));
}

std::optional<progress::SaveSnapshot> PlayerApp::MakeSnapshot(
    bool includeBacklog) {
    progress::SaveSnapshot snap;
    const std::uint64_t now = m_runtime.GetClock().NowMs();
    snap.playtimeMs = m_playtimeBaseMs +
        (now >= m_playtimeStartedAtMs ? now - m_playtimeStartedAtMs : 0);
    const RuntimeSession::GameState state =
        m_session->CaptureState(snap.playtimeMs, includeBacklog);
    snap.gameId = m_boot.gameId;
    snap.packageFingerprint = m_boot.packageFingerprint;
    snap.contentVersion = m_boot.contentVersion;
    snap.saveVersion = m_boot.saveVersion;
    snap.anchor = {m_session->VM().CurrentDocumentId(),
                   m_session->VM().CurrentSourceId(),
                   m_session->VM().CurrentOperationId()};
    snap.runtimeProgram = state.runtimeProgram;
    snap.scriptPath = state.vm.scriptPath;
    snap.pc = m_session->VM().SavePoint();
    snap.chapter = state.vm.chapter;
    snap.bgmPath = state.vm.currentBgm;
    snap.stage = state.stage;
    snap.audio = state.audio;
    snap.typedVariables = state.typedVariables;
    snap.vm = state.vm;
    snap.dialogue = state.dialogue;
    snap.routes = state.routes;
    snap.timelines = state.timelines;
    snap.animationClips = state.animationClips;
    snap.ui = state.ui;
    // The save picker is a transient tool surface. Preserve the exact surface
    // and route stack beneath it (including authored custom routes), rather
    // than serializing its dynamically generated slot controls.
    if (m_ui.CurrentScreen() == ui::GalgameUI::Screen::Save && m_beforeSavePresentation) {
        snap.ui = m_beforeSavePresentation->ui;
        snap.routes = m_beforeSavePresentation->routes;
    }
    if (m_scriptHost) {
        snap.scriptPending = m_scriptHost->CapturePending();
        snap.scriptActions = m_scriptHost->CapturePendingActions();
        auto extensionState = m_scriptHost->CaptureExtensionState();
        if (!extensionState) {
            for (const auto& diagnostic : extensionState.Diagnostics())
                diag::Emit(diagnostic);
            return std::nullopt;
        }
        snap.extensionState = extensionState.TakeValue();
    }
    // A save also keeps the newest rollback steps (player.rollbackStepsInSaves).
    if (includeBacklog) {
        snap.backlog = state.backlog;
        snap.rollback = m_rollback.Saved(m_saveRollbackSteps);
    }
    snap.nvlMode = m_nvlMode;
    snap.nvlLines = m_nvlLines;
    snap.storyAuto = m_storyAuto.has_value();
    if (m_storyAuto) {
        snap.storyAutoSpeedMs = m_storyAuto->textSpeedMs;
        snap.storyAutoWaitMs = m_storyAuto->waitMs;
        snap.storyAutoLocked = m_storyAuto->locked;
    }
    snap.skipDisabled = m_skipDisabled;
    snap.timestamp = static_cast<std::uint64_t>(std::time(nullptr));
    return snap;
}

bool PlayerApp::SaveSlotInBackground(const int slot) {
    diag::FrameProfiler::Instance().Note("save-slot-async");
    HarvestBackgroundSave(true);
    auto captured = MakeSnapshot(/*includeBacklog=*/true);
    if (!captured) return false;
    SDL_Surface* frame =
        graphics::CaptureFrameSurface(m_runtime.Renderer().Handle());
    m_saveWriteSlot = slot;
    m_saveWriteThumbBytes = 0;
    m_saveWrite = m_persistenceWrites.Submit(
        [this, slot, frame, snap = std::move(*captured)]() mutable {
            snap.thumbnailPng = graphics::EncodeThumbnailPng(frame, 256, 144);
            m_saveWriteThumbBytes = snap.thumbnailPng.size();
            return m_saves.Save(slot, snap);
        });
    return true;
}

void PlayerApp::HarvestBackgroundSave(const bool wait) {
    if (!m_saveWrite.valid()) return;
    if (!wait && m_saveWrite.wait_for(std::chrono::seconds(0)) !=
                     std::future_status::ready)
        return;
    const int slot = m_saveWriteSlot;
    const bool announced = std::exchange(m_saveWriteAnnounced, false);
    if (!m_saveWrite.get()) {
        diag::Emit({.severity = diag::Severity::Error, .code = "PXPLAYER6001",
                    .category = "Player.Save",
                    .message = "Could not save slot " + std::to_string(slot)});
        if (announced) m_ui.ShowSaveNotice(PlayerText("ui.hud.saveFailed"));
        return;
    }
    if (m_scriptHost) m_scriptHost->Emit("save.written", VariantObject{{"slot", std::to_string(slot)}});
    PX_LOG_INFO("Saved slot {} (thumb {} bytes)", slot, m_saveWriteThumbBytes);
    // The quick save is on disk: say so (stock text hud.quickSaved).
    if (announced) m_ui.ShowSaveNotice(PlayerText("ui.hud.quickSaved"));
}

bool PlayerApp::SaveSlot(int slot, std::vector<std::uint8_t> thumbnail) {
    diag::FrameProfiler::Instance().Note("save-slot");
    HarvestBackgroundSave(true);
    auto captured = MakeSnapshot(/*includeBacklog=*/true);
    if (!captured) return false;
    captured->thumbnailPng = std::move(thumbnail);
    return WriteSaveSlot(slot, std::move(*captured));
}

bool PlayerApp::WriteSaveSlot(const int slot, progress::SaveSnapshot snap) {
    HarvestBackgroundSave(true);
    if (!m_saves.Save(slot, snap)) {
        diag::Diagnostic d{.severity=diag::Severity::Error,.code="PXPLAYER6001",.category="Player.Save",
                           .message="Could not save slot "+std::to_string(slot)};diag::Emit(d);return false;
    }
    if (m_scriptHost) m_scriptHost->Emit("save.written", VariantObject{{"slot", std::to_string(slot)}});
    PX_LOG_INFO("Saved slot {} (thumb {} bytes)", slot, snap.thumbnailPng.size());
    return true;
}

bool PlayerApp::ApplyRollback(const std::size_t index) {
    m_variablesQuiet = true;
    const auto snapshot = m_rollback.Snapshot(index);
    if (!snapshot) return false;
    const progress::SaveSnapshot& s = *snapshot;
    const std::uint64_t backlogSequence = m_rollback[index].backlogSequence;
    RuntimeSession::GameState state;
    state.vm = s.vm;
    state.dialogue = s.dialogue;
    state.typedVariables = s.typedVariables;
    state.stage = s.stage;
    state.audio = s.audio;
    state.routes = s.routes;
    state.timelines = s.timelines;
    state.animationClips = s.animationClips;
    state.ui = s.ui;
    state.runtimeProgram = s.runtimeProgram;
    state.backlog = m_session->Backlog().Entries();
    const auto rollbackLine = std::ranges::find_if(
        state.backlog, [backlogSequence](const vn::BacklogEntry& line) {
            return line.sequence == backlogSequence;
        });
    if (rollbackLine == state.backlog.end()) return false;
    state.backlog.erase(std::next(rollbackLine), state.backlog.end());
    auto preparedRuntime = m_session->PrepareRestore(
        state, m_runtime.GetClock().NowMs());
    if (!preparedRuntime) {
        for (const auto& diagnostic : preparedRuntime.Diagnostics())
            diag::Emit(diagnostic);
        return false;
    }
    script::PendingCommandsState previousPending;
    script::PendingActionsState previousActions;
    script::ExtensionStates previousExtensionState;
    const ui::UIRuntimeState previousUi = m_ui.CaptureRuntimeState();
    const auto rollbackPresentation = [this, &previousPending, &previousActions,
                                       &previousExtensionState, &previousUi] {
        if (m_scriptHost) {
            (void)m_scriptHost->RestoreCheckpoint(previousPending, previousActions,
                                                  std::nullopt);
            (void)m_scriptHost->RestoreExtensionState(previousExtensionState);
        }
        (void)m_ui.RestoreRuntimeState(previousUi);
    };
    if (m_scriptHost) {
        previousPending = m_scriptHost->CapturePending();
        previousActions = m_scriptHost->CapturePendingActions();
        auto capturedExtensionState = m_scriptHost->CaptureExtensionState();
        if (!capturedExtensionState) return false;
        previousExtensionState = capturedExtensionState.TakeValue();
        const Status scriptStatus = m_scriptHost->RestoreCheckpoint(
            s.scriptPending, s.scriptActions,
            script::CancellationReason::Rollback, &s.extensionState);
        if (!scriptStatus) { rollbackPresentation(); return false; }
        const Status extensionStatus =
            m_scriptHost->RestoreExtensionState(s.extensionState);
        if (!extensionStatus) { rollbackPresentation(); return false; }
    }
    if (!m_session->CommitRestore(preparedRuntime.TakeValue())) {
        rollbackPresentation();
        return false;
    }
    m_nvlMode = s.nvlMode;
    m_nvlLines = s.nvlLines;
    m_lastBacklogSequence = m_session->Backlog().LastSequence();
    m_autoMode = m_skipMode = false;
    m_skipDisabled = s.skipDisabled;
    SetStoryAuto(s.storyAuto ? std::optional<StoryAuto>(StoryAuto{
        s.storyAutoSpeedMs, s.storyAutoWaitMs, s.storyAutoLocked}) : std::nullopt);
    if (m_ui.CurrentRoute() == "hud" || m_ui.CurrentRoute() == "game")
        (void)m_ui.RefreshHUD(DialogueUI());
    EmitStateRestored("rollback");
    return true;
}

void PlayerApp::EmitStateRestored(const std::string_view reason) {
    if (!m_scriptHost) return;
    if (const Status emitted = m_scriptHost->Emit(
            "state.restored", VariantObject{{"reason", std::string(reason)}});
        !emitted)
        for (const auto& diagnostic : emitted.Diagnostics()) diag::Emit(diagnostic);
}

void PlayerApp::RollbackOneLine() {
    // Clicked past the line on screen while what follows it plays (a
    // [perform], a wait, a transition): back to that line, which the player
    // has read, with the stage as it was when it showed. Not after a picked
    // choice (back to the choice) or a line that goes on by itself.
    if (!m_rollback.empty()) {
        const std::size_t newest = m_rollback.size() - 1;
        const auto& step = m_rollback[newest];
        const vn::BacklogEntry* line = m_session->Backlog().Find(step.backlogSequence);
        const auto state = m_session->VM().State();
        if (!step.flowsOn && line && !line->isChoice && state != vn::VMState::WaitingClick &&
            state != vn::VMState::WaitingChoice && state != vn::VMState::Finished) {
            const auto shown = m_rollback.Snapshot(newest);
            if (shown && (shown->vm.pc != m_session->VM().ProgramCounter() ||
                          shown->vm.scriptPath != m_session->VM().CurrentScript())) {
                (void)ApplyRollback(newest);
                return;
            }
        }
    }
    // The newest entry is the step on screen; an [nw] line and what it
    // flowed into are one step (RollbackHistory).
    const auto target = m_rollback.StepBackTarget();
    if (target && ApplyRollback(*target)) m_rollback.StepBack();
}

bool PlayerApp::RollbackToBacklogSequence(const std::uint64_t sequence) {
    const auto index = m_rollback.Find(sequence);
    if (!index) return false;  // line is older than the rollback window
    if (!ApplyRollback(*index)) return false;
    m_rollback.TruncateAfter(*index);
    return true;
}

progress::RollbackHistory::Rewrite PlayerApp::PlaceRollbackStep(
    progress::SaveSnapshot& step, const progress::RollbackHistory::Step& meta,
    const std::shared_ptr<const vn::Program>& program, const std::string& script,
    const std::unordered_map<std::string, std::string>& langTable, const std::string& locale,
    const std::vector<vn::BacklogEntry>& backlog, const bool relocate) {
    using Rewrite = progress::RollbackHistory::Rewrite;
    // Restoring a step keeps the backlog up to its last line, which must be there.
    if (std::ranges::none_of(backlog, [&meta](const vn::BacklogEntry& line) {
            return line.sequence == meta.backlogSequence;
        }))
        return Rewrite::Drop;
    if (relocate) {
        const auto resume = progress::PlaceSaveInProgram(
            *program, step, [this](const std::string& path) { return m_session->VM().CompileScript(path); });
        if (resume.kind != progress::SaveResumeKind::Exact) return Rewrite::Drop;
        (void)progress::ForgetMissingMedia(step, [this](const std::string_view path) {
            return m_runtime.VFS().Exists(path);
        });
        for (auto& frame : step.vm.callStack)
            if (frame.script == step.vm.scriptPath) frame.script = script;
        step.vm.scriptPath = script;
    }
    RuntimeSession::GameState state;
    state.vm = step.vm;
    state.dialogue = step.dialogue;
    state.typedVariables = step.typedVariables;
    state.stage = step.stage;
    state.audio = step.audio;
    state.backlog = step.backlog;
    state.routes = step.routes;
    state.timelines = step.timelines;
    state.animationClips = step.animationClips;
    state.ui = step.ui;
    state.runtimeProgram = step.runtimeProgram;
    // A step keeps no backlog: an [extend]ed message on it is rebuilt from
    // the backlog lines up to its own.
    std::vector<vn::BacklogEntry> history;
    for (const auto& entry : backlog)
        if (entry.sequence <= meta.backlogSequence) history.push_back(entry);
    const Rewrite unplaced = relocate ? Rewrite::Drop : Rewrite::Fail;
    if (!RelocalizeRuntimeState(state, program, script, langTable, m_session->Variables(), locale, &history,
                                m_session->VM().GetLineFilter()))
        return unplaced;
    auto nvl = state;
    nvl.backlog = step.nvlLines;
    if (!RelocalizeRuntimeState(nvl, program, script, langTable, m_session->Variables(), locale, &history,
                                m_session->VM().GetLineFilter()))
        return unplaced;
    step.vm = state.vm;
    step.dialogue = state.dialogue;
    step.backlog = state.backlog;
    step.runtimeProgram = state.runtimeProgram;
    step.scriptPath = script;
    step.pc = state.vm.pc;
    step.nvlLines = std::move(nvl.backlog);
    return Rewrite::Keep;
}

}  // namespace px::player
