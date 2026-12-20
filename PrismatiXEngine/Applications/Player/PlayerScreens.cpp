#include "Applications/Player/PlayerAppInternal.h"

#include "Applications/Player/PlayerSupport.h"
#include "Applications/Player/PlayerControls.h"

#include "Engine/Diagnostics/Diagnostic.h"
#include "Engine/Diagnostics/FrameProfiler.h"
#include "Engine/Support/Logger.h"
#include "Engine/UI/Layout.h"
#include "Engine/UI/Widgets.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <set>
#include <utility>

namespace px::player {

const std::string& PlayerApp::TitleBgmPath() const {
    static const std::string none;
    const auto* path = progress::FirstMatchingChoice(m_titleBgmRules, ProfileFlags());
    return path ? *path : none;
}

progress::ProfileFlagReader PlayerApp::ProfileFlags() const {
    return [this](const std::string& name) { return m_profile.Variable(name); };
}

// player.profileUiData: title-screen states and the like, recomputed from
// the global profile whenever the title is shown.
void PlayerApp::RefreshTitleProgressUi() {
    const auto flags = ProfileFlags();
    for (const auto& datum : m_profileUiData) {
        const std::int64_t value = datum.Evaluate(flags);
        if (datum.condition) {
            (void)m_ui.UpdateUiData(datum.key, Variant(value != 0));
            continue;
        }
        (void)m_ui.UpdateUiData(datum.key, Variant(value));
        for (const std::int64_t candidate : datum.Values())
            (void)m_ui.UpdateUiData(datum.key + ".is" + std::to_string(candidate),
                                    Variant(candidate == value));
    }
}

void PlayerApp::PlayUiControlSound(const ui::Control& control, const bool show) {
    const ui::Control::Sound& sound = show ? control.ShowSound() : control.HideSound();
    // Variants replace the path; one available file is picked each time.
    std::vector<std::string> available;
    for (const auto& variant : sound.variants)
        if (const auto safe = SafeVfsRelativePath(variant); safe && m_runtime.VFS().Exists(*safe))
            available.push_back(*safe);
    std::string path;
    if (!available.empty()) {
        const auto tick = std::chrono::steady_clock::now().time_since_epoch().count();
        path = available[static_cast<std::size_t>(tick) % available.size()];
    } else if (!sound.path.empty()) {
        if (const auto safe = SafeVfsRelativePath(sound.path); safe && m_runtime.VFS().Exists(*safe))
            path = *safe;
    }
    const char* phase = show ? "show" : "hide";
    if (path.empty()) {
        PX_LOG_WARN("Player UI {} sound is missing control={} path={}", phase, control.Name(),
                    sound.path.empty() && !sound.variants.empty() ? sound.variants.front() : sound.path);
        return;
    }
    m_runtime.Audio().PlaySE(path, sound.volume);
    const float after = control.VisibleSeconds();
    PX_LOG_INFO("Player UI {} sound path={} control={} after={:.3f}s", phase, path, control.Name(), after);
    m_uiSoundsPlayed.push_back({phase, path, control.Name(), after});
    while (m_uiSoundsPlayed.size() > 32) m_uiSoundsPlayed.pop_front();
}

void PlayerApp::OpenScreen(const std::string& route) {
    // Slot pages list files on disk; a pending autosave must land first.
    HarvestBackgroundSave(true);
    std::string target=route;if(target=="saveload")target="load";
    // However the Save screen is reached (its action, screen.open, a key, a
    // right click, the Load screen's tab), its thumbnail is the Stage of the
    // next frame (AfterStageDrawn), never one left from an earlier visit.
    if (target == "save" && m_appState == AppState::Game &&
        !std::exchange(m_saveScreenThumbTaken, false)) {
        m_pendingSaveScreen = true;
        return;
    }
    const auto current = m_session->Routes().CurrentModalRoute();
    const auto extraMode = [](const std::string_view value) {
        return value == "gallery" || value == "replay" || value == "music";
    };
    if (extraMode(target) && extraMode(current)) {
        if (current == target) return;
        if (current == "music" && m_musicTrackSelected && !TitleBgmPath().empty()) {
            m_runtime.Audio().PlayBGM(TitleBgmPath(), true, 300);
            m_musicTrackSelected = false;
        }
        if (!m_session->Routes().CloseModal()) return;
    }
    if ((target == "save" || target == "load") &&
        (current == "save" || current == "load") && current != target) {
        if (!m_session->Routes().CloseModal()) return;
    }
    if (target == "replay") {
        m_replayPage = 1;
        for (int page = 1; page <= 4; ++page)
            (void)m_ui.UpdateUiData("replay.page" + std::to_string(page),
                                    Variant(page == 1));
    }
    if (target == "save" || target == "load") {
        // A copy, move, comment edit or delete mode does not outlive its screen.
        m_slotOperation.reset();
        m_saveDeleteMode = false;
        (void)m_ui.UpdateUiData("saveLoad.deleteMode", Variant(false));
        if (m_commentSlot) FinishSlotComment(false);
        for (const char* field : {"visible", "copy", "move"})
            (void)m_ui.UpdateUiData(std::string("saveLoad.pending.") + field, Variant(false));
        (void)m_ui.UpdateUiData("saveLoad.error.visible", Variant(false));
        for (int page = 1; page <= m_savePages; ++page)
            (void)m_ui.UpdateUiData("saveLoad.page" + std::to_string(page),
                                    Variant(page == m_saveLoadPage));
    }
    if (target == "settings" && m_boot.routeScenes.contains("settings")) {
        for (int page = 1; page <= 4; ++page)
            (void)m_ui.UpdateUiData("settings.page" + std::to_string(page),
                                    Variant(page == m_settingsPage));
    }
    if (target == "save" && m_ui.CurrentScreen() != ui::GalgameUI::Screen::Save)
        m_beforeSavePresentation = SavePresentationState{
            m_ui.CaptureRuntimeState(), m_session->Routes().CaptureState()};
    const Status routed = m_session->Routes().ShowModal(target);
    if (!routed) {
        for (const auto& diagnostic : routed.Diagnostics())
            diag::Emit(diagnostic);
        return;
    }
}

void PlayerApp::BeginRouteVisualPreload(const std::string_view route) {
    if (m_routePreloadBatch) {
        (void)m_runtime.Assets().CancelTexturePreload(m_routePreloadBatch);
        m_routePreloadBatch = 0;
        m_routePreloadEffect = 0;
    }
    if (m_routePreloadHold) {
        m_runtime.Renderer().EndPresentationHold();
        m_routePreloadHold = false;
    }
    m_routePreloadPaths.clear();
    const auto& transition = m_session->Routes().ActiveTransition();
    if (!transition)
        m_routePreloadHold = m_runtime.Renderer().BeginPresentationHold();
    if (!m_boot.routeScenes.contains(std::string(route))) return;
    auto images = m_ui.RouteImageDependencies(route);
    if (!images) {
        for (const auto& diagnostic : images.Diagnostics()) diag::Emit(diagnostic);
        return;
    }
    m_routePreloadPaths = images.TakeValue();
}

void PlayerApp::FinishRouteVisualPreload(const std::string_view route) {
    const auto& transition = m_session->Routes().ActiveTransition();
    if (!transition && !m_routePreloadHold) return;
    int width = 0, height = 0;
    m_runtime.Renderer().GetLogicalSize(width, height);
    px::Input neutral;
    neutral.InjectFrame(-1000.0f, -1000.0f, false);
    (void)m_ui.Update(neutral, width, height, 0.0f);
    auto mounted = m_ui.MountedImageDependencies();
    m_routePreloadPaths.insert(m_routePreloadPaths.end(),
                               mounted.begin(), mounted.end());
    std::set<std::string> seen;
    std::erase_if(m_routePreloadPaths, [&seen](const std::string& path) {
        return path.empty() || !seen.insert(path).second;
    });
    if (m_routePreloadPaths.empty()) {
        if (m_routePreloadHold) {
            m_runtime.Renderer().EndPresentationHold();
            m_routePreloadHold = false;
        }
        return;
    }
    std::vector<graphics::AssetPreloadRequest> requests;
    requests.reserve(m_routePreloadPaths.size());
    for (const auto& path : m_routePreloadPaths)
        requests.push_back({path, graphics::AssetPreloadPriority::Critical});
    m_routePreloadPaths.clear();
    const auto batch = m_runtime.Assets().BeginTexturePreload(std::move(requests));
    const auto progress = m_runtime.Assets().TexturePreloadProgress(batch);
    if (progress.Finished()) {
        if (m_routePreloadHold) {
            m_runtime.Renderer().EndPresentationHold();
            m_routePreloadHold = false;
        }
        return;
    }
    if (transition &&
        !m_runtime.Renderer().PauseScreenEffect(transition->handle, true))
        return;
    m_routePreloadBatch = batch;
    m_routePreloadEffect = transition ? transition->handle : 0;
    PX_LOG_INFO("Player route visuals preloading route={} images={}",
                route, progress.total);
}

void PlayerApp::UpdateRouteVisualPreload() {
    // A transition into the game reveals the Stage: it starts once the
    // Stage's pictures are decoded, never revealing one partway through.
    auto& renderer = m_runtime.Renderer();
    if (m_stageHoldEffect != 0) {
        constexpr std::uint64_t kMaxHoldNs = 3'000'000'000ull;
        if (!renderer.ScreenEffectPlaying(m_stageHoldEffect) || m_session->Stage().IncomingImagesSettled() ||
            SDL_GetTicksNS() - m_stageHoldSinceNs >= kMaxHoldNs) {
            if (!m_routePreloadBatch || m_routePreloadEffect != m_stageHoldEffect)
                (void)renderer.PauseScreenEffect(m_stageHoldEffect, false);
            m_stageHoldEffect = 0;
        }
    } else if (const auto& transition = m_session->Routes().ActiveTransition();
               transition && m_appState == AppState::Game && renderer.ScreenEffectPlaying(transition->handle)) {
        const auto active = renderer.ActiveScreenEffect();
        if (active && active->handle == transition->handle && active->elapsedSeconds <= 0.0f &&
            !m_session->Stage().IncomingImagesSettled() && renderer.PauseScreenEffect(transition->handle, true)) {
            m_stageHoldEffect = transition->handle;
            m_stageHoldSinceNs = SDL_GetTicksNS();
        }
    }
    if (!m_routePreloadBatch) return;
    if ((m_routePreloadEffect &&
         !m_runtime.Renderer().ScreenEffectPlaying(m_routePreloadEffect)) ||
        (m_routePreloadHold &&
         !m_runtime.Renderer().PresentationHoldActive())) {
        (void)m_runtime.Assets().CancelTexturePreload(m_routePreloadBatch);
        m_routePreloadBatch = 0;
        m_routePreloadEffect = 0;
        m_routePreloadHold = false;
        return;
    }
    const auto progress = m_runtime.Assets().TexturePreloadProgress(m_routePreloadBatch);
    if (progress.valid && !progress.Finished()) return;
    if (m_routePreloadEffect && m_routePreloadEffect != m_stageHoldEffect)
        (void)m_runtime.Renderer().PauseScreenEffect(m_routePreloadEffect, false);
    if (m_routePreloadHold) m_runtime.Renderer().EndPresentationHold();
    PX_LOG_INFO("Player route visuals ready loaded={} failed={}",
                progress.succeeded, progress.failed);
    m_routePreloadBatch = 0;
    m_routePreloadEffect = 0;
    m_routePreloadHold = false;
}

void PlayerApp::PresentRoute(const std::string& route,
                             const std::string& /*operation*/) {
    std::string target=route;if(target=="saveload")target="load";
    // A screen the Story opens right after [chapter] binds its title.
    if (m_appState == AppState::Game) m_ui.PublishChapterTitle(m_session->VM().Chapter());
    BeginRouteVisualPreload(target);
    (void)m_ui.SetTitleConfirmation(false);
    m_pendingSystemPrompt = ui::GalgameUI::SystemPrompt::None;
    (void)m_ui.SetSystemConfirmation(m_pendingSystemPrompt);
    m_pendingSaveLoadSlot.reset();
    const auto present = [this](const Status& status) {
        if (status) return true;
        for (const auto& diagnostic : status.Diagnostics()) diag::Emit(diagnostic);
        m_quitRequested = true;
        return false;
    };
    if (target == "gallery") {
        auto items = GalleryItems();
        const auto unlocked = static_cast<std::size_t>(std::count_if(
            items.begin(), items.end(), [](const ui::GalgameItem& item) {
                return !item.disabled;
            }));
        const Status status = m_ui.ShowGallery(std::move(items));
        if (!present(status)) return;
        PX_LOG_INFO(
            "Player gallery presented total={} unlocked={} base={} modal={} ui={}",
            m_catalog.Gallery().size(), unlocked,
            m_session->Routes().CurrentRoute(),
            m_session->Routes().CurrentModalRoute(), m_ui.CurrentRoute());
    }
    else if (target == "save") (void)present(m_ui.ShowSaveLoad(true, SaveItems(true)));
    else if (target == "load") (void)present(m_ui.ShowSaveLoad(false, SaveItems(false)));
    else if (target == "settings") (void)present(m_ui.ShowSettings(SettingsUI()));
    else if (target == "backlog")
        (void)present(m_ui.ShowBacklog(BacklogEntries(), BacklogItems()));
    else if (target == "licenses")
        (void)present(m_ui.ShowLicenses(LicenseLines()));
    else if (target == "title") {
        const bool fromBootSplash = m_appState == AppState::BootSplash;
        m_appState = AppState::Title;
        if (!present(m_ui.ShowTitle())) return;
        // Initial boot starts the title music after its visual preload. Every
        // later return must restore it, including returns from a game menu or
        // from a Music screen that selected a different track.
        if (!fromBootSplash && !TitleBgmPath().empty()) {
            const auto music = m_runtime.Audio().CaptureState().music;
            if (!music.playing || music.path != TitleBgmPath())
                (void)m_runtime.Audio().PlayBGM(TitleBgmPath(), true, 300);
            m_musicTrackSelected = false;
        }
        if (!m_titleVoices.empty()) {
            const auto tick = std::chrono::steady_clock::now()
                .time_since_epoch().count();
            const std::string& voice = m_titleVoices[
                static_cast<std::size_t>(tick) % m_titleVoices.size()];
            m_runtime.Audio().PlayVoice(voice);
            PX_LOG_INFO("Player title system voice started path={}", voice);
        }
    }
    else if (target == "hud" || target == "game") { m_appState = AppState::Game; (void)present(m_ui.ShowHUD(DialogueUI())); }
    else {
        if (!present(m_ui.ShowRoute(target))) return;
        if (target == "flowchart" || target.starts_with("flowchart-")) {
            if (auto* jump = FindUiControlNamed<ui::Button>(
                    m_ui.Root(), "scenejumpButton"))
                jump->SetEnabled(!m_selectedFlowEntry.empty());
        }
        if (target == "music" || target == "extra") {
            if (auto* volume = FindUiControlNamed<ui::Slider>(
                    m_ui.Root(), "MusicVolume")) {
                volume->SetRange(0, 128, 4);
                volume->SetValue(m_settings.bgmVolume);
                volume->SetOnChanged([this](const double value) {
                    m_settings.bgmVolume = std::clamp(
                        static_cast<int>(std::lround(value)), 0, 128);
                    m_runtime.Audio().SetBGMVolume(m_settings.bgmVolume);
                });
            }
        }
    }
    if (!m_quitRequested) FinishRouteVisualPreload(target);
}

void PlayerApp::RenderStageWithScripts() {
    const diag::ScopedFramePhase profiled(diag::FramePhase::StageRender);
    if (m_scriptHost)
        m_scriptHost->RenderRetained(script::RenderPhase::BeforeStage);
    m_session->Stage().Render();
    if (m_scriptHost)
        m_scriptHost->RenderRetained(script::RenderPhase::AfterStage);
    QaStageRendered();
}

void PlayerApp::RenderUIWithScripts(const float opacity) {
    const diag::ScopedFramePhase profiled(diag::FramePhase::UiRender);
    if (m_scriptHost)
        m_scriptHost->RenderRetained(script::RenderPhase::BeforeUI);
    float shakeX = 0.0f;
    float shakeY = 0.0f;
    if (m_windowShakeDuration > 0.0f &&
        (m_ui.CurrentRoute() == "hud" || m_ui.CurrentRoute() == "game")) {
        const float elapsed = std::chrono::duration<float>(
            std::chrono::steady_clock::now() - m_windowShakeStart).count();
        if (elapsed >= m_windowShakeDuration) {
            m_windowShakeDuration = 0.0f;
        } else if (m_windowQuake) {
            std::tie(shakeX, shakeY) = vn::SampleQuake(*m_windowQuake, elapsed);
        } else {
            const float amplitude = m_windowShakeAmplitude *
                (1.0f - elapsed / m_windowShakeDuration);
            const float phase = elapsed * 55.0f;
            shakeX = std::sin(phase) * amplitude;
            shakeY = std::cos(phase * 1.3f) * amplitude * 0.6f;
        }
    }
    vn::ActorPose pose;
    if (m_windowAction &&
        (m_ui.CurrentRoute() == "hud" || m_ui.CurrentRoute() == "game")) {
        bool finished = false;
        pose = vn::SampleActorAction(
            *m_windowAction,
            std::chrono::duration<double>(std::chrono::steady_clock::now() -
                                          m_windowActionStart).count(),
            finished);
        if (finished) {
            m_windowAction.reset();
            pose = {};
        }
    }
    const bool shaking = shakeX != 0.0f || shakeY != 0.0f || pose.x != 0.0f ||
                         pose.y != 0.0f || pose.scale != 1.0f || pose.rotation != 0.0f ||
                         pose.scaleY != 1.0f;
    if (shaking) {
        // Actions scale and rotate about the bottom centre, where the message
        // window sits.
        int width = 0, height = 0;
        m_runtime.Renderer().GetLogicalSize(width, height);
        const float pivotX = static_cast<float>(width) * 0.5f;
        const float pivotY = static_cast<float>(height);
        const float radians = pose.rotation * 0.017453292519943295f;
        const float a = std::cos(radians) * pose.scale;
        const float b = std::sin(radians) * pose.scale;
        const float c = -std::sin(radians) * pose.scale * pose.scaleY;
        const float d = std::cos(radians) * pose.scale * pose.scaleY;
        m_runtime.Renderer().PushAffineTransform(
            {a, b, c, d, pivotX - (a * pivotX + c * pivotY) + pose.x + shakeX,
             pivotY - (b * pivotX + d * pivotY) + pose.y + shakeY});
    }
    const bool faded = opacity < 0.999f;
    if (faded) {
        const auto alpha = static_cast<std::uint8_t>(std::clamp(opacity, 0.0f, 1.0f) * 255.0f);
        m_runtime.Renderer().PushTransform({0.0f, 0.0f}, {1.0f, 1.0f}, 0.0f,
                                           Color{255, 255, 255, alpha});
    }
    m_ui.Render(m_runtime.Renderer());
    if (faded) m_runtime.Renderer().PopTransform();
    if (shaking) m_runtime.Renderer().PopTransform();
    if (m_scriptHost)
        m_scriptHost->RenderRetained(script::RenderPhase::AfterUI);

}

void PlayerApp::ScreensFrame(float dt) {
    px::Input& input = m_runtime.GetInput();
    int w = 0, h = 0; m_runtime.Renderer().GetLogicalSize(w, h);
    if (m_routePreloadBatch) {
        px::Input neutral;
        neutral.InjectFrame(-1000.0f, -1000.0f, false);
        (void)m_ui.Update(neutral, w, h, 0.0f);
    } else {
        (void)m_ui.Update(input, w, h, dt);
    }
    if (m_appState == AppState::Game) {
        RenderStageWithScripts();
        // A menu's Save or Quick Save button, or the Load screen's Save tab.
        AfterStageDrawn();
    }
    RenderUIWithScripts();
}

void PlayerApp::TitleFrame(float dt) {
    px::Input& input = m_runtime.GetInput();
    int w = 0, h = 0; m_runtime.Renderer().GetLogicalSize(w, h);
    (void)m_ui.Update(input, w, h,dt);
    RenderUIWithScripts();

}

}  // namespace px::player
