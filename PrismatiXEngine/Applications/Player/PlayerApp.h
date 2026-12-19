#pragma once

#include "Applications/Player/DevSession.h"
#include "Applications/Player/PlayerNavigation.h"
#include "Applications/Player/QaIpc.h"
#include "Engine/Progression/RollbackHistory.h"
#include "Engine/Progression/GameSettings.h"
#include "Engine/Progression/GlobalProfile.h"
#include "Engine/Progression/ProfileRules.h"
#include "Engine/Progression/SaveResume.h"
#include "Engine/Progression/SaveSystem.h"
#include "Engine/SDK/Motion.h"
#include "Engine/Script/ScriptHost.h"
#include "Engine/Runtime.h"
#include "Engine/Session/RuntimeSession.h"
#include "Engine/UI/StoryVariableData.h"
#include "Engine/UI/GalgameUI.h"
#include "Engine/UI/Startup/SplashSequencePlayer.h"
#include "Engine/VN/GameCatalog.h"
#include "Engine/Video/VideoPlayer.h"
#include "Engine/Accessibility/SpeechService.h"
#include "Engine/Accessibility/PlatformSemanticAdapter.h"
#include "Engine/Platform/HttpClient.h"
#include "Engine/Platform/ProcessWatch.h"

#include <atomic>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <future>
#include <map>

#include <nlohmann/json.hpp>
#include <memory>
#include <optional>
#include <set>
#include <chrono>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace px::player {

// The shipped game application: title screen, VN playback, overlay screens,
// saves, and session modes (auto / skip / backlog / hide-UI).
class PlayerApp {
public:
    // `warmRuntime`: the window, graphics device and audio of the game this
    // one replaces (a development session's reload, DevSession.h); the new
    // game reads its package again and keeps them. `devSession` outlives
    // every PlayerApp of the process.
    explicit PlayerApp(std::unique_ptr<Runtime> warmRuntime = {},
                       DevSession* devSession = nullptr);
    ~PlayerApp();
    // Returns 0 after a normal exit and 1 when the game could not start; a
    // failed boot logs PXPLAYER5031 with its cause and releases what it built.
    int Run(int argc, char* argv[]);
    // Whether a failed boot also tells the player in a message box. The host
    // decides: a desktop launch has nowhere else to show it, while tools read
    // the log and must not be blocked by a modal dialog. The QA Player never
    // shows one.
    void SetBootFailureDialog(const bool enabled) { m_bootFailureDialog = enabled; }
    // Run returned because the development session asked for a reload: the
    // host makes a new PlayerApp with TakeRuntime().
    [[nodiscard]] bool ReloadRequested() const { return m_reloadRequested; }
    [[nodiscard]] std::unique_ptr<Runtime> TakeRuntime() { return std::move(m_ownedRuntime); }

private:
    enum class AppState { BootSplash, Title, Game };
    struct PresentationTransition {
        std::string preset = "crossfade";
        float duration = 0.3f;
    };
    struct SplashTransitionOverride {
        std::optional<std::string> preset;
        std::optional<float> duration;
    };

    // Boot configuration shared by typed dev projects and packaged builds.
    struct Boot {
        RuntimeConfig config;
        std::string startScript = "Content/Scenario/start.pxscenario";
        std::string sourceMap;
        std::string startRoute = "title";
        std::unordered_map<std::string,std::string> routeScenes;
        std::vector<ui::startup::SplashScreenEntry> splashes;
        std::string persistenceDataId;
        std::string persistenceKeyId;
        std::string gameId;
        std::string packageFingerprint;
        std::string contentVersion;
        std::uint32_t saveVersion = 1;
        std::vector<progress::SaveMigrationDescriptor> saveMigrations;
        std::vector<std::string> extensions;
        std::string graphicsTier = "basic";
        bool packaged = false;
        // A development Play package (`prismatix run --dev`, looseContent).
        bool development = false;
        bool overlayApplied = false;
        bool optionalPackApplied = false;
        bool valid = false;
    };
    static Boot LoadBootConfig(bool allowOverlay = true,
                               bool allowOptionalPack = true);

    bool Init(int argc, char* argv[]);
    // Init's steps, in the order Init runs them; each relies on the ones
    // before it. A false return has emitted the diagnostic that names why.
    bool PrepareUserData();              // the packaged game's per-user Save folder
    bool StartRuntime();                 // window, renderer, audio; retries without updates
    void InstallLifecyclePersistHandler();
    bool ConfigurePersistence();         // key, profile, settings, save slots
    void ApplyStartupSettings();         // volumes and window mode from settings
    void ConnectSessionAndUi();          // RuntimeSession and the UI's runtime services
    bool LoadProjectUiSources();         // UI assets, components, player settings
    bool RegisterRuntimeRoutes();
    bool LoadStartupLocale();
    void ConfigureScriptHostServices();  // video player, engine services, native plugins
    void ConfigureScriptSaveServices();
    void ConfigureScriptStoryServices();  // dialogue, choices, backlog, settings queries
    void ConfigureScriptSettingUpdates();
    void ConfigureScriptVideoServices();
    bool StartScriptHost();              // script host, extensions, engine.ready
    // Story commands the Player handles itself before extensions see them.
    bool HandleHostCommand(const vn::Command& cmd);
    void ConnectProgressionHooks();      // unlocks, read state, choices, video
    bool ConnectGameUi();                // UI actions, templates, title preload, accessibility
    bool LoadGameCatalog();              // characters and the canonical game catalog
    bool DefineUiDataModel();
    bool RegisterCatalogInput();
    bool StartBootPresentation(int argc, char* argv[]);  // splash, or the Story start
    void MainLoop();
    // What advances with time although the screen may not change, for the
    // frame pacer (Runtime::SetFrameActivityProvider).
    [[nodiscard]] Runtime::FrameActivity FrameActivity();
    void WatchOwnerProcess();
    void Shutdown();
    // Releases the script host, splash, video, session and runtime in
    // dependency order; safe after a boot that stopped at any step. A reload
    // keeps the runtime.
    void ReleaseSubsystems(bool keepRuntime = false);
    // Reports a boot that stopped (diagnostics emitted from firstDiagnostic
    // on name the cause) and tears it down.
    void FailBoot(std::size_t firstDiagnostic);
    bool SaveProfileIfWritable();
    // Progress writes are coalesced: unlocks flush within a few seconds,
    // read-state marks at the next safe point or after a longer interval.
    void MarkProfileDirty(bool urgent);
    void FlushProfileIfDue();
    // Writes settings on a worker; used where the UI must not wait on disk.
    void SaveSettingsInBackground();
    // Autosave and quicksave: state and pixels are captured now, the thumbnail
    // encode and encrypted write happen on a worker. False when the state
    // could not be captured (nothing is written).
    bool SaveSlotInBackground(int slot);
    // Right after the Stage is drawn, before any UI: a quick save and the Save
    // screen take their thumbnail from that frame, so every save shows the
    // scene without the message window or a menu.
    void AfterStageDrawn();
    void HarvestBackgroundSave(bool wait);
    bool SaveSettingsIfWritable();
    bool ApplyFullscreenSetting(bool fullscreen);
    void BeginRuntimeIrPreload();
    void FinishBootPresentation();
    [[nodiscard]] const std::string& TitleBgmPath() const;
    void RefreshTitleProgressUi();
    [[nodiscard]] progress::ProfileFlagReader ProfileFlags() const;
    [[nodiscard]] bool TitleVisualsReady();
    void SplashFrame(float dt);
    void PlayMotionMarker(const sdk::MotionAudioMarker& marker);
    void BeginPresentationTransition(const PresentationTransition& transition);

    void StartGame();
    [[nodiscard]] bool CommitStartGame();
    void ResetStoryVariables();
    // PRISMATIX_START_AT (`prismatix run --at`): the game skips its splashes
    // and title and opens at a Story position, replayed there at once. The
    // request file may be written while the game boots.
    struct StoryStart {
        struct Attempt {
            std::string from;  // operation id the replay starts at
            std::vector<int> choices;
        };
        std::string operation;
        std::vector<Attempt> attempts;
        std::string result;  // where the outcome is written
    };
    [[nodiscard]] std::optional<StoryStart> ReadStoryStart();
    [[nodiscard]] static std::optional<StoryStart> ParseStoryStart(const nlohmann::json& request);
    void StartAtStoryPosition(const StoryStart& request);
    // Boot timeline: milliseconds since the process was created, per Init
    // step and at the first frame that shows the game (the title, or the
    // Story position of `run --at`). Logged once, and written with the
    // Story start outcome so `prismatix run --json` reports it.
    struct BootMark {
        std::string step;
        double ms = 0.0;
    };
    std::vector<BootMark> m_bootTimeline;
    bool m_bootTimelineDone = false;
    int m_bootContentFrames = 0;
    // The Story start outcome (and the file it goes to; empty for a
    // development session's reload, which answers with it), written once
    // its first frame is presented.
    std::optional<std::pair<std::string, nlohmann::json>> m_storyStartOutcome;
    void MarkBoot(std::string_view step);
    // Called at the start of each frame: after the first frame of the game
    // was presented, logs the timeline and writes the pending outcome.
    void FinishBootTimeline();

    // Development session (DevSession.h): requests are answered at the start
    // of a frame, like the QA IPC's.
    void PumpDevSession();
    void HandleDevRequest(DevSession::Request request);
    // Why the package as it is now cannot be reloaded in this process;
    // nullopt when it can.
    [[nodiscard]] std::optional<std::string> DevReloadBlocker(const Boot& next) const;
    void SetDevWindowVisible(bool visible);
    // Hidden by the close button (PRISMATIX_DEV_SESSION_KEEP): the frame
    // loop only waits for the session or the owner process.
    void HiddenFrame();
    // Ends this game for a reload: like Shutdown, but the runtime stays.
    void ReleaseForReload();
    void GameStartTransitionFrame(float dt, std::uint64_t now);
    bool LoadSlot(int slot);
    // Q.Load and its key: loads the quick save and says so, or says there is
    // none (without asking first) or that it could not be loaded.
    void RequestQuickLoad();
    // Tells the player, calmly, that a game update moved where a loaded save
    // continues or what it shows.
    void ShowUpdatedSaveNotice(progress::SaveResumeKind kind, std::size_t forgottenMedia);
    // Tells the player a damaged save or profile was replaced by its previous
    // generation (Persist.h).
    void ShowPreviousGenerationNotice(bool save);
    bool SaveSlot(int slot, std::vector<std::uint8_t> thumbnail);
    // Writes a snapshot taken earlier (SaveSlot takes it now).
    bool WriteSaveSlot(int slot, progress::SaveSnapshot snapshot);
    [[nodiscard]] std::optional<progress::SaveSnapshot> MakeSnapshot(
        bool includeBacklog);
    bool LoadLocale(std::string locale, bool refreshPresentation);

    // --- Rollback (per-step ring, Engine/Progression/RollbackHistory.h) ---
    // Restores step `index` of the ring.
    [[nodiscard]] bool ApplyRollback(std::size_t index);
    void RollbackOneLine();
    bool RollbackToBacklogSequence(std::uint64_t sequence);
    // A rollback step placed in `program` (a load, a language switch): its
    // line by stable identity, its words in `locale`. Drop: the step's line
    // is gone, so restoring it would run its effects again.
    [[nodiscard]] progress::RollbackHistory::Rewrite PlaceRollbackStep(
        progress::SaveSnapshot& step, const progress::RollbackHistory::Step& meta,
        const std::shared_ptr<const vn::Program>& program, const std::string& script,
        const std::unordered_map<std::string, std::string>& langTable, const std::string& locale,
        const std::vector<vn::BacklogEntry>& backlog, bool relocate);

    void OpenScreen(const std::string& route);
    void PresentRoute(const std::string& route, const std::string& operation);
    void BeginRouteVisualPreload(std::string_view route);
    void FinishRouteVisualPreload(std::string_view route);
    void UpdateRouteVisualPreload();
    [[nodiscard]] std::vector<ui::GalgameItem> GalleryItems();
    [[nodiscard]] std::vector<ui::GalgameItem> SaveItems(bool saveMode);
    [[nodiscard]] std::vector<ui::GalgameItem> BacklogItems();
    // The licence texts in the game's Notices/ folder, a line per item.
    [[nodiscard]] std::vector<ui::GalgameItem> LicenseLines() const;
    [[nodiscard]] std::vector<ui::BacklogEntryPresentation> BacklogEntries();
    [[nodiscard]] ui::DialoguePresentation DialogueUI() const;
    [[nodiscard]] ui::SettingsPresentation SettingsUI() const;
    void HandleUIAction(const ui::GalgameAction& action);
    // UI actions (PlayerActions.cpp): one handler per ui::kPlayerActions id.
    using ActionHandler = void (*)(PlayerApp&, const ui::GalgameAction&);
    [[nodiscard]] static const std::unordered_map<std::string_view, ActionHandler>&
    ActionHandlers();
    [[nodiscard]] bool RegisterUiActions();
    [[nodiscard]] static std::string_view BusOf(std::string_view command);
    [[nodiscard]] int BusVolume(std::string_view bus) const;
    void SetBusVolume(std::string_view bus, int volume);
    void ToggleBusMute(std::string_view bus);
    void SetTextSpeed(int milliseconds);
    void ResetSettings();
    [[nodiscard]] bool MusicUnlocked(std::size_t index) const;
    void PlayMusicAt(std::size_t index);
    void StepMusic(int direction);
    void ScrollNamedList(std::string_view controlName, std::string_view command);
    void CloseAllModals();
    // Routes an extension declared story overlays (ctx.ui.defineOverlay):
    // shown with ShowModal, they replace the HUD while the Story keeps
    // running beneath them (lines, clicks that no control takes, auto,
    // skip, rollback). Any other modal route pauses the Story.
    std::set<std::string> m_storyOverlays;
    [[nodiscard]] bool StoryOverlayOpen() const;
    [[nodiscard]] bool BlockingModalOpen() const;
    void ActivateSlot(bool saveMode, const std::string& argument);
    // Save management: delete, copy or move a slot, and its comment.
    [[nodiscard]] bool ManagedSlot(int slot) const;
    void RefreshSaveLoad();
    void BeginSlotOperation(bool move, const std::string& argument);
    void FinishSlotOperation(int target);
    void DeleteSlot(const std::string& argument);
    void BeginSlotComment(const std::string& argument);
    void FinishSlotComment(bool accept);
    static constexpr std::size_t kMaxSlotComment = 64;  // code points
    void ReturnToTitle();
    // `player.navigation`; defaults keep the Player's own behaviour.
    NavigationSettings m_navigation;
    // `player.direction`: the project's automatic direction.
    vn::Stage::DirectionSettings m_directionDefaults;
    // The Story's end was answered (afterStoryEnd); cleared while it runs.
    bool m_storyEndHandled = false;
    // Does what afterStoryEnd asks once the Story has finished; true when it
    // left the game screen (the frame should end here).
    bool FollowStoryEnd();
    // Story [input]: the HUD's TextInput field asks for text, the VM waits,
    // and input.accept stores it in the variable.
    struct TextInputRequest {
        std::string variable;
        std::string fallback;
        std::size_t maxLength = 32;
        bool profile = false;
    };
    std::optional<TextInputRequest> m_textInput;
    bool m_sdlTextInputActive = false;
    void BeginTextInput(const vn::Command& command);
    void FinishTextInput();
    // Starts SDL text input (and the IME) only while a text field has focus.
    void SyncTextInput();
    void RecordScriptVideoTerminal(std::uint64_t handle, std::string status,
                                   std::string error = {});

    void TitleFrame(float dt);
    void GameFrame(float dt, std::uint64_t now);
    void ScreensFrame(float dt);
    void RenderStageWithScripts();
    void RenderUIWithScripts(float opacity = 1.0f);
    // The message window fades in and out over 200 ms (mw_time / mw_hidetime)
    // when text is hidden by `msgoff`, a right click or a script.
    float m_hudFade = 0.0f;
    bool m_hudFadeSnap = true;
    // `[hud time=]` sets the fade of that one show or hide; later automatic
    // fades (the next line, a right click) use the default again.
    static constexpr float kHudFadeSeconds = 0.2f;
    float m_hudFadeSeconds = kHudFadeSeconds;
    void UpdateScriptScheduler(float dt);
    void ProcessScriptSafePoint();
    // Returns true when it consumed the frame (a movie is on screen).
    bool VideoFrame(float dt);
    void PublishLocaleStrings();
    // The lines the Story showed since the last call: NVL page and one rollback step each.
    void RecordStorySteps();
    bool ApplyPlayerSettings(const nlohmann::json& settings);
    // QA IPC (QaIpc.cpp): PrismatiXPlayerQA answers test requests at the
    // start of each frame; both are empty in the shipped Player.
    friend struct QaOps;
    void StartQaIpc();
    void PumpQaIpc();
    // After the Stage is drawn each frame: QA requests waiting for a frame
    // without the UI (a save's thumbnail).
    void QaStageRendered();

    // The runtime is owned here until a reload hands it to the next game.
    const bool m_runtimeAdopted;
    std::unique_ptr<Runtime> m_ownedRuntime;
    Runtime& m_runtime;
    DevSession* const m_dev;
    bool m_reloadRequested = false;
    bool m_devHidden = false;
    // A reload's Story start, in place of PRISMATIX_START_AT's file.
    std::optional<StoryStart> m_devStart;
    Boot m_boot;
    std::filesystem::path m_saveDirectory = "Save";
    crypto::Key m_saveKey{};
    bool m_profileWritable = true;
    // The profile loaded from its previous generation; the HUD says so once.
    bool m_profileNoticePending = false;
    bool m_profileTrusted = false;
    bool m_profileDirty = false;
    bool m_profileUrgent = false;
    std::uint64_t m_profileDirtySince = 0;
    // Settings, profile and save writes share one strand: they run on the
    // engine's worker pool one at a time, in the order they were requested.
    jobs::JobSystem::Strand m_persistenceWrites;
    jobs::Job<bool> m_profileWrite;
    jobs::Job<bool> m_settingsWrite;
    jobs::Job<bool> m_saveWrite;
    int m_saveWriteSlot = 0;
    // The write in flight is a quick save, which says so once it is on disk.
    bool m_saveWriteAnnounced = false;
    // The thumbnail's size, written by the worker before its result is ready.
    std::size_t m_saveWriteThumbBytes = 0;
    bool m_settingsWritable = true;
    // Settings a fresh install and "reset" start from: engine defaults with the
    // project's `player.defaultVolumes` percentages applied.
    progress::GameSettings m_settingsDefaults;
    bool m_settingsMissing = false;
    progress::GlobalProfile m_profile;
    progress::GameSettings m_settings;
    progress::SaveSystem m_saves;

    // Project-declared integer options (`player.options`). An option may bind
    // one Player behaviour (`"binds"`); the Player acts on `value * scale +
    // offset` in that behaviour's unit and ignores every other option.
    enum class OptionBinding {
        None, TextSpeed, AutoWait, SkipUnread, MessageWindowOpacity, DimReadText,
        UiEffects, Font, KeepSkipAfterChoice, KeepAutoAfterChoice, CursorHideDelay,
        DialogCursorWarp, DockPinned, MessageFace,
    };
    struct OptionSpec {
        int def = 0;
        int min = 0;
        int max = 100;
        std::vector<int> choices;
        OptionBinding binding = OptionBinding::None;
        double scale = 1.0;
        double offset = 0.0;
    };
    std::map<std::string, OptionSpec, std::less<>> m_optionSpecs;
    [[nodiscard]] static std::optional<OptionBinding> ParseOptionBinding(std::string_view name);
    // `player.voiceProfiles.ids`: per-character voice volume groups the
    // settings screen may bind as `settings.profileMuted.<id>`.
    std::vector<std::string> m_voiceProfileIds;
    std::vector<std::string> m_fontChoices;
    // The project set player.uiFont; locale changes keep it.
    bool m_uiFontAuthored = false;
    float m_messageWindowOpacity = 1.0f;
    bool m_dimReadText = false;
    bool m_uiEffects = true;
    bool m_keepSkipAfterChoice = false;
    bool m_keepAutoAfterChoice = false;
    int m_cursorHideDelayMs = 0;
    bool m_dialogCursorWarp = false;
    bool m_dockPinned = true;
    // `[auto on speed= wait= lock=]`: the Story drives auto-reading at its own
    // pace (-1 keeps the player's setting); a locked section ignores player
    // input and menus, like Artemis `autoplay`. `[skip.disable]` refuses skip.
    struct StoryAuto {
        int textSpeedMs = -1;
        int waitMs = -1;
        bool locked = false;
    };
    std::optional<StoryAuto> m_storyAuto;
    bool m_skipDisabled = false;
    void SetStoryAuto(std::optional<StoryAuto> value);
    // Message-window face: 0 never, 1 always, 2 only while the speaker is
    // off stage (Artemis `mwface`).
    int m_messageFaceMode = 1;
    [[nodiscard]] std::string MessageFacePath() const;
    [[nodiscard]] int OptionValue(std::string_view name) const;
    bool SetOption(std::string_view name, int value);
    void ApplyOption(std::string_view name, int value);
    void ApplyAllOptions();
    void PublishOption(std::string_view name);
    Status DefineOptionData();
    // settings.muted.<bus> and settings.profileMuted.<voice> for the MUTE boxes.
    void PublishMuteData();
    // Cursor auto-hide (`cursorHideDelay`, milliseconds; 0 = never) and the
    // dialog warp (`dialogCursorWarp`).
    float m_lastMouseX = -1.0f;
    float m_lastMouseY = -1.0f;
    std::uint64_t m_cursorActiveAt = 0;
    bool m_cursorHidden = false;
    bool m_choiceWasPending = false;
    bool m_resumeSkipAfterChoice = false;
    bool m_resumeAutoAfterChoice = false;
    void UpdateCursorVisibility(std::uint64_t now);
    // `hud.dockShown`: the HUD toolbar (original mw dock) is visible while it
    // is pinned (`dockPinned`), a choice is up or the pointer is in its area.
    bool m_dockShown = true;
    void PublishDock();
    void PublishTimedChoicesSetting();
    // A Player string: the locale's `strings` entry, else the Player's own
    // wording in the locale's language (PlayerBuiltinText.cpp).
    [[nodiscard]] std::string PlayerText(std::string_view key) const;
    // `settings.preview`: while the settings screen is open, a sample line
    // types at the chosen text speed, holds for the auto-advance wait and
    // starts again (`settings.previewWaiting` during the hold).
    void UpdateSettingsPreview(std::uint64_t now);
    std::uint64_t m_previewStart = 0;
    int m_previewSpeedMs = -1;
    int m_previewWaitMs = -1;
    std::string m_previewShown;
    bool m_previewWaiting = false;
    void WarpCursorTo(float logicalX, float logicalY);

    // Confirmation dialogs (`player.confirmations`): each Player operation the
    // project lists asks first, showing its `kind`, unless the player chose
    // "do not ask again" (its `dontAskOption` is non-zero). The dialog itself
    // is authored UI, a control named ConfirmDialog driven by `dialog.*` data
    // and actions; unlisted operations run at once.
    struct ConfirmSpec {
        std::string kind;
        std::string dontAskOption;
    };
    std::map<std::string, ConfirmSpec, std::less<>> m_confirmations;
    // Distinct kinds, each published as `dialog.kind.<kind>`.
    std::vector<std::string> m_dialogKinds;
    struct PendingDialog {
        std::string kind;
        std::string dontAskOption;
        std::function<void()> accept;
    };
    std::optional<PendingDialog> m_dialog;
    [[nodiscard]] bool AsksBefore(std::string_view operation) const;
    bool m_dialogSkipNext = false;
    void RequestConfirm(std::string_view operation, std::function<void()> accept);
    void PublishDialog();
    Status DefineDialogData();

    std::unique_ptr<RuntimeSession> m_session;
    std::unique_ptr<script::ScriptHost> m_scriptHost;
    script::ScriptServices m_scriptServices;
    // ctx.net.fetch's requests (extensions with the "net" capability).
    std::unique_ptr<platform::HttpClient> m_http;
    // The extensions' saved state as their entries left it (after
    // engine.ready): a new game starts from it, not from the last game's.
    std::optional<script::ExtensionStates> m_initialExtensionState;
    // Tells extensions their saved state was replaced (state.restored), so
    // they publish their screens again.
    void EmitStateRestored(std::string_view reason);
    std::unordered_map<std::string, std::string> m_langTable;
    std::set<std::string> m_uiStringPaths;
    std::string m_defaultLocale = "zh-TW";
    std::vector<std::string> m_supportedLocales;
    std::unordered_map<std::string, std::string> m_uiAssets;
    std::unordered_map<std::string, std::string> m_uiComponents;
    // player.titleBgm rules, first match wins.
    std::vector<progress::ProfileChoice> m_titleBgmRules;
    // player.profileUiData: UI data computed from global profile flags.
    std::vector<progress::ProfileUiDatum> m_profileUiData;
    std::vector<std::string> m_titleVoices;
    std::string m_defaultUiHoverSound;
    std::string m_defaultUiActivateSound;
    std::string m_defaultUiCancelSound;
    // Sounds controls played as they appeared or hid, latest last (QA state).
    struct UiSoundPlayed {
        std::string phase;
        std::string path;
        std::string control;
        float afterSeconds = 0.0f;
    };
    std::deque<UiSoundPlayed> m_uiSoundsPlayed;
    // showSound/hideSound: plays the control's sound on the SE channel.
    void PlayUiControlSound(const ui::Control& control, bool show);
    // Story `[shake target=window]` offsets only the HUD layer.
    std::chrono::steady_clock::time_point m_windowShakeStart{};
    float m_windowShakeDuration = 0.0f;
    float m_windowShakeAmplitude = 0.0f;
    // Set for `[shake target=window dir=...]`: the Artemis quake curve.
    std::optional<vn::QuakeCurve> m_windowQuake;
    // [act window ...]: a character action preset played on the HUD layer.
    std::optional<vn::ActorActionTrack> m_windowAction;
    std::chrono::steady_clock::time_point m_windowActionStart{};
    PresentationTransition m_routeTransition;
    PresentationTransition m_loadTransition;
    PresentationTransition m_splashTransition;
    bool m_splashTransitionConfigured = false;
    PresentationTransition m_titleTransition{"crossfade", 0.5f};
    std::unordered_map<std::string, PresentationTransition> m_routeTransitionOverrides;
    std::vector<SplashTransitionOverride> m_splashTransitionOverrides;

    ui::GalgameUI m_ui;
    std::unique_ptr<ui::startup::SplashSequencePlayer> m_splash;
    graphics::AssetPreloadBatchId m_titlePreloadBatch = 0;
    graphics::AssetPreloadBatchId m_routePreloadBatch = 0;
    graphics::ScreenEffectHandle m_routePreloadEffect = 0;
    // A route transition into the game held on its first frame until the
    // Stage's pictures (from a jump or a load) are decoded; 0 when none.
    graphics::ScreenEffectHandle m_stageHoldEffect = 0;
    std::uint64_t m_stageHoldSinceNs = 0;
    bool m_routePreloadHold = false;
    std::vector<std::string> m_routePreloadPaths;
    std::vector<std::string> m_choiceTexts;
    vn::GameCatalog m_catalog;
    std::map<std::string, std::string, std::less<>> m_screenTriggers;
    std::map<std::string, ui::GalgameAction, std::less<>> m_uiActionTriggers;

    AppState m_appState = AppState::BootSplash;
    bool m_uiTransitionStartedThisFrame = false;
    bool m_gameStartTransitionActive = false;
    bool m_gameStartTransitionCommitted = false;
    float m_gameStartTransitionElapsed = 0.0f;
    std::string m_script;
    std::string m_runtimePreloadPath;
    // The Runtime IR adapter types extension commands by the registry, so the
    // story is not prepared before the extensions have registered theirs.
    bool m_extensionCommandsRegistered = false;
    std::future<std::shared_ptr<const vn::Program>> m_runtimePreload;
    std::string m_pendingStoryEntry;
    std::string m_selectedFlowEntry;
    std::string m_storyStartRequest;  // the request file, while it is awaited
    std::uint64_t m_storyStartAwaitedSince = 0;
    bool m_storyStartBoot = false;  // booted to start at a Story position: no splash
    std::vector<std::string> m_musicTracks;
    std::size_t m_musicTrackIndex = 0;
    bool m_musicTrackSelected = false;
    std::string m_lastStoryBgm;
    int m_replayPage = 1;
    int m_saveLoadPage = 1;
    int m_savePages = 1;
    int m_saveSlotsPerPage = 12;
    int m_saveFirstSlot = 0;
    int m_settingsPage = 1;

    bool m_autoMode = false;
    bool m_skipMode = false;
    bool m_hudHidden = false;
    // player.allowWebLinks: a Story [link=https://...] may open the browser.
    bool m_allowWebLinks = false;
    // Story variables as UI data (vars.<name>, .text, .items, .count),
    // written again when they change, and player.variableNotices.
    ui::StoryVariableData m_variableData;
    // The next publish follows a load, a rollback or a new game: no notices.
    bool m_variablesQuiet = true;
    void PublishCollectionVariables(bool define);
    // Export logs (PlayerLogs.cpp): saves the recent logs, and a crash
    // report, in a file the player can send to the author; nothing is
    // uploaded. After a crash the title offers it once (system.crashReport).
    void ExportLogs();
    void DismissCrashOffer();
    Status DefineLogsData();
    // A Story [link=...] in the message was clicked: tips:, action:, a web
    // address or a name; every one is also the `text.link` script event.
    void ActivateTextLink(const std::string& target);
    bool m_storyHudVisible = true;
    std::uint64_t m_autoTimerStart = 0;
    std::uint64_t m_playtimeBaseMs = 0;
    std::uint64_t m_playtimeStartedAtMs = 0;

    bool m_nvlMode = false;
    std::vector<vn::BacklogEntry> m_nvlLines;
    progress::RollbackHistory m_rollback;
    // How many rollback steps a save keeps (player.rollbackStepsInSaves).
    std::size_t m_saveRollbackSteps = 24;
    std::uint64_t m_lastBacklogSequence = 0;
    // The Stage caption self-voicing last read aloud.
    std::string m_spokenCaption;

    bool m_slotSaveMode = false;
    bool m_autoSavedChoice = false;
    bool m_saveRequested = false;
    // The Save screen opens after the next Stage frame, its thumbnail taken
    // from it, whatever opened it (OpenScreen).
    bool m_pendingSaveScreen = false;
    bool m_saveScreenThumbTaken = false;
    struct SavePresentationState {
        ui::UIRuntimeState ui;
        ui::RouteState routes;
    };
    std::optional<SavePresentationState> m_beforeSavePresentation;
    std::optional<int> m_pendingSaveLoadSlot;
    bool m_pendingSaveLoadSaveMode = false;
    // The pending slot is to be deleted (the stock screens' SlotConfirm).
    bool m_pendingSaveLoadDelete = false;
    // saveLoad.deleteMode: the next save picked on the Save or Load screen
    // is deleted (after asking) instead of saved over or loaded.
    bool m_saveDeleteMode = false;
    void SetSaveDeleteMode(bool on);
    // A copy or move waiting for its target slot.
    struct SlotOperation {
        bool move = false;
        int slot = 0;
    };
    std::optional<SlotOperation> m_slotOperation;
    std::optional<int> m_commentSlot;
    ui::GalgameUI::SystemPrompt m_pendingSystemPrompt =
        ui::GalgameUI::SystemPrompt::None;
    std::vector<std::uint8_t> m_menuThumb;
    std::string m_viewingCG;

    std::unique_ptr<video::VideoPlayer> m_video;
    std::string m_pendingVideo;
    bool m_videoSkippable = true;
    std::uint64_t m_nextScriptVideoHandle = 1;
    std::uint64_t m_scriptVideoHandle = 0;
    std::unordered_map<std::uint64_t, std::string> m_scriptVideoStates;
    std::unordered_map<std::uint64_t, std::string> m_scriptVideoErrors;
    std::deque<std::uint64_t> m_scriptVideoTerminalOrder;
    std::optional<int> m_pendingScriptSave;
    std::optional<int> m_pendingScriptLoad;

    bool m_quitRequested = false;
    bool m_bootFailureDialog = false;
    // PRISMATIX_EXIT_WITH_PROCESS=<pid>: `prismatix run` sets it so the game
    // closes when the CLI (an editor's Play/Stop) goes away.
    std::atomic<bool> m_ownerProcessExited{false};
    std::unique_ptr<platform::ProcessExitWatch> m_ownerProcessWatch;
    std::unique_ptr<QaSession> m_qa;
    // QA `setting assumeFocused`: a timed choice counts down although the window is behind.
    bool m_qaAssumeFocused = false;
    // The VM::LastStop already shown to the author.
    std::uint64_t m_shownStorySerial = 0;
    // player.framePacing (docs/shipping.md, Frame rate and power).
    platform::FramePacingSettings m_framePacing;
    accessibility::SpeechService m_speech;
    std::shared_ptr<accessibility::SemanticAdapter> m_accessibilityAdapter;
};

}
