// The WASM Preview (PrismatiXPreviewWasm, PreviewWasmMain.cpp): one preview
// session the Studio drives through the px_preview_* exports. Its members are
// defined in WasmPreview.cpp (construction, frames and the project's
// presentation), WasmPreviewApply.cpp (apply and patch), WasmPreviewControl.cpp
// (control requests) and WasmPreviewUi.cpp (screens, routes and UI actions).
#pragma once

#include "Engine/Preview/PreviewProtocol.h"
#include "Engine/Preview/LocalizationPreview.h"
#include "Engine/Preview/ProgressionPreview.h"
#include "Engine/Preview/PreviewRuntime.h"
#include "Engine/Preview/HudStatePreview.h"
#include "Engine/Preview/UiSampleData.h"

#include "Engine/Runtime.h"
#include "Engine/SDK/RuntimeIr.h"
#include "Engine/SDK/Ui.h"
#include "Engine/Session/RuntimeSession.h"
#include "Engine/Session/StoryDebugger.h"
#include "Engine/Text/Typography.h"
#include "Engine/UI/Actions/BuiltInActionProvider.h"
#include "Engine/UI/GalgameUI.h"
#include "Engine/UI/StoryVariableData.h"
#include "Engine/VN/GameCatalog.h"
#include "Engine/VN/Runtime/VariableStore.h"

#include <cstdint>
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <SDL3/SDL_pixels.h>
#include <SDL3/SDL_surface.h>
#include <SDL3/SDL_video.h>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace px::preview_wasm {

using Json = nlohmann::json;

// The wire name of a preview session status ("applied", "patched", ...).
std::string_view PreviewStatusName(px::sdk::PreviewSessionStatus status);
// A preview session diagnostic as the protocol's JSON object.
Json PreviewDiagnosticJson(const px::sdk::PreviewSessionDiagnostic& diagnostic,
                           std::string_view fallbackDocumentId = {});

class WasmPreview final {
public:
    explicit WasmPreview(const char* optionsUtf8);

    // Room for the next apply's Runtime IR, which the host writes here
    // instead of escaping it into the envelope: one copy of a large story's
    // text in the heap instead of three (envelope, parse buffer, request).
    char* StageRuntimeIr(const std::size_t byteLength);
    int Apply(const char* envelopeUtf8, const bool patch);
    int Control(const char* envelopeUtf8);
    int Resize(const int width, const int height, const double dpr,
               const bool visible);
    int Tick(const double);

    // The last frame a memory surface drew: {serial, width, height, RGBA
    // pixels address in wasm32 memory} as four 32-bit words, valid until the
    // next tick.
    const std::uint32_t* Frame() const { return m_frameHeader.data(); }

    const char* DrainEvents() {
        m_drained = m_protocol.DrainEvents();
        return m_drained.c_str();
    }

private:
    static constexpr std::size_t kRuntimeSnapshotItemLimit = 128;

    struct ProjectPresentation {
        std::string locale;
        std::vector<std::string> fonts;
        std::unordered_map<std::string, std::string> strings;
    };

    // What the native Preview and the Player take from the compiled project
    // besides the story: the canvas built-in screens lay out on, the
    // authored UI routes (uiEntryPoints) and the default locale's strings and
    // font chain. A part that cannot be read is reported and left out.
    ProjectPresentation LoadProjectPresentation(
        const std::string& projectManifest, const std::string& documentId);
    // A locale of the compiled project (Content/Localization/<locale>.json):
    // its strings and the fonts of its chain that the build has. Nullopt
    // when the project has no such locale.
    std::optional<ProjectPresentation> ReadProjectLocale(const std::string& locale);
    // The UI in `presentation.locale`, as the Player shows it: stock screen
    // text (a project string ui.<key> replaces the engine's), project
    // strings as strings.<key> UI data and the Story's text filter, the
    // font chain and the characters' names.
    void ApplyUiLocale(const ProjectPresentation& presentation);
    // The UI's default font for a locale's font chain, as the Player sets it.
    void ApplyUiFont(const std::vector<std::string>& localeFonts);
    // uiLocale of an apply: a tag, or {locale, strings?, fonts?}; strings and
    // fonts left out come from the project's locale of that tag, and a UI
    // string that locale lacks (or leaves empty) from the source language.
    void ApplyRequestedUiLocale(const std::string& uiLocaleJson, const std::string& documentId);
    // One screen with sample data (uiScreen): title, hud, dialogue, choice,
    // nvl, the HUD states input, confirm, auto, skip and hidden, save, load,
    // backlog, gallery, settings, licenses or an authored route.
    px::Status PresentSampleScreen(const std::string& screen);
    // Story variables (vars.<name>, ...) and the sample's extension data on
    // the screens: in a one-screen preview the sample's values until the
    // Story has run to a line, otherwise the Story's own.
    void PublishStoryData(const std::vector<px::vn::CatalogVariable>& variables, bool define);
    // Project pictures the built-in samples may show (backgrounds, CGs).
    std::vector<std::string> ProjectPictures(const std::string& projectManifest,
                                             const px::vn::GameCatalog& catalog);

    // Copies the software renderer's window surface (what SDL presented)
    // into m_frame as RGBA bytes.
    void CaptureFrame();

    template <typename PreviewResult>
    void EmitPreviewDiagnostics(
        const PreviewResult& result,
        const std::string_view fallbackCode) {
        Json diagnostics = Json::array();
        for (const auto& diagnostic : result.diagnostics) {
            Json entry = PreviewDiagnosticJson(
                diagnostic, m_protocol.DocumentId());
            if (diagnostic.code.empty()) entry["code"] = fallbackCode;
            diagnostics.push_back(std::move(entry));
        }
        if (diagnostics.empty())
            diagnostics.push_back(
                {{"severity", "error"},
                 {"code", fallbackCode},
                 {"category", "Preview.Session"},
                 {"message", "Preview session operation was rejected."},
                 {"details", PreviewStatusName(result.status)}});
        m_protocol.Emit("diagnostics",
                        Json{{"diagnostics", std::move(diagnostics)}}.dump());
        (void)m_core.Preview()->Events();
    }
    px::Status EnsurePreviewRoute(const std::string_view route);
    px::Status PresentPreviewScreen(const std::string_view requestedRoute);
    px::Status OpenPreviewOverlay(const std::string_view route);
    void PresentPreviewRoute(const std::string_view route,
                             const std::string_view operation);
    void UpdatePlaybackModes(const std::uint64_t nowMs);
    static std::optional<int> ParseInteger(const std::string& text);
    static std::optional<bool> ParseBoolean(const std::string& text);
    static std::optional<std::string> InvocationArgument(
        const px::ui::ActionInvocation& invocation,
        const std::string_view name);
    px::Status UiFailure(std::string code, std::string message,
                         std::string details = {},
                         std::string quickFix = {}) const;
    px::Status UnsupportedUiCapability(
        const std::string_view action, const std::string_view capability,
        const std::string_view message, const bool nativeCheckAvailable,
        const std::string_view suggestion);
    px::ui::DialoguePresentation CurrentDialogueView() const;
    std::vector<px::ui::GalgameItem> PreviewSaveItems(
        const bool saveMode) const;
    std::vector<px::ui::GalgameItem> PreviewBacklogItems() const;
    std::vector<px::ui::GalgameItem> PreviewGalleryItems() const;
    void EmitUiActionApplied(
        const std::string_view action, const std::string_view argument,
        const px::ui::ActionContext* context = nullptr);
    px::Status ExecuteUiAction(
        const px::ui::ActionInvocation& invocation);
    px::Status ExecuteUiAction(
        const std::string_view action, const std::string& argument,
        const px::ui::ActionContext* context = nullptr);

    template <typename TResult>
    void EmitStatusDiagnostics(const TResult& status,
                               const std::string_view fallbackCode) {
        Json diagnostics = Json::array();
        for (const auto& diagnostic : status.Diagnostics()) {
            diagnostics.push_back(
                {{"severity", "error"},
                 {"code", diagnostic.code.empty()
                              ? std::string(fallbackCode)
                              : diagnostic.code},
                 {"category", diagnostic.category.empty()
                                  ? "Preview.Script"
                                  : diagnostic.category},
                 {"message", diagnostic.message},
                 {"details", diagnostic.details},
                 {"source",
                  {{"documentId", m_protocol.DocumentId()},
                   {"blockId", diagnostic.source.nodeId},
                   {"path", diagnostic.source.path},
                   {"property", diagnostic.source.property},
                   {"line", diagnostic.source.line}}}});
        }
        if (diagnostics.empty()) {
            diagnostics.push_back(
                {{"severity", "error"},
                 {"code", fallbackCode},
                 {"category", "Preview.Script"},
                 {"message", "WASM script Runtime rejected this operation."}});
        }
        m_protocol.Emit("diagnostics",
                        Json{{"diagnostics", diagnostics}}.dump());
    }
    // Loads the project's `extensions` (project.pxproject), in its order,
    // as the Preview Host does; runtimeFiles' manifests must be among them.
    bool InstallRuntimeFiles(const std::string& filesJson, const std::string& projectManifest);
    void EmitControlDiagnostic(const std::string_view code,
                               const std::string_view message);
    void EmitDebugControlResult(
        const std::string_view action, const bool includeSnapshot,
        Json breakpointLines = nullptr,
        Json unresolvedBreakpoints = nullptr,
        Json extra = Json::object());
    void EmitScriptDebugStateIfChanged();
    // The Story debugger's stops and the story's end, as "debug" events
    // {"kind": "storyDebug", "event": {...}}.
    void EmitStoryDebugEvents();
    void EmitFocus(const bool force);

    px::preview::PreviewProtocol m_protocol;
    px::Runtime m_runtime;
    std::unique_ptr<px::RuntimeSession> m_session;
    px::ui::GalgameUI m_hud;
    px::ui::StoryVariableData m_variableData;
    // After m_session and m_hud: stopped before the session it runs on and
    // the Action dispatcher its provider is registered with.
    px::preview::PreviewRuntime m_core;
    // The Story debugger, made by the first "debug" control; after the
    // session, so it is gone before the session it hooks into.
    std::unique_ptr<px::debug::StoryDebugger> m_storyDebugger;
    std::vector<std::string> m_choices;
    std::string m_lastFocus;
    std::string m_lastVmState;
    std::optional<int> m_operationFocusOverride;
    std::string m_drained = "[]";
    px::vn::GameCatalog m_catalog;
    std::string m_projectManifestJson;
    std::string m_stagedRuntimeIr;
    // The applied Runtime IR's operations, by Story Block (the session
    // keeps the Runtime IR itself).
    std::vector<std::string> m_operationSourceIds;
    std::string m_lastUiAction;
    std::string m_lastScriptDebugSignature;
    // What the installed extensions were: their paths and manifest texts.
    std::string m_runtimeFilesJson;
    std::unordered_map<int, px::RuntimeSession::GameState> m_previewSaves;
    std::set<std::string> m_registeredRoutes;
    // The project's own screens (uiEntryPoints, extensions' included): the
    // Story or an extension opens one (ctx.ui.showModal) where it plays.
    std::set<std::string> m_authoredRoutes;
    px::ui::SettingsPresentation m_previewSettings;
    // The UI strings published as strings.<key> (so a new locale empties
    // the keys it lacks).
    std::set<std::string> m_uiStringPaths;
    // The project's source language (defaultLocale): UI strings another
    // language lacks show in it, as in the Player.
    std::string m_sourceLocale;
    // A one-screen preview's screen and sample data (uiScreen).
    std::string m_uiScreen;
    std::optional<px::preview::UiSampleData> m_sample;
    // The sample's Story variables, and the extension data paths it holds.
    px::vn::VariableStore m_sampleVariables;
    std::unordered_map<std::string, px::Variant> m_sampleExtensionData;
    // The project's player.confirmations (operation to dialog kind).
    px::preview::ConfirmKinds m_confirmKinds;
    // The project's settings, for its player.uiFont.
    std::string m_projectSettingsJson;
    // uiScreen hidden: the Stage is drawn without the HUD, as the Player
    // does after hud.hide.
    bool m_hudHidden = false;
    // A seek's line is shown as it rests: the HUD's show transitions end on
    // the next two frames, after its bindings have shown what the line shows
    // and the first has measured the text the wait mark follows.
    int m_settleHudFrames = 0;
    bool m_runtimeFilesInstalled = false;
    bool m_memorySurface = false;
    std::vector<std::uint8_t> m_frame;
    std::array<std::uint32_t, 4> m_frameHeader{};
    bool m_ready = false;
    bool m_paused = false;
    bool m_stopped = false;
    bool m_visible = true;
    bool m_uiPreviewActive = false;
    bool m_autoMode = false;
    bool m_skipMode = false;
    std::uint64_t m_autoTimerStartedAtMs = 0;
    std::optional<px::Vec2> m_pendingPointerClick;
    px::Vec2 m_lastInjectedPointer{};
    bool m_releaseInjectedPointer = false;
    bool m_pointerHovered = false;
};

}  // namespace px::preview_wasm
