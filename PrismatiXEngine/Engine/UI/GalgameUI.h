#pragma once

#include "Engine/Core/Result.h"
#include "Engine/SDK/CharacterResources.h"
#include "Engine/SDK/Ui.h"
#include "Engine/UI/UIContext.h"
#include "Engine/UI/UiAdapter.h"
#include "Engine/UI/UiApplication.h"
#include "Engine/Animation/Timeline.h"

#include <algorithm>
#include <charconv>
#include <functional>
#include <cstddef>
#include <memory>
#include <map>
#include <set>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace px { class Input; }
namespace px::graphics { class Renderer2D; }

namespace px::ui {

class Label;
class VBoxContainer;
class EdgeRevealContainer;

struct GalgameAction { std::string command; std::string argument; };
struct GalgameItem {
    std::string key;
    std::string title;
    std::string subtitle;
    std::string image;
    bool disabled = false;
    std::string command;
    std::string argument;
    // Save slots only: the player's comment, and whether the slot is the
    // source of a copy or move waiting for its target.
    std::string comment;
    bool pending = false;
    // Save slots only, for the stock slot card and saveLoad.slots: when it
    // was saved ("2026/12/13 21:04"), the chapter, the line on screen and
    // its speaker (plain text). Empty for an empty slot.
    std::string date;
    std::string chapter;
    std::string line;
    std::string speaker;
    // "auto" for the autosave, "quick" for the quick-save slot, else empty.
    std::string group;
};
// One line of the backlog as authored UI sees it (backlog.entries).
struct BacklogEntryPresentation {
    std::uint64_t sequence = 0;
    std::string speaker;
    std::string text;
    bool voice = false;
    bool choice = false;
};
// The speaking character's nameStyle, resolved. Each set field overrides the
// Speaker label's authored look for the line; the rest keep it.
struct SpeakerStyle {
    std::optional<Color> outlineColor;
    std::optional<int> outlineSize;
    std::optional<std::pair<Color, Color>> gradient;
    bool gradientHorizontal = false;
    std::optional<Color> shadowColor;
    Vec2 shadowOffset{2.0f, 2.0f};
    float shadowBlur = 0.0f;
    std::string font;
    // Faux bold in pixels per side; negative: from the label's font size.
    std::optional<float> bold;
    std::optional<float> italic;
    // The name plate picture, published as dialogue.speakerPlate.
    std::string plate;
    bool operator==(const SpeakerStyle&) const = default;
};
struct DialoguePresentation {
    std::string speaker;
    std::string text;
    std::string fullText;
    std::string chapterTitle;
    std::string musicTitle;
    std::string effect;
    float effectProgress = 0.0f;
    std::vector<std::string> choices;
    // Per choice: greyed out (Story else=disabled) and why.
    std::vector<bool> choiceDisabled;
    std::vector<std::string> choiceReasons;
    // A timed choice: whether one is up, the share of its time left (1 to 0)
    // and the whole seconds left, for a countdown.
    bool choiceTimed = false;
    float choiceTimeLeft = 0.0f;
    int choiceSecondsLeft = 0;
    std::vector<std::string> nvlLines;
    bool nvlMode = false;
    // Message-window face image; empty hides the Face control.
    std::string face;
    // The speaking character's name colour (nameStyle.color, else
    // nameColor); unset keeps the Speaker label's own.
    std::optional<Color> speakerColor;
    // The rest of the speaking character's nameStyle; unset keeps the
    // Speaker label's authored look and an empty dialogue.speakerPlate.
    std::optional<SpeakerStyle> speakerStyle;
    bool autoMode = false;
    bool skipMode = false;
    // The line is fully shown and the Player waits for a click: the HUD's
    // click-wait glyph (dialogue.waiting) shows.
    bool waiting = false;
    float textScale = 1.0f;
    bool reducedMotion = false;
    // Opacity of the control named "MessageWindow", 0..1.
    float windowOpacity = 1.0f;
    // Draw the line in the read-text colour (already-read prose).
    bool dimReadText = false;
    // The Stage's letterbox bars now (each a share of the screen height,
    // 0..0.4) and their colour. While they are up the stock HUD becomes a
    // cinematic subtitle band in the bottom bar; any HUD reads
    // stage.letterbox and stage.letterboxOn.
    float letterbox = 0.0f;
    Color letterboxColor{0, 0, 0, 255};
    // The caption on the Stage ([caption]), for screen readers
    // (stage.caption); empty when none.
    std::string caption;
};
// Fills `view.speakerColor` and `view.speakerStyle` from the speaking
// character's nameColor and nameStyle (nameStyle.color wins).
void ApplyCharacterNameStyle(DialoguePresentation& view, const std::string& nameColor,
                             const std::optional<sdk::CharacterNameStyle>& nameStyle);
struct SettingsPresentation {
    int master = 128;
    int bgm = 128;
    int se = 128;
    int voice = 128;
    std::map<std::string, int, std::less<>> voiceProfiles;
    std::map<std::string, bool, std::less<>> voiceProfileMuted;
    bool masterMuted = false;
    bool bgmMuted = false;
    bool seMuted = false;
    bool voiceMuted = false;
    bool duckBgmOnVoice = true;
    bool continueVoiceOnAdvance = false;
    int textSpeedMs = 30;
    bool skipReadOnly = true;
    bool fullscreen = false;
    float textScale = 1.0f;
    bool highContrast = false;
    bool reducedMotion = false;
    bool selfVoicing = false;
    bool timedChoices = true;
    std::string language;
    std::vector<std::string> languages;
    // What the language list shows for each of `languages` (日本語, English);
    // the tag itself where empty.
    std::vector<std::string> languageNames;
};

class GalgameUI {
public:
    // The default VN controllers' screens. Arbitrary authored route ids use
    // Custom and never need to enter this enum.
    enum class Screen { Title, HUD, Backlog, Save, Load, Gallery, Settings, Video, Licenses, Custom };
    using ActionSink = std::function<void(const GalgameAction&)>;

    GalgameUI();
    ~GalgameUI();
    // Production templates use the canonical public UI document contract.
    Status RegisterTemplate(Screen screen,std::string_view scene,
                            const std::string& sourcePath={});
    Status RegisterRouteTemplate(std::string route, std::string_view scene,
                                 const std::string& sourcePath = {});
    // Lays the stock screens out for the project's logical resolution.
    // Authored route templates are left untouched.
    // `savePages`: the Save and Load screens' pages, for their page tabs.
    void SetBuiltinCanvas(int width, int height, int savePages = 1);
    // Every stock screen back to the engine's own and no authored routes, laid
    // out for this canvas: a preview applies a project afresh.
    void ResetTemplates(int width = 1280, int height = 720);
    [[nodiscard]] Result<std::vector<std::string>> RouteImageDependencies(
        std::string_view route) const;
    [[nodiscard]] std::vector<std::string> MountedImageDependencies() const {
        return m_context.MountedImageDependencies();
    }
    void SetUiAssetResolver(UiAssetResolver resolver) {
        m_studioAssetResolver = std::move(resolver);
    }
    void SetUiComponentLoader(UiComponentLoader loader) {
        m_studioComponentLoader = std::move(loader);
    }
    void SetUiMotionLoader(UiMotionLoader loader) {
        m_studioMotionLoader = std::move(loader);
    }
    void SetActionSink(ActionSink sink) { m_sink = std::move(sink); }
    /**
     * Where choices sit when the HUD has a control named ChoiceList (an
     * `ItemsPlaced` over `dialogue.choices`): the row for N choices holds one
     * offset per choice, in units of `halfPitch` pixels from `y`.
     */
    struct ChoiceLayout {
        float x = 0.0f;
        float y = 0.0f;
        float width = 0.0f;
        float height = 0.0f;
        float halfPitch = 0.0f;
        std::map<std::size_t, std::vector<double>> offsets;
    };
    // Where the Stage may put a caption without meeting the HUD: from `top`
    // to `bottom`, logical pixels (the top of the shown message window or of
    // the subtitle band; the full height without one).
    struct CaptionArea {
        float top = 0.0f;
        float bottom = 0.0f;
        // Where the HUD's notices show (its NoticePanel), so a caption never
        // stands under one; empty without a notice panel.
        Rect keepClear;
    };
    [[nodiscard]] CaptionArea CaptionSafeArea() const;
    /** True when the mounted route contains a control with this name. */
    [[nodiscard]] bool HasControlNamed(std::string_view name) const;
    // Whether these NVL lines fit the HUD's NVLText box at its font size.
    [[nodiscard]] bool NvlPageFits(const std::vector<std::string>& lines) const;
    // The Story [link=target] under `point` in the message or the NVL page.
    [[nodiscard]] std::string TextLinkAt(Vec2 point) const;
    // Marks the Story [link] under the pointer as hovered (drawn brighter,
    // with a heavier underline); returns its target, empty for none.
    std::string HoverTextLink(Vec2 point);
    // One NVL page: lines separated by an empty line.
    [[nodiscard]] static std::string NvlPageMarkup(const std::vector<std::string>& lines);
    /** Current value and range of a Player option, or nullopt when undeclared. */
    struct OptionRange { int value = 0; int minimum = 0; int maximum = 100; };
    using OptionSource = std::function<std::optional<OptionRange>(std::string_view)>;
    /** Sliders naming an option (`optionKey`) follow it and emit `option.set`. */
    void SetOptionSource(OptionSource source) { m_optionSource = std::move(source); }
    /** Define an authored UI ViewModel value before its route is mounted. */
    Status DefineUiData(std::string path, Variant value);
    /** Update host data after boot; declared UI values are checked before commit. */
    Status UpdateUiData(std::string_view path, const Variant& value);
    // The stock screens' words (StockText.h) in the language of `locale`;
    // `override` may give a project's own wording for a key (empty: none).
    void SetStockTextLocale(std::string_view locale,
                            const std::function<std::string(std::string_view key)>& override = {});
    [[nodiscard]] Result<Variant> ReadUiData(std::string_view path) const {
        return m_viewModel.Read(path);
    }
    /**
     * The Save and Load screens' page data, as the Player publishes it:
     * saveLoad.page1..page<pages> (true on `current`) and saveLoad.pageText
     * ("2 / 5"), defined where missing. For hosts other than the Player
     * (the Previews), so screens with page tabs bind.
     */
    Status PublishSavePages(int pages, int current);
    /** Paths the host (and extensions, through it) defined with DefineUiData. */
    [[nodiscard]] const std::vector<std::string>& HostDataPaths() const { return m_hostData; }
    /** True when `path` names defined UI data (quietly, unlike ReadUiData). */
    [[nodiscard]] bool HasUiData(std::string_view path) const {
        return m_viewModel.Describe(path).has_value();
    }
    /** Register a host formatter before mounting routes that reference it. */
    Status RegisterUiFormatter(Formatter formatter);
    /** Check and retain the author's host contract for later data updates. */
    [[nodiscard]] Status ValidateUiContract(std::string_view document);
    // Makes an authored command available to a game-specific UI route and
    // forwards its optional string argument to the normal Galgame action
    // sink.  Games no longer need engine-side hard-coded command whitelists
    // just to make a skinned screen interactive.
    Status RegisterActionCommand(std::string command,
                                 std::string argumentKey = "argument");
    /** Register a typed host Action with an explicit native handler. */
    Status RegisterHostAction(ActionDescriptor descriptor,
                              std::function<Status(const ActionInvocation&)> handler);
    /** Check declared host Actions before mounting authored routes. */
    [[nodiscard]] Status ValidateActionContract(std::string_view document);
    void SetBehaviorVariableAccess(
        std::function<std::optional<Variant>(std::string_view)> read,
        std::function<Status(std::string_view, const Variant&)> write) {
        m_context.SetBehaviorVariableAccess(std::move(read), std::move(write));
    }
    void SetExternalAnimationServices(
        std::function<Result<std::uint64_t>(std::string_view)> play,
        std::function<bool(std::uint64_t)> playing) {
        m_context.SetExternalAnimationServices(std::move(play),std::move(playing));
    }
    void SetControlRuntimeConfigurator(std::function<void(Control&)> configure) {
        m_context.SetControlRuntimeConfigurator(std::move(configure));
    }
    void SetMotionAudioSink(std::function<void(const sdk::MotionAudioMarker&)> sink) {
        m_context.SetMotionAudioSink(std::move(sink));
    }
    void SetInputBindingService(Input* input,
                                std::function<void()> onChanged = {}) {
        m_context.SetInputBindingService(input, std::move(onChanged));
    }
    void SetTextRenderer(graphics::Renderer2D* renderer) {
        m_context.SetTextRenderer(renderer);
    }
    Status SetDefaultFont(std::string path);
    void SetImagePreloadSink(std::function<void(std::string_view)> sink) {
        m_context.SetImagePreloadSink(std::move(sink));
    }
    void SetAccessibilityAdapter(
        std::shared_ptr<accessibility::SemanticAdapter> adapter) {
        m_context.SetAccessibilityAdapter(std::move(adapter));
    }
    [[nodiscard]] BehaviorRuntimeState CaptureBehaviorState() const {
        return m_context.CaptureBehaviorState();
    }
    Status RestoreBehaviorState(const BehaviorRuntimeState& state) {
        return m_context.RestoreBehaviorState(state);
    }
    [[nodiscard]] UIRuntimeState CaptureRuntimeState() const;
    // Save/rollback checkpoints always describe gameplay HUD state, even when
    // the user opened a transient save, backlog, gallery, or settings surface.
    [[nodiscard]] UIRuntimeState CaptureGameplayRuntimeState() const;
    Status ValidateRuntimeState(const UIRuntimeState& state);
    Status RestoreRuntimeState(const UIRuntimeState& state);
    [[nodiscard]] ActionDispatcher& Actions() { return m_context.Actions(); }
    Status ShowRoute(std::string_view route);
    Status ShowTitle();
    Status ShowHUD(const DialoguePresentation& presentation);
    // Authored backlogs bind `backlog.entries`; the built-in template shows
    // the preformatted `stockItems` in its ListView named Entries.
    Status ShowBacklog(std::vector<BacklogEntryPresentation> entries,
                       std::vector<GalgameItem> stockItems);
    Status ScrollBacklog(int rows);
    // The licences the game ships (its Notices/ folder), a line per item in
    // a ListView named Entries: scrolled by keyboard, gamepad, wheel or touch.
    Status ShowLicenses(std::vector<GalgameItem> lines);
    // player.clickWaitMark: true (the default) puts the click-wait mark right
    // after the last glyph of the line; false keeps it where the HUD places it.
    void SetClickWaitMarkAtLineEnd(bool value) { m_waitMarkAtLineEnd = value; }
    Status ShowSaveLoad(bool saveMode, std::vector<GalgameItem> slots);
    // Hides the just-written slot's `item.occupied` for a couple of frames, so
    // a control bound to it with a showTransition fades the new save in.
    void RevealSaveSlot(std::string_view argument);
    enum class SaveLoadPrompt { None, Save, Load, Overwrite, Delete };
    [[nodiscard]] bool SupportsSaveLoadConfirmation() const;
    // The stock Save and Load screens' own panel (a control named
    // SlotConfirm): it asks before a save is written over or deleted, and
    // nothing else. A screen with a SaveLoadConfirm asks as that one does.
    [[nodiscard]] bool SupportsStockSlotConfirmation() const;
    Status SetSaveLoadConfirmation(SaveLoadPrompt prompt);
    [[nodiscard]] bool SupportsTitleConfirmation() const;
    void FocusControl(Control* control) {
        if (auto* router = m_context.InputRouting()) router->SetFocus(control);
    }
    /** The control with keyboard focus, if any. */
    [[nodiscard]] Control* FocusedControl() const {
        const auto* router = m_context.InputRouting();
        return router ? router->Focused() : nullptr;
    }
    /** True while the focused control takes typed text, such as a LineEdit. */
    [[nodiscard]] bool TextFieldFocused() const {
        const auto* router = m_context.InputRouting();
        return router && router->Focused() && router->Focused()->CapturesTextInput();
    }
    Status SetTitleConfirmation(bool visible);
    enum class SystemPrompt { None, Reset, Exit };
    [[nodiscard]] bool SupportsSystemConfirmation() const;
    Status SetSystemConfirmation(SystemPrompt prompt);
    Status ShowGallery(std::vector<GalgameItem> entries);
    Status ShowSettings(const SettingsPresentation& settings);
    Status ShowVideoOverlay(bool skippable);
    Status RefreshHUD(const DialoguePresentation& presentation);
    // Every shown control's show transition ends at once: the screen as it
    // rests, for a preview that jumped to a line instead of playing to it.
    void FinishShowTransitions();
    // chapter.title as the Story's last [chapter] set it, for any screen
    // that binds it: a chapter card pushed right after [chapter] shows it
    // although no line (and no HUD refresh) has come since.
    void PublishChapterTitle(const std::string& title);
    // Shows a short Player message: publishes notice.text and, on a HUD with
    // a NoticePanel, reveals it in the ChapterNotice label for a few seconds.
    void ShowNotice(const std::string& text, float seconds = 6.0f);
    // How long a Story [notice] shows: its `duration` in milliseconds,
    // 0.5 s to 60 s, 2.5 s when left out or unreadable.
    [[nodiscard]] static float StoryNoticeSeconds(std::string_view milliseconds) {
        int value = 0;
        const auto* end = milliseconds.data() + milliseconds.size();
        if (milliseconds.empty() || std::from_chars(milliseconds.data(), end, value).ptr != end) return 2.5f;
        return std::clamp(static_cast<float>(value) / 1000.0f, 0.5f, 60.0f);
    }
    // What a quick save or load says once done ("Quick saved"): publishes
    // notice.text and, on a HUD with a SaveNotice, shows it in SaveNoticeText
    // for a moment; on a HUD with only a NoticePanel, shows it there briefly.
    void ShowSaveNotice(const std::string& text);
    Status ToggleHudToolbarPinned();
    Status ActivateChoice(std::size_t index);
    // Preview tooling uses the same Runtime control tree for toolbar/context
    // activation as pointer input. This keeps authored Action dispatch out of
    // JavaScript while preserving exact node identity.
    Status ActivateUiControl(std::string_view nodeId);
    Status SetUiControlVisibility(std::string_view nodeId, bool visible);
    Status PreviewUiAnimation(std::string_view clipId, float time,
                                  bool playing);
    Status StopUiAnimation(bool restoreDesignState);
    void ResetUiTimelineOverrides();

    [[nodiscard]] bool Update(const Input& input, int width, int height,float deltaSeconds=0.0f);
    void Render(graphics::Renderer2D& renderer);
    [[nodiscard]] Screen CurrentScreen() const { return m_screen; }
    [[nodiscard]] std::string_view CurrentRoute() const { return m_route; }
    [[nodiscard]] bool IsOverlay() const { return m_screen != Screen::Title && m_screen != Screen::HUD; }
    Status ApplyAnimationProperty(const animation::TrackBinding& binding,const Variant& value);
    Status ValidateAnimationProperty(const animation::TrackBinding& binding,
                                     const Variant& value,
                                     const UIRuntimeState& state);
    [[nodiscard]] Control* Root() { return m_context.Root(); }
    [[nodiscard]] const Control* Root() const { return m_context.Root(); }
    // Held while a host presses a control outside Update (see UIContext::RetiredHold).
    [[nodiscard]] UIContext::RetiredHold HoldReplacedScreens() { return UIContext::RetiredHold(m_context); }

private:
    class ItemSource;
    void Emit(std::string command, std::string argument = {});
    void BindOptionSliders(Control* root);
    Control* m_messageWindow = nullptr;
    // The stock HUD's window and its cinematic subtitle band (letterbox).
    Control* m_advPanel = nullptr;
    Control* m_cinemaBand = nullptr;
    Label* m_cinemaLine = nullptr;
    float m_cinema = 0.0f;
    int m_cinemaBaseFont = 22;
    void PresentCinema(const DialoguePresentation& presentation);
    // Name of the control under the pointer; authored `hover.<name>` data
    // (declared in player.uiData) follows it, for tooltips.
    std::string m_hoverName;
    std::set<std::string, std::less<>> m_hoverDeclared;
    // Paths the host added with DefineUiData. A checkpoint is validated in a
    // detached copy of this UI, which needs them to bind its screens.
    std::vector<std::string> m_hostData;
    void PublishHover();
    Control* m_choiceList = nullptr;
    Color m_dialogueBaseColor{0, 0, 0, 255};
    Color m_speakerBaseColor{255, 255, 255, 255};
    bool m_speakerHasBaseColor = false;
    // The Speaker label's authored look, restored for a speaker without a
    // nameStyle, and the style it currently wears.
    struct SpeakerLook {
        std::string font;
        int outlineSize = 0;
        Color outlineColor{};
        Color shadowColor{};
        Vec2 shadowOffset{};
        float shadowBlur = 0.0f;
        Color gradientFrom{};
        Color gradientTo{};
        bool gradientHorizontal = false;
        float bold = 0.0f;
        float italic = 0.0f;
    };
    SpeakerLook m_speakerBaseLook;
    std::optional<SpeakerStyle> m_speakerStyle;
    void ApplySpeakerStyle(const std::optional<SpeakerStyle>& style);
    bool m_dialogueDimmed = false;
    OptionSource m_optionSource;
    Status Install(std::unique_ptr<Control> root, Screen screen,
                   std::string route = {});
    Status InstallTemplate(Screen screen);
    Status InstallCheckpointSurface(Screen screen);
    Status InstallRouteTemplate(std::string_view route);
    Status InstallCheckpointRoute(std::string_view route);
    [[nodiscard]] bool HasTemplate(Screen screen) const;
    [[nodiscard]] bool HasRouteTemplate(std::string_view route) const;
    std::unique_ptr<Control> MakeMenuButton(std::string text, std::string command, std::string argument = {});
    Status Add(Control& parent, std::unique_ptr<Control> child);
    void RememberGameplayCheckpoint(Screen target);
    [[nodiscard]] Status ValidateUiContractForModel(
        std::string_view document, const ObservableViewModel& model) const;

    // Bindings owned by UIContext unsubscribe during context destruction, so
    // the ViewModel must be declared first and therefore outlive it.
    ObservableViewModel m_viewModel;
    std::optional<Variant> m_revealedSlots;
    int m_revealFrames = 0;
    std::string m_uiContractDocument;
    UIContext m_context;
    ActionSink m_sink;
    Screen m_screen = Screen::Title;
    std::string m_route = "title";
    Label* m_speaker = nullptr;
    Label* m_dialogue = nullptr;
    int m_dialogueBaseFontSize = 30;
    // The fitted dialogue size depends only on the full line and the box;
    // RefreshHUD runs every frame, so the last answer is kept.
    struct DialogueFit {
        std::string text;
        int requested = 0;
        Rect bounds{};
        int size = 0;
    } m_dialogueFit;
    // The full line last given to a plain dialogue label as its layout
    // reference; parsing it again every frame was wasted work.
    std::string m_dialogueReferenceMarkup;
    Label* m_nvlText = nullptr;
    VBoxContainer* m_choices = nullptr;
    std::vector<std::string> m_presentedChoices;
    std::vector<bool> m_presentedChoiceDisabled;
    Label* m_mode = nullptr;
    Label* m_chapterNotice = nullptr;
    Label* m_musicNotice = nullptr;
    // The click-wait mark, and whether it follows the last glyph of the line
    // (player.clickWaitMark "lineEnd", the default) or stays where the HUD
    // places it ("corner").
    Control* m_waitGlyph = nullptr;
    bool m_waitMarkAtLineEnd = true;
    // The stock HUD's mark bobs gently while it waits (not with reduced
    // motion); a HUD of the project's own keeps its mark still.
    bool m_stockHud = false;
    bool m_waitBob = false;
    float m_waitBobSeconds = 0.0f;
    Vec2 m_waitGlyphOffset{0.0f, 0.0f};
    void PlaceWaitGlyph();
    EdgeRevealContainer* m_noticePanel = nullptr;
    EdgeRevealContainer* m_saveNotice = nullptr;
    Label* m_saveNoticeText = nullptr;
    std::string m_lastChapterTitle;
    std::optional<std::string> m_publishedChapterTitle;
    std::string m_lastMusicTitle;
    std::string m_activeDialogueEffect;
    bool m_dialogueEffectFinished = false;
    std::shared_ptr<ItemSource> m_items;
    std::vector<Binding> m_bindings;
    struct Template {
        std::optional<sdk::UiDocument> document;
        std::string sourcePath;
    };
    std::unordered_map<std::string,Template> m_templates;
    UiAssetResolver m_studioAssetResolver;
    UiComponentLoader m_studioComponentLoader;
    UiMotionLoader m_studioMotionLoader;
    std::vector<GalgameAction> m_pendingActions;
    std::vector<std::string> m_hostActionSourceIds;
    std::optional<UIRuntimeState> m_lastGameplayState;
    std::unordered_map<std::string, Visibility> m_timelineVisibilityBase;
};

}  // namespace px::ui
