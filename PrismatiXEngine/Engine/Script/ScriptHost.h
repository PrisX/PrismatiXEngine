#pragma once

#include "Engine/Core/Result.h"
#include "Engine/Script/ScriptState.h"
#include "Engine/Script/ScriptRenderTree.h"
#include "Engine/UI/Actions/ActionDispatcher.h"
#include "Engine/VN/Runtime/LineFilter.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace px::animation {
class TimelinePlayer;
}
namespace px::audio {
class AudioEngine;
}
namespace px::graphics {
class Renderer2D;
struct ScreenTransitionSpec;
}
namespace px::platform {
class HttpClient;
}
namespace px::io {
class VFS;
}
namespace px::vn {
class CommandRegistry;
}
namespace px::progress {
class GlobalProfile;
}
namespace px::ui {
class UIRouter;
}
namespace px::vn {
struct Command;
class Dialogue;
class Stage;
class VariableStore;
}
namespace px {
class Input;
}

namespace px::script {

// Recursive JSON-compatible payload. Variant's non-JSON resource/token values
// are rejected by extension event conversion, keeping this wire contract typed.
using EventPayload = Variant;

enum class ConsoleLevel {
    Info,
    Warning,
    Error,
};

// Why a running extension handler (a Story command or UI Action that is
// waiting on an engine wait) is cancelled. The handler's abort signal fires
// with an AbortError whose `kind` is CancellationKind(reason).
enum class CancellationReason : std::uint8_t {
    Cancelled,  // the engine cancelled the Action without a narrower reason
    Restart,    // the Action was pressed again with reentry "restart"
    Closed,     // the UI scene (route) that started the Action was replaced
    Skip,       // Skip passed over a Story command that holds the Story
    Rollback,   // rollback replaced the running handlers
    Load,       // a save or checkpoint replaced the running handlers
    Reset,      // the host restarted (Preview restart, explicit reset)
    Reload,     // the extension was loaded again
    Shutdown,   // the runtime is shutting down
};

[[nodiscard]] constexpr std::string_view CancellationKind(
    const CancellationReason reason) noexcept {
    switch (reason) {
        case CancellationReason::Cancelled: return "cancelled";
        case CancellationReason::Restart: return "restart";
        case CancellationReason::Closed: return "closed";
        case CancellationReason::Skip: return "skip";
        case CancellationReason::Rollback: return "rollback";
        case CancellationReason::Load: return "load";
        case CancellationReason::Reset: return "reset";
        case CancellationReason::Reload: return "reload";
        case CancellationReason::Shutdown: return "shutdown";
    }
    return "cancelled";
}

struct ConsoleMessage {
    ConsoleLevel level = ConsoleLevel::Info;
    std::string text;
    std::string source;
    int line = 0;
};

struct ScriptServices {
    io::VFS* vfs = nullptr;
    graphics::Renderer2D* renderer = nullptr;
    audio::AudioEngine* audio = nullptr;
    progress::GlobalProfile* profile = nullptr;
    // Called after a script changes the profile (an unlock, a seen mark,
    // ctx.state.defineGlobal), so the host writes it out soon.
    std::function<void()> profileChanged;
    px::Input* input = nullptr;
    vn::Stage* stage = nullptr;
    vn::VariableStore* variables = nullptr;
    ui::UIRouter* routes = nullptr;
    animation::TimelinePlayer* timeline = nullptr;
    // Where extension manifests register their commands: the RuntimeSession's
    // registry (RuntimeSession::SharedCommands), so the commands are known
    // where that session compiles and runs them. Empty uses the
    // process-wide vn::CommandRegistry::Global().
    std::shared_ptr<vn::CommandRegistry> commands;
    // Canonical RuntimeSession-owned loader. Keeping asset traversal outside
    // the language host makes .pxanim and nested .pxtimeline resolution,
    // validation, and ResourceId identity identical in Player and Preview.
    std::function<Result<std::string>(const std::string& path)>
        loadAnimationAsset;
    // RuntimeSession::PlayScreenTransition: the Story's whole-screen
    // transition, held until the Stage's new pictures are decoded.
    std::function<std::uint64_t(const graphics::ScreenTransitionSpec& spec)>
        playScreenTransition;
    // Player-owned services remain capability-gated and opaque to JavaScript.
    std::function<bool(int slot)> requestSave;
    std::function<bool(int slot)> requestLoad;
    std::function<bool(int slot)> deleteSave;
    std::function<Variant(int slot)> querySave;
    std::function<Variant(int count)> listSaves;
    // Player-owned VN presentation models. These callbacks deliberately
    // return JSON-compatible snapshots so authored UI can render the current
    // session without reaching into VM, Backlog, or GameSettings internals.
    std::function<Variant()> queryDialogue;
    std::function<Variant()> queryChoices;
    std::function<Variant()> queryBacklog;
    std::function<Variant()> querySettings;
    // A script-authored line uses the containing Story command's stable
    // source/operation identity and the VM's ordinary say semantics.
    std::function<Status(const vn::Command&)> presentScriptSay;
    std::function<bool()> advanceDialogue;
    std::function<bool(int index)> selectChoice;
    // Story flow from extension commands. `storyLabelExists`: the Story has
    // this label (ctx.session.jump/call check it when called). When a
    // command ends, `redirectStory` jumps to (call false) or calls `label`,
    // and `storeCommandResult` puts what the handler returned in the
    // variable its `-> name` names (the command's "$result" argument).
    std::function<bool(std::string_view label)> storyLabelExists;
    std::function<Status(const vn::Command& command, bool call,
                         const std::string& label)> redirectStory;
    std::function<Status(const vn::Command& command, const Variant& value)>
        storeCommandResult;
    std::function<bool(std::uint64_t sequence)> replayBacklogVoice;
    std::function<bool(std::uint64_t sequence)> rollbackBacklog;
    std::function<bool(std::string_view name, const Variant& value)> updateSetting;
    // Presentation data for the project's screens (ctx.ui.setData): writes
    // `path` (always under "ext.") into the UI ViewModel, defining it first
    // when no screen data has that path yet. Never saved: an extension
    // publishes it again from its saved state after a load.
    std::function<Status(const std::string& path, const Variant& value)> setUiData;
    std::function<std::optional<Variant>(const std::string& path)> readUiData;
    // A short notice where the HUD shows chapter titles (ctx.ui.notify),
    // for `seconds`; false where there is no HUD to show it.
    std::function<bool(const std::string& text, float seconds)> showNotice;
    // Declares `route` a story overlay (ctx.ui.defineOverlay): shown as a
    // modal, it replaces the HUD while the Story keeps running beneath it.
    // False where the host has no such routes.
    std::function<bool(const std::string& route)> defineStoryOverlay;
    std::function<std::uint64_t(const std::string& path, float volume,
                                bool skippable)> playVideo;
    std::function<bool(std::uint64_t handle)> pauseVideo;
    std::function<bool(std::uint64_t handle)> resumeVideo;
    std::function<bool(std::uint64_t handle)> stopVideo;
    std::function<bool(std::uint64_t handle)> skipVideo;
    std::function<std::string(std::uint64_t handle)> videoStatus;
    std::function<std::string(std::uint64_t handle)> videoError;
    // ctx.net.fetch for extensions with the "net" capability, to the origins
    // their manifest declares. Absent (previews): fetch says it cannot.
    platform::HttpClient* http = nullptr;
    std::function<void(const ConsoleMessage&)> console;
    // Folders holding `<extension id>/<library>` for native extensions (the
    // distribution's Plugins folder). PRISMATIX_NATIVE_PLUGIN_PATH comes first.
    std::vector<std::string> nativePluginDirectories;
    // Android: the package folder (in the APK's assets) whose
    // `<extension id>/` files are copied into the last of
    // nativePluginDirectories before the library is loaded from there
    // (native::CopyBundledFiles). Empty: nothing is copied.
    std::string nativePluginAssets;
    // False in the Preview (Preview Host, WASM Preview): native
    // libraries are never loaded there, and an extension that has one is told
    // so (its services are missing) instead of failing a signature check.
    bool loadNativeLibraries = true;
    // Seeds every extension's `ctx.random` (mixed with its id); unset, each
    // new session draws a seed from the system. QA and tests set it.
    std::optional<std::uint64_t> randomSeed;
};

struct DebugBreakpoint {
    std::string source;
    int line = 0;
};

struct DebugVariable {
    std::string name;
    std::string value;
};

struct DebugFrame {
    std::string source;
    std::string function;
    int line = 0;
    std::vector<DebugVariable> locals;
};

struct DebugSnapshot {
    bool paused = false;
    std::string reason;
    std::vector<DebugFrame> frames;
};

// Embedded, Node-free JavaScript backend. QuickJS implementation details stay
// behind the pimpl so the runtime contract does not expose a vendor ABI.
class ScriptHost {
public:
    explicit ScriptHost(const ScriptServices& services);
    ~ScriptHost();

    ScriptHost(const ScriptHost&) = delete;
    ScriptHost& operator=(const ScriptHost&) = delete;

    [[nodiscard]] std::string_view BackendId() const noexcept {
        return "javascript";
    }

    bool RunFile(const std::string& vfsPath);
    bool RunString(const std::string& source,
                   const std::string& sourceName = "<script>");
    bool LoadExtensionManifest(const std::string& manifestPath);
    bool LoadExtensionIndex(const std::string& indexPath);
    Status Emit(const std::string& event,
                const EventPayload& payload = {});
    bool InvokeCommand(const vn::Command& command);
    // The line through every line filter (Engine.FilterLines), this realm's
    // then each extension's in load order. A filter that throws, returns
    // something other than a string or takes too long leaves the line as it
    // was and is reported once. Filters may not call the engine.
    [[nodiscard]] std::string FilterLine(const vn::LineFilterInput& line);
    [[nodiscard]] bool HasLineFilter() const;
    [[nodiscard]] std::shared_ptr<ui::IActionProvider> CreateActionProvider();
    void Update(float deltaSeconds);
    bool AdvanceDialogueWait(vn::Dialogue& dialogue);
    // True while a Story command's handler waits for the player to click
    // past the line it showed (ctx.session.say); a click is AdvanceDialogueWait.
    [[nodiscard]] bool WaitsForDialogue() const;
    void RenderRetained(RenderPhase phase);
    [[nodiscard]] bool HasPendingCommand() const;
    [[nodiscard]] bool HasPendingAction() const;
    [[nodiscard]] PendingCommandsState CapturePending() const;
    Status RestorePending(const PendingCommandsState& state);
    [[nodiscard]] PendingActionsState CapturePendingActions() const;
    Status RestorePendingActions(const PendingActionsState& state);
    [[nodiscard]] Result<ExtensionStates> CaptureExtensionState();
    Status RestoreExtensionState(const ExtensionStates& state);
    // Restores command and Action continuations as one checkpoint. The
    // handlers running before the call are cancelled first with `replaced`
    // (their abort listeners and finally blocks run before the checkpoint is
    // replayed, so whatever they write is overwritten by the restored state);
    // nullopt drops them silently. `savedState`, when given, is the
    // extensions' saved state (ctx.state) of the same checkpoint: it is put
    // back after the cancellation and before the replay, so a replayed
    // handler reads the state the save kept, not the state being left. The
    // caller restores it again after this call, which also undoes what the
    // replay wrote. If either replay fails, every realm is returned to the
    // exact checkpoint that was active before this call.
    Status RestoreCheckpoint(const PendingCommandsState& commands,
                             const PendingActionsState& actions,
                             std::optional<CancellationReason> replaced =
                                 CancellationReason::Load,
                             const ExtensionStates* savedState = nullptr);
    // Cancels every running command and Action in every realm.
    void CancelPending() { CancelPending(CancellationReason::Reset); }
    void CancelPending(CancellationReason reason);
    // Cancels only the running Story commands; true when one was cancelled.
    bool CancelPendingCommands(CancellationReason reason);
    std::vector<DebugBreakpoint> SetDebugBreakpoints(
        std::vector<DebugBreakpoint> breakpoints);
    bool DebugPause();
    bool DebugContinue();
    bool DebugStep();
    [[nodiscard]] std::optional<DebugVariable> EvaluateDebugWatch(
        std::string_view expression) const;
    [[nodiscard]] const DebugSnapshot& CaptureDebugState() const;

    [[nodiscard]] bool HasAction(std::string_view action) const;
    Status InvokeAction(const ui::ActionInvocation& invocation);
    ui::ProviderActionStart StartAction(const ui::ActionInvocation& invocation);
    [[nodiscard]] ui::ActionExecutionState ActionState(std::uint64_t handle) const;
    void CancelAction(std::uint64_t handle,
                      CancellationReason reason = CancellationReason::Cancelled);
    // Live native event listeners of this realm (all events when empty),
    // including those of its extension realms.
    [[nodiscard]] std::size_t ListenerCount(std::string_view event = {}) const;

    // Emits "dialogue.line" once for every backlog line added since the
    // last call, oldest first (when some extension listens). A load or
    // rollback (the backlog's newest line is older than the last one
    // delivered) starts again from the restored backlog without repeating
    // it. AdvanceScriptFrame calls it every frame.
    void DeliverDialogueLines();

private:
    // Resolves the handler waiting on the prompt `route` (ctx.ui.prompt) in
    // this realm or one of its extension realms; false when none waits.
    bool ResolvePromptInTree(std::string_view route, const Variant& value);
    bool RunModuleFile(const std::string& vfsPath);
    bool LoadExtensionManifestIntoCurrentRealm(const std::string& manifestPath);
    Status RestorePendingInCurrentRealm(const PendingCommandsState& state);
    Status RestorePendingActionsInCurrentRealm(const PendingActionsState& state);
    [[nodiscard]] Result<ExtensionStates> CaptureExtensionStateInCurrentRealm();
    Status RestoreExtensionStateInCurrentRealm(const ExtensionStates& state);
    Status RestoreExtensionStateUnchecked(const ExtensionStates& state);
    Status DispatchEventInCurrentRealm(const std::string& event,
                                       const EventPayload& payload);
    void FlushCancellations();

    class Impl;
    std::unique_ptr<Impl> m_impl;
};

// Creates the embedded JavaScript host.
[[nodiscard]] std::unique_ptr<ScriptHost> CreateScriptHost(
    const ScriptServices& services);

// Installs the one canonical Timeline marker -> script event adapter used by
// Player and every Preview host. The getter is evaluated at delivery time so
// hosts may bind the bridge before or after constructing their ScriptHost.
void BindTimelineMarkerEvents(
    animation::TimelinePlayer& timeline,
    std::function<ScriptHost*()> host);

}  // namespace px::script
