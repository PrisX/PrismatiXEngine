#pragma once

#include "Engine/Audio/AudioEngine.h"
#include "Engine/Animation/Timeline.h"
#include "Engine/Core/Result.h"
#include "Engine/Graphics/AssetCache.h"
#include "Engine/Graphics/Renderer2D.h"
#include "Engine/IO/VFS.h"
#include "Engine/SDK/RuntimeIr.h"
#include "Engine/SDK/SourceMap.h"
#include "Engine/UI/UIRouter.h"
#include "Engine/UI/UIRuntimeState.h"
#include "Engine/VN/Runtime/Backlog.h"
#include "Engine/VN/Runtime/Dialogue.h"
#include "Engine/VN/Runtime/Stage.h"
#include "Engine/VN/Runtime/VariableStore.h"
#include "Engine/VN/Runtime/VM.h"

#include <set>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace px {

// The authoritative gameplay assembly used by both the shipped Player and the
// Editor Preview. Hosts provide platform/render services and only inject
// diagnostics, hot reload, and product-specific UI callbacks around it.
class RuntimeSession {
public:
    struct Services {
        io::VFS& vfs;
        audio::AudioEngine& audio;
        graphics::Renderer2D& renderer;
        graphics::AssetCache& assets;
        // The extension command registry. Left empty, the session owns one
        // (built-ins only); a host shares it with its script host
        // (ScriptServices::commands) so extensions register where this
        // session compiles and runs them.
        std::shared_ptr<vn::CommandRegistry> commands{};
    };

    struct GameState {
        vn::VMRuntimeState vm;
        // Memory-applied Runtime IR has no VFS source to reload. Checkpoints
        // retain the compiled program so restore is transport-independent.
        std::shared_ptr<const vn::Program> runtimeProgram;
        vn::DialogueSnapshot dialogue;
        std::unordered_map<std::string, vn::Value> typedVariables;
        vn::Stage::RuntimeState stage;
        audio::AudioEngine::RuntimeState audio;
        std::vector<vn::BacklogEntry> backlog;
        ui::RouteState routes;
        std::vector<animation::PlaybackState> timelines;
        std::vector<animation::AnimationClip> animationClips;
        ui::UIRuntimeState ui;
        std::uint64_t playtimeMs = 0;
        // Loaded from a save file: fades in progress end at once (a save made
        // during a transition loads to its end state) and music starts by the
        // load policy. Otherwise (rollback, a language switch) the state comes
        // back exactly and music already playing the saved track plays on.
        // Never saved.
        bool loadedFromSave = false;
    };

    struct PreparedRestore {
        GameState state;
        std::uint64_t nowMs = 0;
    };

    explicit RuntimeSession(Services services);

    bool StartScenario(const std::string& scriptPath, bool resetVariables = true);
    bool StartScenarioText(std::string_view text, const std::string& scriptPath,
                           bool resetVariables = true);
    bool StartRuntimeIr(const std::string& sourcePath,
                        bool resetVariables = true);
    bool StartPreparedRuntimeIr(std::shared_ptr<const vn::Program> program,
                                const std::string& sourcePath,
                                bool resetVariables = true);
    bool StartRuntimeIrText(std::string_view text, const std::string& sourcePath,
                            bool resetVariables = true);
    [[nodiscard]] std::shared_ptr<const vn::Program> PrepareRuntimeIr(
        const std::string& sourcePath);
    Status LoadSourceMap(const std::string& sourcePath);
    Status SetSourceMapText(std::string_view text,
                            const std::string& sourcePath);
    // Packaged builds have already validated source maps during packaging.
    // Keep their large debug metadata off the startup path and materialize it
    // only if a runtime diagnostic actually needs authored source locations.
    void DeferSourceMap(std::string sourcePath,
                        std::string expectedDocumentId = {}) {
        m_sourceMap.reset();
        m_sourceMapPath = std::move(sourcePath);
        m_deferredSourceMapDocumentId = std::move(expectedDocumentId);
    }
    // Commits an already strictly parsed source map. Used with transactional
    // program replacement so no fallible parsing remains after state commit.
    void CommitSourceMap(sdk::SourceMapDocument document,
                         std::string sourcePath) {
        m_sourceMap = std::move(document);
        m_sourceMapPath = std::move(sourcePath);
        m_deferredSourceMapDocumentId.clear();
    }
    // The authored source of one Runtime IR operation of the running program,
    // loading a deferred source map on first use; nullptr when unknown.
    [[nodiscard]] const sdk::SourceMapMapping* SourceMapping(std::string_view operationId);
    // Whether a source map is loaded, or set to load on first use.
    [[nodiscard]] bool HasSourceMap() const { return m_sourceMap.has_value() || !m_sourceMapPath.empty(); }
    // The files the session reads (the game's package, or a preview's memory).
    [[nodiscard]] io::VFS& Files() { return m_services.vfs; }
    [[nodiscard]] std::shared_ptr<const vn::Program> RuntimeProgramIdentity() const {
        return m_runtimeProgramIdentity;
    }
    vn::ProgramPatchStatus PatchRuntimeIrText(std::string_view text,
                                              const std::string& sourcePath);
    // The linked program of a Runtime IR document ParseRuntimeIr accepted,
    // checked as StartRuntimeIrText checks it (its strings are moved, not
    // copied); null when it is rejected, with LastStartDiagnostics saying why.
    // One program serves a patch and, if that is refused, a start.
    [[nodiscard]] std::shared_ptr<const vn::Program> PrepareRuntimeIrDocument(
        sdk::RuntimeIrDocument document, const std::string& sourcePath);
    // PatchRuntimeIrText with a prepared program, which is kept when refused.
    vn::ProgramPatchStatus PatchPreparedRuntimeIr(
        std::shared_ptr<const vn::Program> program, const std::string& sourcePath);
    vn::ProgramSeekStatus SeekRuntimeIrOperation(
        std::string_view text, const std::string& sourcePath,
        int operationIndex);
    [[nodiscard]] const std::vector<diag::Diagnostic>& LastStartDiagnostics() const {
        return m_lastStartDiagnostics;
    }
    // `realDeltaSeconds`: the frame's real elapsed time (Stage::Update).
    void Update(std::uint64_t nowMs, float deltaSeconds, float realDeltaSeconds);
    void Update(std::uint64_t nowMs, float deltaSeconds) {
        Update(nowMs, deltaSeconds, deltaSeconds);
    }
    void Advance();
    void SetDialogueAdvanceHandler(std::function<bool(vn::Dialogue&)> handler) {
        m_dialogueAdvanceHandler = std::move(handler);
    }
    void SelectChoice(int index);

    // Rollback checkpoints are taken per line and do not need the backlog.
    [[nodiscard]] GameState CaptureState(std::uint64_t playtimeMs = 0,
                                         bool includeBacklog = true) const;
    [[nodiscard]] Result<PreparedRestore> PrepareRestore(
        const GameState& state, std::uint64_t nowMs = 0);
    Status CommitRestore(PreparedRestore prepared);
    Status RestoreState(const GameState& state, std::uint64_t nowMs = 0);

    [[nodiscard]] vn::CommandRegistry& Commands() { return *m_commands; }
    [[nodiscard]] const vn::CommandRegistry& Commands() const { return *m_commands; }
    [[nodiscard]] const std::shared_ptr<vn::CommandRegistry>& SharedCommands() const {
        return m_commands;
    }
    [[nodiscard]] vn::VM& VM() { return m_vm; }
    [[nodiscard]] const vn::VM& VM() const { return m_vm; }
    [[nodiscard]] vn::Stage& Stage() { return m_stage; }
    [[nodiscard]] const vn::Stage& Stage() const { return m_stage; }
    // Development games: a Story whose catalogued picture is missing still
    // loads, and the Stage draws a labelled stand-in in its place.
    void SetMissingPicturesAllowed(const bool allowed) { m_missingPicturesAllowed = allowed; }
    [[nodiscard]] vn::Dialogue& Dialogue() { return m_dialogue; }
    [[nodiscard]] const vn::Dialogue& Dialogue() const { return m_dialogue; }
    [[nodiscard]] vn::VariableStore& Variables() { return m_variables; }
    [[nodiscard]] const vn::VariableStore& Variables() const { return m_variables; }
    [[nodiscard]] vn::Backlog& Backlog() { return m_backlog; }
    [[nodiscard]] const vn::Backlog& Backlog() const { return m_backlog; }
    [[nodiscard]] audio::AudioEngine& Audio() { return m_services.audio; }
    [[nodiscard]] const audio::AudioEngine& Audio() const { return m_services.audio; }
    [[nodiscard]] graphics::AssetCache& Assets() { return m_services.assets; }
    [[nodiscard]] const graphics::AssetCache& Assets() const {
        return m_services.assets;
    }
    [[nodiscard]] ui::UIRouter& Routes() { return m_routes; }
    [[nodiscard]] const ui::UIRouter& Routes() const { return m_routes; }
    [[nodiscard]] animation::TimelinePlayer& Timeline() { return m_timeline; }
    [[nodiscard]] const animation::TimelinePlayer& Timeline() const { return m_timeline; }
    [[nodiscard]] Result<resource::ResourceId> LoadAnimationAsset(
        const std::string& path);
    [[nodiscard]] Result<animation::PlaybackHandle> PlayAnimationAsset(
        const std::string& path,bool await=false,float speed=1.0f);
    [[nodiscard]] Result<animation::PlaybackHandle> PlayTimelineAsset(
        const std::string& path,bool await=false,float speed=1.0f);
    [[nodiscard]] Result<animation::PlaybackHandle> PlayTimelineText(
        std::string_view text, const std::string& sourcePath,
        bool await=false, float speed=1.0f);
    // A whole-screen transition from the last presented frame, as the Story's
    // [transition] and transition= on a stage command play it (extensions
    // too): it holds on that frame until the Stage's new pictures are
    // decoded. Skipping, seeking and a load land on the end state at once
    // (handle 0).
    [[nodiscard]] graphics::ScreenEffectHandle PlayScreenTransition(
        const graphics::ScreenTransitionSpec& spec);
    using AnimationTargetValidator = std::function<Status(
        const animation::TrackBinding&, const Variant&,
        const ui::UIRuntimeState&)>;
    void SetAnimationTargetHandler(
        animation::TargetKind kind, animation::TimelinePlayer::Apply handler,
        AnimationTargetValidator validator = {}) {
        m_animationHandlers[kind] = std::move(handler);
        if (validator) m_animationValidators[kind] = std::move(validator);
        else m_animationValidators.erase(kind);
    }
    // RuntimeSession owns built-in command execution. Player and Preview may
    // inject presentation and extension behaviour without replacing it.
    void SetExtensionCommandHandler(std::function<bool(const vn::Command&)> handler) {
        m_extensionCommandHandler = std::move(handler);
    }
    void SetRoutePresentationHandler(
        std::function<void(std::string_view route, std::string_view operation)> handler) {
        m_routes.SetPresentationHandler(std::move(handler));
    }
    void SetUIStateHandler(
        std::function<ui::UIRuntimeState()> capture,
        std::function<Status(const ui::UIRuntimeState&)> restore,
        std::function<Status(const ui::UIRuntimeState&)> validate = {}) {
        m_captureUIState = std::move(capture);
        m_restoreUIState = std::move(restore);
        m_validateUIState = std::move(validate);
    }

private:
    Services m_services;
    std::shared_ptr<vn::CommandRegistry> m_commands;
    vn::Dialogue m_dialogue;
    vn::VariableStore m_variables;
    vn::Backlog m_backlog;
    vn::Stage m_stage;
    bool m_missingPicturesAllowed = false;
    vn::VM m_vm;
    ui::UIRouter m_routes;
    animation::TimelinePlayer m_timeline;
    std::string m_preloadScript;
    int m_preloadPc=-1;
    bool m_preloadFastForward=false;
    void PreloadUpcomingVisuals();
    std::unordered_map<animation::TargetKind,animation::TimelinePlayer::Apply> m_animationHandlers;
    std::unordered_map<animation::TargetKind,AnimationTargetValidator> m_animationValidators;
    std::function<bool(const vn::Command&)> m_extensionCommandHandler;
    std::function<bool(vn::Dialogue&)> m_dialogueAdvanceHandler;
    std::function<ui::UIRuntimeState()> m_captureUIState;
    std::function<Status(const ui::UIRuntimeState&)> m_restoreUIState;
    std::function<Status(const ui::UIRuntimeState&)> m_validateUIState;
    std::optional<animation::PlaybackHandle> m_awaitingTimeline;
    void HoldTransitionForImages(graphics::ScreenEffectHandle handle);
    // A whole-screen transition held on its first frame (the last frame
    // before the change) until the Stage's new pictures are decoded.
    std::uint64_t m_transitionAwaitingImages = 0;
    std::uint64_t m_transitionHeldSinceNs = 0;
    // Set by a load until the Story's next step: transitions land at once.
    bool m_landOnEndState = false;
    bool m_awaitingStageMotion = false;
    bool m_externalResumePending = false;
    std::vector<diag::Diagnostic> m_lastStartDiagnostics;
    std::shared_ptr<const vn::Program> m_runtimeProgramIdentity;
    std::optional<sdk::SourceMapDocument> m_sourceMap;
    std::string m_sourceMapPath;
    std::string m_deferredSourceMapDocumentId;

    bool ExecuteCommand(const vn::Command& command);
    bool EnsureSourceMapLoaded();
    Status ApplyState(const GameState& state, std::uint64_t nowMs);
    std::optional<vn::Program> CompileRuntimeIrText(
        std::string_view text, const std::string& sourcePath);
    std::optional<vn::Program> CompileRuntimeIrDocument(
        sdk::RuntimeIrParseResult parsed, const std::string& sourcePath);
    // Either parse result: the public document or a binary file's views.
    template <typename Parsed>
    std::optional<vn::Program> CompileParsedRuntimeIr(Parsed& parsed, const std::string& sourcePath);
    Result<resource::ResourceId> LoadAnimationAssetRecursive(
        const std::string& path,
        std::optional<resource::ResourceId> expectedId,
        std::vector<std::string>& stack);
};

}  // namespace px
