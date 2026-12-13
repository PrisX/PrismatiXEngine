#pragma once

#include "Engine/Core/Result.h"
#include "Engine/Preview/PreviewSession.h"
#include "Engine/Script/ScriptHost.h"
#include "Engine/Session/RuntimeSession.h"
#include "Engine/UI/GalgameUI.h"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace px {
class Runtime;
}  // namespace px

namespace px::ui {
class ActionDispatcher;
struct BehaviorRuntimeState;
}  // namespace px::ui

namespace px::vn {
class GameCatalog;
}  // namespace px::vn

namespace px::preview {

// What the native PreviewHost and the WASM Preview share: the script host
// and the Preview session they put on a RuntimeSession, built the same way,
// with the same checkpoints, debugger and frame steps. Each host keeps its
// own transport (stdin requests, WASM exports), wire format and rendering;
// this class owns no window, no protocol and no RuntimeSession.
class PreviewRuntime {
public:
    struct Options {
        // Where Story [action] commands start, where their Preview safety
        // is looked up and where the script Action provider registers.
        ui::ActionDispatcher* actions = nullptr;
        // Where script console output goes.
        std::function<void(const script::ConsoleMessage&)> console;
        // The window size the script settings report.
        int windowWidth = 1280;
        int windowHeight = 720;
        // [action] arguments: typed arguments, or (native Preview) a JSON
        // "arguments" object when the command carries none.
        bool jsonActionArguments = false;
        // An [action] that could not start.
        std::function<void(const Status&)> actionStartFailed;
        // Resizes the host's surface for Preview Resize.
        std::function<Status(int width, int height, float scale)> resize;
        // The failure when a checkpoint with script state is restored
        // without a script host.
        diag::Diagnostic missingScriptHost;
        // The screens extensions publish their data to (ctx.ui.setData).
        ui::GalgameUI* screens = nullptr;
        // Where the screens' buttons start an extension's Actions, when that
        // is not `actions` (the native Preview Host previews UI scenes with
        // one dispatcher and plays the game's screens with another). The
        // script Action provider registers here too.
        ui::ActionDispatcher* screenActions = nullptr;
    };

    PreviewRuntime() = default;
    PreviewRuntime(const PreviewRuntime&) = delete;
    PreviewRuntime& operator=(const PreviewRuntime&) = delete;
    ~PreviewRuntime();

    // The script host (services, dialogue and Timeline marker hooks, Action
    // provider, extension commands) and the Preview session. Fails, with
    // nothing started, when the Action provider cannot register.
    Status Start(Runtime& runtime, RuntimeSession& session, Options options);
    // Destroys the Preview session and script host; script breakpoints stay
    // for the next Start.
    void Stop();

    [[nodiscard]] script::ScriptHost* Scripts() const { return m_scripts.get(); }
    [[nodiscard]] PreviewSession* Preview() const { return m_preview.get(); }

    // Story breakpoints: the requested lines that have an operation are set.
    struct StoryBreakpoints {
        nlohmann::json verified = nlohmann::json::array();
        nlohmann::json unresolved = nlohmann::json::array();
    };
    StoryBreakpoints SetStoryBreakpoints(const std::set<int>& lines);
    // Script breakpoints the host already resolved to existing lines.
    void SetScriptBreakpoints(std::vector<script::DebugBreakpoint> breakpoints);
    // Gives the script host the breakpoints set before it (re)started.
    void ReapplyScriptBreakpoints();
    [[nodiscard]] const std::vector<script::DebugBreakpoint>& ScriptBreakpoints() const {
        return m_scriptBreakpoints;
    }
    // {expression, value, available} per watch; nullopt when one is not a
    // string of at most 256 characters.
    [[nodiscard]] std::optional<nlohmann::json> EvaluateScriptWatches(
        const nlohmann::json& expressions) const;
    // The paused script's frames: {source, function, line, locals}.
    [[nodiscard]] nlohmann::json ScriptCallStack() const;

    // One frame of scripts: due callbacks, then the VM resumes when the
    // command it waited on finished.
    void AdvanceScripts(float deltaSeconds);
    // The Stage and the HUD with the scripts' retained drawing around them.
    // The Stage, then the HUD unless `drawUi` is false (the player hid it).
    void Render(ui::GalgameUI& hud, graphics::Renderer2D& renderer, bool drawUi = true);

    // The Player's reducedMotion setting, for this preview: automatic
    // direction keeps still, dialogue effects and HUD slides are off, and
    // scripts read it from their settings. Kept across applies.
    void SetReducedMotion(bool reduced);
    [[nodiscard]] bool ReducedMotion() const { return m_reducedMotion; }

    // True while the open modal route is a story overlay an extension
    // declared (ctx.ui.defineOverlay, the phone): as in the Player, the
    // Story keeps running beneath it and a click no control takes advances.
    [[nodiscard]] bool StoryOverlayOpen() const;
    // Whether a click on the game screen that no control took advances the
    // Story: on the HUD, or under a story overlay, and not at a choice.
    [[nodiscard]] bool ClickAdvancesStory(const ui::GalgameUI& hud) const;

private:
    struct ScriptCheckpoint;
    std::optional<sdk::PreviewSafety> InspectOperationSafety(
        const vn::Command& command) const;
    bool HandleExtensionCommand(const vn::Command& command);
    std::shared_ptr<const void> CaptureExternalCheckpoint() const;
    Status RestoreExternalCheckpoint(const std::shared_ptr<const void>& opaque);

    Runtime* m_runtime = nullptr;
    RuntimeSession* m_session = nullptr;
    Options m_options;
    script::ScriptServices m_services;
    std::unique_ptr<script::ScriptHost> m_scripts;
    std::unique_ptr<PreviewSession> m_preview;
    std::vector<script::DebugBreakpoint> m_scriptBreakpoints;
    std::shared_ptr<VariantObject> m_settings;
    bool m_reducedMotion = false;
    std::set<std::string> m_storyOverlays;
};

[[nodiscard]] std::string_view VMStateName(vn::VMState state);
[[nodiscard]] std::string_view PreviewSeverityName(sdk::PreviewDiagnosticSeverity severity);
// The HUD's view of the dialogue, with the speaker's name style; reduced
// motion as the session's Stage has it.
[[nodiscard]] ui::DialoguePresentation DialogueView(
    const RuntimeSession& session, const std::vector<std::string>& choices,
    const vn::GameCatalog* catalog = nullptr);
// The current choices' texts while the VM waits on a choice.
[[nodiscard]] std::vector<std::string> CurrentChoices(const RuntimeSession& session);
// The captured game state's session variables whose values are booleans,
// numbers or strings, by name.
[[nodiscard]] nlohmann::json ScalarVariablesJson(const RuntimeSession::GameState& state);
// A bounded diagnostic snapshot of a captured game state (schema revision 1),
// at most itemLimit entries per list.
[[nodiscard]] nlohmann::json RuntimeSnapshotJson(
    const RuntimeSession::GameState& state, std::size_t itemLimit,
    const ui::BehaviorRuntimeState& behavior, std::string_view behaviorSource);

}  // namespace px::preview
