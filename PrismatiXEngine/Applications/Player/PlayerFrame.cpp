#include "Applications/Player/PlayerAppInternal.h"

#include "Applications/Player/PlayerSupport.h"

#include "Engine/Graphics/Screenshot.h"
#include "Engine/Diagnostics/FrameProfiler.h"
#include "Engine/Script/ScriptFrameScheduler.h"
#include "Engine/Support/Logger.h"
#include "Engine/Support/Utf8Path.h"
#include "Engine/Text/Typography.h"
#include "Engine/UI/Layout.h"
#include "Engine/UI/Widgets.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <optional>
#include <utility>

namespace px::player {

void PlayerApp::RecordScriptVideoTerminal(const std::uint64_t handle,
                                          std::string status,
                                          std::string error) {
    if (handle == 0) return;
    constexpr std::size_t kRetainedTerminalVideoHandles = 256;
    m_scriptVideoStates[handle] = std::move(status);
    if (error.empty()) m_scriptVideoErrors.erase(handle);
    else m_scriptVideoErrors[handle] = std::move(error);
    m_scriptVideoTerminalOrder.push_back(handle);
    while (m_scriptVideoTerminalOrder.size() > kRetainedTerminalVideoHandles) {
        const std::uint64_t expired = m_scriptVideoTerminalOrder.front();
        m_scriptVideoTerminalOrder.pop_front();
        m_scriptVideoStates.erase(expired);
        m_scriptVideoErrors.erase(expired);
    }
}

bool PlayerApp::VideoFrame(float dt) {
    const auto restorePresentation = [this] {
        if (m_ui.CurrentScreen() != ui::GalgameUI::Screen::Video) return;
        const auto& routes = m_session->Routes();
        const std::string route(routes.CurrentModalRoute().empty()
                                    ? routes.CurrentRoute()
                                    : routes.CurrentModalRoute());
        // Video temporarily replaces the UI surface without changing the
        // route stack. Restore that route before the VM resumes, so subsequent
        // Story commands can still choose a different presentation.
        PresentRoute(route, "video-ended");
        PX_LOG_INFO("Player video presentation restored route={}", route);
    };
    const bool vmWaiting =
        m_session->VM().State() == vn::VMState::WaitingVideo;
    if (!vmWaiting && m_scriptVideoHandle == 0) {
        restorePresentation();
        return false;
    }
    px::Input& input = m_runtime.GetInput();

    if (!m_pendingVideo.empty()) {
        diag::FrameProfiler::Instance().Note("video-open");
        const float volume = static_cast<float>(m_settings.bgmVolume) / 128.0f;
        if (!m_video->OpenAsync(m_pendingVideo, volume)) {
            m_pendingVideo.clear();
            restorePresentation();
            m_session->VM().NotifyVideoDone();
            return false;
        }
        m_pendingVideo.clear();
        // Swallow this frame's input: the click that advanced the script into
        // [video] must not instantly skip the movie.
        int w = 0, h = 0;
        m_runtime.Renderer().GetLogicalSize(w, h);
        m_runtime.Renderer().DrawRect(
            Rect{ 0, 0, static_cast<float>(w), static_cast<float>(h) }, Color{ 0, 0, 0, 255 });
        return true;
    }

    m_video->Update(dt);
    // Text skip (including held Ctrl) waits for movies to finish. Only a
    // fresh advance/cancel action skips a movie that permits manual skipping.
    const bool skipRequested =
        m_videoSkippable &&
        (input.ActionPressed(InputAction::Advance) ||
         input.ActionPressed(InputAction::Cancel));
    if (skipRequested) m_video->Skip();

    const video::PlaybackState state = m_video->State();
    if (state == video::PlaybackState::Finished ||
        state == video::PlaybackState::Stopped ||
        state == video::PlaybackState::Failed ||
        state == video::PlaybackState::Idle) {
        if (m_scriptVideoHandle != 0) {
            std::string status = "stopped";
            if (state == video::PlaybackState::Finished) status = "completed";
            else if (state == video::PlaybackState::Failed) status = "failed";
            RecordScriptVideoTerminal(
                m_scriptVideoHandle, std::move(status),
                state == video::PlaybackState::Failed ? m_video->LastError()
                                                      : std::string{});
            m_scriptVideoHandle = 0;
        }
        m_video->Close();
        restorePresentation();
        if (vmWaiting) m_session->VM().NotifyVideoDone();
        return false;
    }

    int w = 0, h = 0;
    m_runtime.Renderer().GetLogicalSize(w, h);
    m_runtime.Renderer().DrawRect(Rect{ 0, 0, static_cast<float>(w), static_cast<float>(h) },
                                  Color{ 0, 0, 0, 255 });
    m_video->Render(w, h);
    if (m_ui.CurrentScreen() != ui::GalgameUI::Screen::Video) m_ui.ShowVideoOverlay(m_videoSkippable);
    (void)m_ui.Update(input, w, h,dt);
    RenderUIWithScripts();
    return true;
}

void PlayerApp::ProcessScriptSafePoint() {
    // Loads are exclusive: preserving their restored continuation and route
    // state takes precedence over a save requested by the outgoing state.
    if (m_pendingScriptLoad) {
        const int slot = *m_pendingScriptLoad;
        m_pendingScriptLoad.reset();
        (void)LoadSlot(slot);
        return;
    }
    if (m_pendingScriptSave) {
        const int slot = *m_pendingScriptSave;
        m_pendingScriptSave.reset();
        (void)SaveSlot(
            slot, graphics::CaptureThumbnailPng(
                      m_runtime.Renderer().Handle(), 256, 144));
    }
}

void PlayerApp::UpdateScriptScheduler(const float dt) {
    const diag::ScopedFramePhase profiled(diag::FramePhase::Script);
    if (m_scriptHost) {
        script::AdvanceScriptFrame(
            *m_scriptHost, dt,
            [this] { ProcessScriptSafePoint(); },
            [this] {
                if (m_session->VM().State() == vn::VMState::WaitingExternal)
                    m_session->VM().NotifyExternalDone();
            });
        return;
    }
    ProcessScriptSafePoint();
}

void PlayerApp::GameFrame(float dt, std::uint64_t now) {
    px::Input& input = m_runtime.GetInput();

    if (m_dialog && m_session->Routes().CurrentModalRoute().empty()) {
        // A confirmation is modal: only its own buttons, Escape and a right
        // click answer it, and the story waits behind it.
        if (input.RightClick() || input.KeyPressed(SDL_SCANCODE_ESCAPE))
            HandleUIAction({"dialog.cancel", {}});
        if (m_ui.CurrentScreen() == ui::GalgameUI::Screen::HUD)
            m_ui.RefreshHUD(DialogueUI());
        int dialogW = 0, dialogH = 0;
        m_runtime.Renderer().GetLogicalSize(dialogW, dialogH);
        (void)m_ui.Update(input, dialogW, dialogH, dt);
        RenderStageWithScripts();
        RenderUIWithScripts();
        return;
    }

    // A locked [auto on lock=true] section plays by itself: no input, no menus.
    const bool locked = m_storyAuto && m_storyAuto->locked;
    if (m_dialog == std::nullopt && !locked) {
        if (input.ActionPressed(InputAction::QuickLoad))
            RequestQuickLoad();
        else if (input.ActionPressed(InputAction::QuickSave))
            RequestConfirm("quickSave", [this] { m_saveRequested = true; });
    }
    if (!locked && input.ActionPressed(InputAction::OpenSave)) m_pendingSaveScreen = true;

    // Mode toggles (KAG conventions: A=auto, S=skip toggle, Ctrl=skip held).
    if (!locked && !m_storyAuto && input.ActionPressed(InputAction::ToggleAuto)) {
        m_autoMode = !m_autoMode;
        if (m_autoMode) m_skipMode = false;
    }
    if (!locked && !m_skipDisabled && input.ActionPressed(InputAction::ToggleSkip)) {
        m_skipMode = !m_skipMode;
        if (m_skipMode) m_autoMode = m_storyAuto.has_value();
    }
    if (!locked && input.ActionPressed(InputAction::Backlog)) {
        OpenScreen("backlog");
        return;
    }
    if (!locked && input.ActionPressed(InputAction::Rollback)) {
        RollbackOneLine();
    }
    // A right click hides the message window unless player.navigation asks
    // for nothing or for a menu instead.
    const bool rightClickHides = m_navigation.RightClickHidesHud();
    if (!locked && m_storyHudVisible &&
        ((rightClickHides && input.RightClick()) || input.ActionPressed(InputAction::ToggleUi))) {
        m_hudHidden = !m_hudHidden;
    }
    if (!locked && !m_textInput && input.RightClick() &&
        m_navigation.gameRightClick.kind == NavigationTarget::Kind::Route) {
        OpenScreen(m_navigation.gameRightClick.route);
        return;
    }

    const auto syncChoiceTexts = [this] {
        m_choiceTexts.clear();
        if (m_session->VM().State() == vn::VMState::WaitingChoice) {
            for (const auto& choice : m_session->VM().Choices())
                m_choiceTexts.push_back(choice.text);
            // Choices live on the message window, so they bring it back.
            m_storyHudVisible = true;
            m_hudHidden = false;
            if (!m_choiceWasPending) {
                // Config: keep skipping/auto-reading after the choice is made.
                m_resumeSkipAfterChoice = m_skipMode && m_keepSkipAfterChoice;
                m_resumeAutoAfterChoice = m_autoMode && m_keepAutoAfterChoice;
            }
            m_choiceWasPending = true;
            // A choice ends a Story auto section (Artemis autoskip_stop), so a
            // locked one can never leave the choice unanswerable.
            if (m_storyAuto) SetStoryAuto(std::nullopt);
            m_skipMode = false;  // Skip always stops at choices.
            m_autoMode = false;
        } else if (m_choiceWasPending) {
            m_choiceWasPending = false;
            if (m_resumeSkipAfterChoice) m_skipMode = true;
            else if (m_resumeAutoAfterChoice) m_autoMode = true;
            m_resumeSkipAfterChoice = m_resumeAutoAfterChoice = false;
        }
    };
    syncChoiceTexts();

    // Enter/Space advance like a click (KAG convention). Alt+Enter stays the
    // fullscreen toggle handled in MainLoop.
    const bool advanceKey =
        input.ActionPressed(InputAction::Advance) &&
        !input.KeyDown(SDL_SCANCODE_LALT) &&
        !input.KeyDown(SDL_SCANCODE_RALT);
    const bool nonKeyboardAdvance =
        input.ActionPressedWithoutKeyboard(InputAction::Advance);
    const auto advanceDialogue = [this] {
        // A click at a [w] inside the line keeps its voice playing.
        if (!m_settings.continueVoiceOnAdvance &&
            m_session->VM().State() == vn::VMState::WaitingClick &&
            m_session->Dialogue().Finished() && !m_session->Dialogue().Held())
            m_runtime.Audio().StopVoice();
        const std::uint64_t started = SDL_GetTicksNS();
        m_session->Advance();
        if (const std::uint64_t ms = (SDL_GetTicksNS() - started) / 1'000'000;
            ms >= 4 && diag::FrameProfiler::Instance().Enabled())
            diag::FrameProfiler::Instance().Note("advance:" + std::to_string(ms) + "ms");
    };

    bool advancedByClick = false;
    // A Story [link] under the pointer lights up.
    (void)m_ui.HoverTextLink({input.MouseX(), input.MouseY()});
    // A click on a Story [link] in the message follows it instead of going on.
    const auto followedLink = [this, &input]() {
        if (!input.LeftClick()) return false;
        const std::string link = m_ui.TextLinkAt({input.MouseX(), input.MouseY()});
        if (link.empty()) return false;
        ActivateTextLink(link);
        return true;
    };
    if (locked) {
        // Keep the presentation current; the section advances by itself.
        if (m_ui.CurrentScreen() == ui::GalgameUI::Screen::HUD)
            m_ui.RefreshHUD(DialogueUI());
    } else if (!m_storyHudVisible && m_session->Routes().CurrentModalRoute().empty()) {
        if ((input.LeftClick() || advanceKey || nonKeyboardAdvance) &&
            m_session->VM().State() != vn::VMState::WaitingChoice) {
            advanceDialogue();
            advancedByClick = true;
            // A Story-driven auto section keeps reading after a click.
            m_autoMode = m_storyAuto.has_value();
            m_skipMode = false;
        }
    } else if (m_hudHidden) {
        if (input.LeftClick() || advanceKey || nonKeyboardAdvance) m_hudHidden = false;
    } else {
        // A modal may have replaced the HUD since the previous frame. Keep
        // its authored scene installed while still updating dialogue when the
        // HUD itself is active.
        if (m_ui.CurrentScreen() == ui::GalgameUI::Screen::HUD)
            m_ui.RefreshHUD(DialogueUI());
        int uiW = 0, uiH = 0; m_runtime.Renderer().GetLogicalSize(uiW, uiH);
        const bool uiConsumed = m_ui.Update(input, uiW, uiH,dt);
        // UI actions may select a branch synchronously. Do not render the
        // previous choice snapshot for the remainder of this frame.
        syncChoiceTexts();
        if (!m_session->Routes().CurrentModalRoute().empty()) {
            RenderStageWithScripts();
            AfterStageDrawn();
            RenderUIWithScripts();
            return;
        }
        if (!uiConsumed && !m_textInput && followedLink()) {
            advancedByClick = true;
        } else if (!uiConsumed && !m_textInput && (input.LeftClick() || advanceKey || nonKeyboardAdvance) &&
               m_session->VM().State() != vn::VMState::WaitingChoice) {
            advanceDialogue();
            advancedByClick = true;
            m_autoMode = m_storyAuto.has_value();
            m_skipMode = false;
        }
    }

    // Skip-read-only (既讀スキップ): S-toggle skip stops at unread text;
    // holding Ctrl always force-skips.
    const bool ctrlSkip = input.KeyDown(SDL_SCANCODE_LCTRL) || input.KeyDown(SDL_SCANCODE_RCTRL);
    if (m_skipMode && m_settings.skipReadOnly && !m_session->VM().CurrentLineSeen()) {
        m_skipMode = false;
    }
    const bool skipping = !locked && !m_skipDisabled && (m_skipMode || ctrlSkip);
    m_session->VM().SetFastForward(skipping);
    // Skip passes over a Story command that holds the Story: the command's
    // handler is cancelled ("skip") and the Story moves on.
    if (skipping && m_scriptHost &&
        m_session->VM().State() == vn::VMState::WaitingExternal &&
        m_scriptHost->CancelPendingCommands(script::CancellationReason::Skip) &&
        !m_scriptHost->HasPendingCommand() && !m_scriptHost->HasPendingAction())
        m_session->VM().NotifyExternalDone();
    const auto skippableWait = [this] {
        return m_session->VM().State() == vn::VMState::WaitingClick ||
               m_session->VM().State() == vn::VMState::WaitingTimer;
    };
    if (skipping && !advancedByClick && skippableWait()) {
        // Skip is not bound to one line per displayed frame. Advance through
        // as many lines as fit a small slice of the frame; only the last one
        // is ever presented, and fast-forward keeps voices and transitions
        // from being started for lines nobody sees.
        constexpr int kMaxSkipLinesPerFrame = 12;
        constexpr std::uint64_t kSkipBudgetNs = 4'000'000;
        const diag::ScopedFramePhase profiled(diag::FramePhase::Logic);
        const std::uint64_t skipStart = SDL_GetTicksNS();
        for (int line = 0; line < kMaxSkipLinesPerFrame; ++line) {
            if (!m_session->Dialogue().Finished()) m_session->Dialogue().ShowAll();
            advanceDialogue();
            // Each skipped line is its own rollback step.
            RecordStorySteps();
            if (!skippableWait() ||
                !m_session->Routes().CurrentModalRoute().empty() ||
                SDL_GetTicksNS() - skipStart >= kSkipBudgetNs)
                break;
            if (!ctrlSkip && m_settings.skipReadOnly &&
                !m_session->VM().CurrentLineSeen()) {
                m_skipMode = false;
                break;
            }
        }
        m_autoTimerStart = 0;
    } else if (m_autoMode && m_session->VM().State() == vn::VMState::WaitingClick &&
               m_session->Dialogue().Finished()) {
        if (m_autoTimerStart == 0) {
            m_autoTimerStart = now;
        } else if (now - m_autoTimerStart >= static_cast<std::uint64_t>(std::max(0,
                       m_storyAuto && m_storyAuto->waitMs >= 0 ? m_storyAuto->waitMs
                                                               : m_settings.autoWaitMs))) {
            advanceDialogue();
            m_autoTimerStart = 0;
        }
    } else {
        m_autoTimerStart = 0;
    }

    {
        const diag::ScopedFramePhase profiled(diag::FramePhase::Logic);
        // A timed choice counts down here only: menus, the backlog and
        // dialogs return before this, so they pause it.
        m_session->VM().SetChoiceTimeoutsEnabled(m_settings.timedChoices);
        // A player who switches away does not come back to a choice made
        // for them: the countdown holds while the window is unfocused and
        // while a mobile app is in the background.
        m_session->VM().SetChoiceTimeoutHeld(
            (m_runtime.GetWindow().Presence() != platform::WindowPresence::Focused && !m_qaAssumeFocused) ||
            m_runtime.Lifecycle().Suspended());
        m_session->Update(now, dt, m_runtime.GetClock().RealDeltaSeconds());
        if (m_dev && m_dev->StoryDebuggerIfAny()) m_dev->StoryDebuggerIfAny()->Poll();
    }
    // What the music bus plays, also a queued track it went on to: a track
    // counts as heard for the music room once it plays.
    const std::string& playingBgm = m_runtime.Audio().CurrentMusicPath();
    const std::string& storyBgm = playingBgm.empty() ? m_session->VM().CurrentBgm() : playingBgm;
    if (storyBgm != m_lastStoryBgm) {
        m_lastStoryBgm = storyBgm;
        if (!storyBgm.empty() &&
            std::ranges::find(m_musicTracks, storyBgm) != m_musicTracks.end()) {
            const std::string id = px::PathStemUtf8(storyBgm);
            if (m_profile.UnlockMusic(id)) {
                (void)m_ui.UpdateUiData("musicUnlocked." + id, Variant(true));
                MarkProfileDirty(true);
            }
        }
    }
    syncChoiceTexts();

    // A Story that stopped itself (PXRUNTIME7311) says so on screen in a
    // development or QA game, where the author is the one playing: what, the
    // line to look at and what to do, instead of an empty message window.
    const auto& stop = m_session->VM().LastStop();
    const bool stoppedHere = (m_qa != nullptr || m_boot.development) && stop &&
                             stop->serial != m_shownStorySerial &&
                             m_session->VM().State() == vn::VMState::Finished;
    if (stoppedHere) {
        m_shownStorySerial = stop->serial;
        m_storyEndHandled = true;
        m_storyHudVisible = true;
        const std::string where = stop->path.empty() ? std::string{}
            : "  (" + stop->path + (stop->line > 0 ? ":" + std::to_string(stop->line) : std::string{}) + ")";
        // Shown as written: `[break]` in the advice is text, not a tag.
        std::string shown = stop->message + where + "\n" + stop->details;
        for (std::size_t at = shown.find('['); at != std::string::npos; at = shown.find('[', at + 2))
            shown.insert(at, 1, '[');
        m_session->Dialogue().SetText(stop->code, shown, 0, {255, 220, 200, 255}, {0, 0, 0, 255});
        PX_LOG_ERROR("Story stopped: {} {}{}", stop->code, stop->message, where);
    }

    // The Story reached its end: player.navigation.afterStoryEnd decides what
    // follows (by default the title).
    if (m_session->VM().State() != vn::VMState::Finished) {
        m_storyEndHandled = false;
    } else if (!m_storyEndHandled) {
        m_storyEndHandled = true;
        if (FollowStoryEnd()) {
            if (m_appState == AppState::Game) RenderStageWithScripts();
            RenderUIWithScripts();
            return;
        }
    }

    PublishCollectionVariables(false);
    RecordStorySteps();

    RenderStageWithScripts();

    // Autosave once per choice prompt; the stage is rendered, so the thumbnail
    // shows the scene the player was deciding on.
    if (m_session->VM().State() == vn::VMState::WaitingChoice) {
        if (!m_autoSavedChoice) {
            SaveSlotInBackground(kAutoSaveSlot);
            m_autoSavedChoice = true;
        }
    } else {
        m_autoSavedChoice = false;
    }

    AfterStageDrawn();

    PublishDock();
    const bool hudWanted = (m_storyHudVisible && !m_hudHidden) ||
                           !m_session->Routes().CurrentModalRoute().empty();
    {
        const float target = hudWanted ? 1.0f : 0.0f;
        if (m_hudFadeSnap || !m_uiEffects || m_hudFadeSeconds <= 0.0f) {
            m_hudFade = target;
            m_hudFadeSnap = false;
        } else {
            const float step = std::min(dt, 1.0f / 30.0f) / m_hudFadeSeconds;
            m_hudFade += std::clamp(target - m_hudFade, -step, step);
        }
        if (m_hudFade == target) m_hudFadeSeconds = kHudFadeSeconds;
    }
    if (hudWanted || m_hudFade > 0.001f) {
        // Opening Save above changes the active surface during this frame.
        // RefreshHUD installs HUD when another screen is active, so doing it
        // unconditionally immediately erased the menu the player just opened.
        if (m_ui.CurrentScreen() == ui::GalgameUI::Screen::HUD)
            m_ui.RefreshHUD(DialogueUI());
        RenderUIWithScripts(m_hudFade);
    }

}

void PlayerApp::AfterStageDrawn() {
    if (m_saveRequested) {
        m_saveRequested = false;
        // A quick save says so once it is on disk (HarvestBackgroundSave).
        if (SaveSlotInBackground(0)) m_saveWriteAnnounced = true;
        else m_ui.ShowSaveNotice(PlayerText("ui.hud.saveFailed"));
    }
    if (m_pendingSaveScreen) {
        m_pendingSaveScreen = false;
        m_menuThumb = graphics::CaptureThumbnailPng(m_runtime.Renderer().Handle(), 256, 144);
        m_slotSaveMode = true;
        m_saveScreenThumbTaken = true;
        OpenScreen("save");
    }
}

// New dialogue lines feed the NVL page and the rollback ring. Called after
// every line skip or a QA advance passes, not only once a frame: each line
// is its own rollback step however many lines one frame goes through.
void PlayerApp::RecordStorySteps() {
    // A caption ([caption]) is read aloud as it appears, like a line.
    if (const auto dressing = m_session->Stage().Dressing(); dressing.caption != m_spokenCaption) {
        m_spokenCaption = dressing.caption;
        if (m_settings.selfVoicing && !m_spokenCaption.empty() && !m_session->VM().FastForward())
            m_speech.Speak(text::ParseRubyMarkup(m_spokenCaption).plain);
    }
    const std::uint64_t backlogSequence = m_session->Backlog().LastSequence();
    if (backlogSequence <= m_lastBacklogSequence) return;
    m_storyHudVisible = true;
    const vn::BacklogEntry* latestEntry = nullptr;
    const vn::BacklogEntry* firstEntry = nullptr;
    for (const vn::BacklogEntry& e : m_session->Backlog().EntriesAfter(m_lastBacklogSequence)) {
        latestEntry = &e;
        if (!firstEntry) firstEntry = &e;
        if (m_nvlMode && !e.isChoice && e.continues && !m_nvlLines.empty()) {
            // An [extend] line goes on in the page's last line; it is
            // kept as its own part, so a language switch can rebuild it.
            m_nvlLines.push_back(e);
        } else if (m_nvlMode && !e.isChoice) {
            // A line that no longer fits the page starts the next one.
            std::vector<std::string> page;
            for (const auto& line : NvlPageLines(m_nvlLines)) page.push_back(NvlLineText(line.speaker, line.text));
            page.push_back(NvlLineText(e.speaker, e.text));
            if (!m_nvlLines.empty() && !m_ui.NvlPageFits(page)) m_nvlLines.clear();
            m_nvlLines.push_back(e);
        }
        if (m_settings.selfVoicing && !e.isChoice && !m_session->VM().FastForward())
            m_speech.Speak(e.speaker.empty() ? e.text : e.speaker + ". " + e.text);
    }
    if (latestEntry) {
        const diag::ScopedFramePhase profiled(diag::FramePhase::Logic);
        diag::FrameProfiler::Instance().Note("rollback-snapshot");
        if (auto snapshot = MakeSnapshot(/*includeBacklog=*/false)) {
            // A line that goes on by itself ([nw]) is one step with the
            // line it flows into (RollbackHistory).
            const bool flowsOn = snapshot->dialogue.state.advanceAtEnd;
            // A step holding state a save cannot keep is no step.
            if (!m_rollback.Record(*snapshot, firstEntry->sequence, latestEntry->sequence, flowsOn,
                                   !firstEntry->isChoice))
                PX_LOG_DEBUG("Rollback step not kept at backlog line {}", latestEntry->sequence);
        }
    }
    m_lastBacklogSequence = backlogSequence;
}

}  // namespace px::player
