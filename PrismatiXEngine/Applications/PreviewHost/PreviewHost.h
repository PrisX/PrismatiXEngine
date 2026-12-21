// The native Preview (PrismatiXPreviewHost, PreviewHostMain.cpp): the Studio
// and `prismatix dev` drive it with newline-delimited JSON on stdin and read
// responses and events on stdout. PreviewHost is defined in PreviewHost.cpp
// (the frame loop, responses and runtime events), PreviewHostRequests.cpp (the
// request dispatcher), PreviewHostApply.cpp (applying stories and UI scenes)
// and PreviewHostProject.cpp (the project, its extensions and
// the window).
#pragma once

#include "Engine/Support/Utf8Path.h"
#include <SDL3/SDL.h>
#include <spdlog/sinks/base_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

#include "Engine/Diagnostics/Diagnostic.h"
#include "Engine/Preview/PreviewProtocol.h"
#include "Engine/Session/StoryDebugger.h"
#include "Engine/Preview/PreviewRuntime.h"
#include "Engine/Runtime.h"
#include "Engine/SDK/RuntimeIr.h"
#include "Engine/SDK/SourceMap.h"
#include "Engine/SDK/Ui.h"
#include "Engine/Session/RuntimeSession.h"
#include "Engine/UI/Actions/BuiltInActionProvider.h"
#include "Engine/UI/GalgameUI.h"
#include "Engine/UI/StoryVariableData.h"
#include "Engine/UI/UiApplication.h"
#include "Engine/UI/UIContext.h"
#include "Engine/UI/Widgets.h"
#include "Engine/VN/GameCatalog.h"
#include "Engine/VN/Runtime/VariableStore.h"
#include "Engine/Platform/ProcessWatch.h"

namespace px::preview_host {

using Json = nlohmann::json;
inline constexpr std::string_view kProtocol = "PrismatiXPreviewProtocol";
inline constexpr std::uint32_t kSchemaRevision = px::preview::kSchemaRevision;
inline constexpr std::uint32_t kProtocolVersion = px::preview::kProtocolVersion;
inline constexpr std::size_t kAsyncEventCapacity = 256;
inline constexpr std::size_t kRuntimeSnapshotItemLimit = 64;

struct RequestQueue {
    std::mutex mutex;
    std::condition_variable condition;
    std::deque<Json> requests;
    bool inputClosed = false;
    // Set when the protocol client (parent process) is gone even though the
    // stdin pipe may still be open in some other process.
    bool parentExited = false;
    // Set once ReadRequests returned; until then the reader may be blocked
    // in a read that never completes.
    bool readerFinished = false;
};

Json Response(const Json& request, const std::string& type);

Json Error(const Json& request, const std::string& code, const std::string& message);

class AsyncEventChannel final {
public:
    void SetContext(const Json& request) {
        std::lock_guard lock(m_mutex);
        m_context = Json{{"sessionId", request.value("sessionId", std::string{})},
                         {"requestId", request.value("requestId", std::string{})},
                         {"documentId", request.value("documentId", std::string{})},
                         {"revision", request.value("revision", 0ULL)}};
    }

    void Push(const std::string_view type, const Json& payload) {
        std::lock_guard lock(m_mutex);
        if (m_events.size() == kAsyncEventCapacity) {
            m_events.pop_front();
            ++m_droppedEvents;
        }
        Json event = Response(m_context, std::string(type));
        event["async"] = true;
        event["eventSequence"] = ++m_eventSequence;
        event["droppedEventCount"] = m_droppedEvents;
        if (payload.is_object()) event.update(payload);
        m_events.push_back(std::move(event));
    }

    [[nodiscard]] std::deque<Json> Drain() {
        std::lock_guard lock(m_mutex);
        std::deque<Json> drained;
        drained.swap(m_events);
        return drained;
    }

private:
    std::mutex m_mutex;
    Json m_context{ { "sessionId", "" }, { "requestId", "" }, { "documentId", "" }, { "revision", 0 } };
    std::deque<Json> m_events;
    std::uint64_t m_eventSequence = 0;
    std::uint64_t m_droppedEvents = 0;
};

class SerialStdoutWriter final {
public:
    void Write(const Json& message) { std::cout << message.dump() << '\n' << std::flush; }
};

std::optional<std::string> RequiredString(const Json& request, const char* key);

std::string StatusMessage(const px::Status& status, const std::string_view fallback);

Json PreviewDiagnosticJson(
    const px::sdk::PreviewSessionDiagnostic& diagnostic);

px::Status PreviewSessionFailure(std::string code, std::string message);

struct UiPreviewUpdatePlan {
    bool patch = false;
    std::size_t changedNodeCount = 0;
    std::string reason = "initialLoad";
};

struct RuntimeSourceLocation {
    std::string documentId;
    std::string uri;
};

Json WithoutKeys(Json value, const std::initializer_list<std::string_view> keys);

UiPreviewUpdatePlan PlanUiPreviewUpdate(const Json& before, const Json& after);

Json UiDiagnostic(
    const std::string_view severity,
    const std::string_view code,
    const std::string_view category,
    const std::string_view message,
    const std::string_view details,
    const std::string_view resourceId,
    const std::string_view path,
    const std::string_view nodeId = {},
    const std::string_view property = {},
    const int line = 0,
    const int column = 0
);

bool IsWithin(const std::filesystem::path& root, const std::filesystem::path& candidate);

std::optional<std::string> SafeProjectRelativePath(const std::string& value);

bool IsProjectRegularFile(const std::filesystem::path& root, const std::string& relativePath);

std::optional<std::pair<std::filesystem::path, std::string>> ReadProjectFile(const std::string& projectRoot, const std::string& relativePath);

class PreviewHost final {
public:
    PreviewHost(RequestQueue& queue, std::shared_ptr<AsyncEventChannel> events);
    int Run();

private:
    template <typename PreviewResult>
    void WritePreviewFailure(const Json& request, const std::string& code,
                             const std::string& message,
                             const PreviewResult& result) {
        Json response = Error(request, code, message);
        response["previewStatus"] = static_cast<int>(result.status);
        response["diagnostics"] = Json::array();
        for (const auto& diagnostic : result.diagnostics) {
            response["diagnostics"].push_back(PreviewDiagnosticJson(diagnostic));
        }
        Write(response);
        if (m_core.Preview()) (void)m_core.Preview()->Events();
    }
    void ProcessRequests();
    void Handle(const Json& request);
    void Write(const Json& response);

    void DrainEvents() {
        for (const auto& event : m_events->Drain()) m_stdout.Write(event);
    }
    void QueueExited(const std::string_view reason, const bool expected);
    [[nodiscard]] Json RuntimeStatePayload() const;
    [[nodiscard]] Json DebugPayload() const;
    [[nodiscard]] Json RuntimeSnapshotPayload(const px::RuntimeSession::GameState& state) const;
    [[nodiscard]] Json UiRuntimeDebugPayload() const;
    void EmitRuntimeEventsIfChanged(const std::string_view reason);
    Json RuntimeStateResponse(const Json& request, const std::string& type) const;
    void Apply(const Json& request, const bool incremental);
    void ApplyUiScene(const Json& request);
    void ActivateUiControl(const Json& request);
    bool LoadCharacterCatalog(px::Runtime& runtime, px::vn::GameCatalog& catalog, bool& characterResourcesDeclared);

    struct PreviewExtensionSet {
        std::vector<std::string> manifests;
        std::string buildIdentity;
    };
    std::optional<PreviewExtensionSet> ReadPreviewExtensions(px::Runtime& runtime);

    struct PreviewResolution {
        int width = 1280;
        int height = 720;
        bool operator==(const PreviewResolution&) const = default;
    };

    // The compiled project's logical resolution, which the Player uses as its
    // canvas. Stage sprites and authored UI are laid out in these coordinates,
    // so Preview must render the same canvas (letterboxed into its window).
    std::optional<PreviewResolution> ReadProjectResolution(
        const std::filesystem::path& projectRoot);

    // The Preview window keeps the project's aspect ratio. A first window fits
    // within 1280x720 so a 1080p or 4K project does not open a window larger
    // than the editor next to it; a runtime rebuilt for a new revision fits
    // within the window the author already had. The canvas itself always
    // stays at project resolution and is letterboxed into the window.
    static std::pair<int, int> PreviewWindowSize(
        const PreviewResolution& resolution,
        const std::optional<std::pair<int, int>>& previousWindow = std::nullopt);
    std::optional<std::pair<int, int>> CurrentWindowSize() const;
    void ApplyResolution(const PreviewResolution& resolution);
    bool EnsureRuntime(const std::filesystem::path& projectRoot);
    void Frame();

    RequestQueue& m_queue;
    std::shared_ptr<AsyncEventChannel> m_events;
    SerialStdoutWriter m_stdout;
    std::unique_ptr<px::Runtime> m_runtime;
    std::unique_ptr<px::RuntimeSession> m_session;
    px::vn::GameCatalog m_gameCatalog;
    px::ui::GalgameUI m_hud;
    px::ui::StoryVariableData m_variableData;
    std::deque<px::ui::GalgameAction> m_previewActions;
    // The project's own screens (uiEntryPoints, extensions' included): the
    // Story or an extension opens one (ctx.ui.showModal) where it plays.
    std::set<std::string> m_authoredRoutes;
    // saveLoad.page<N> defined in the screen preview's data so far.
    int m_previewSavePages = 0;
    void PresentStoryRoute(std::string_view route, std::string_view operation);
    // A "pointerClick" request: a click at logical coordinates as a reader's
    // mouse makes it (one frame hovering, one pressing, one releasing), for
    // an editor or a test to click the game screen.
    std::optional<px::Vec2> m_pendingPointerClick;
    px::Vec2 m_lastInjectedPointer{-1.0f, -1.0f};
    bool m_pointerHovered = false;
    bool m_releaseInjectedPointer = false;
    // A seek's line is shown as it rests: the HUD's show transitions end on
    // the next two frames, after its bindings have shown what the line shows
    // and the first has measured the text the wait mark follows.
    int m_settleHudFrames = 0;
    void InjectPendingPointer();
    std::unordered_map<int, std::uint64_t> m_previewSaves;
    std::optional<std::uint64_t> m_pendingPreviewSave;
    px::ui::ObservableViewModel m_uiPreviewViewModel;
    // Story variables in the one-screen preview's view model, and the
    // sample's values shown before the Story has run to a line.
    px::ui::StoryVariableData m_uiPreviewVariableData;
    px::vn::VariableStore m_uiSampleVariables;
    px::ui::UIContext m_uiPreview;
    // After m_session and m_uiPreview: stopped before the session it runs on
    // and the Action dispatcher its provider is registered with.
    px::preview::PreviewRuntime m_core;
    // The Story debugger of m_session (request "storyDebug"); dropped before
    // the session it hooks into is replaced or stopped.
    std::unique_ptr<px::debug::StoryDebugger> m_storyDebugger;
    void PushStoryDebugEvents() {
        if (!m_storyDebugger) return;
        for (auto& event : m_storyDebugger->TakeEvents())
            m_events->Push("debug", Json{{"scope", "storyDebug"}, {"event", std::move(event)}});
    }
    std::filesystem::path m_projectRoot;
    PreviewResolution m_resolution;
    std::string m_extensionBuildIdentity;
    std::unordered_map<std::string, std::uint64_t> m_appliedRevisions;
    std::unordered_map<std::string, std::uint64_t> m_appliedUiRevisions;
    std::unordered_map<std::string, Json> m_appliedUiDocuments;
    std::unordered_map<std::string, RuntimeSourceLocation> m_runtimeSources;
    std::vector<std::string> m_choices;
    std::string m_lastUiAction;
    std::string m_lastRuntimeState;
    std::string m_lastDebugState;
    std::string m_activeUiSceneId;
    std::string m_lastUiDebugState;
    std::uint64_t m_activeUiRevision = 0;
    std::uint64_t m_uiActionCount = 0;
    std::size_t m_characterCount = 0;
    bool m_characterResourcesDeclared = false;
    bool m_gameCatalogResourcesDeclared = false;
    std::size_t m_gameCatalogVariableCount = 0;
    std::size_t m_gameCatalogGalleryItemCount = 0;
    std::string m_runtimeStartupErrorCode;
    std::string m_runtimeStartupErrorMessage;
    bool m_showUiPreview = false;
    bool m_shutdown = false;
    bool m_exitEventQueued = false;
};

}  // namespace px::preview_host
