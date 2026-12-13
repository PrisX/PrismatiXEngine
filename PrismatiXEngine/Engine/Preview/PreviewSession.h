#pragma once

#include "Engine/Core/Result.h"
#include "Engine/SDK/PreviewSession.h"
#include "Engine/Session/RuntimeSession.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace px::vn {
struct Command;
}  // namespace px::vn

namespace px::preview {

struct PreviewSessionOptions {
    bool previewSafeMode = true;
    std::size_t checkpointInterval = 100;
    std::size_t maximumCheckpoints = 128;
    std::function<std::optional<sdk::PreviewSafety>(const vn::Command&)>
        inspectSafety{};
    std::function<Status(int width, int height, float scale)> resize{};
    std::function<std::shared_ptr<const void>()> captureExternalState{};
    std::function<Status(const std::shared_ptr<const void>&)>
        restoreExternalState{};
    // Allows hosts to reject failed captures before any restore mutation.
    std::function<Status(const std::shared_ptr<const void>&)>
        validateExternalState{};
};

// Preview semantics over one RuntimeSession: apply and patch Runtime IR,
// play, pause, advance, choose, seek a Story operation along a branch path,
// apply and seek a Timeline, checkpoints, resize and tick. The native
// PreviewHost and the WASM Preview (through PreviewRuntime) share it; the
// request and result types are in Engine/SDK/PreviewSession.h.
class PreviewSession {
public:
    PreviewSession(RuntimeSession& runtime, PreviewSessionOptions options = {});
    PreviewSession(const PreviewSession&) = delete;
    PreviewSession& operator=(const PreviewSession&) = delete;

    ~PreviewSession();

    sdk::PreviewApplyResult Apply(
        const sdk::PreviewApplyRequest& request);

    sdk::PreviewApplyResult Patch(
        const sdk::PreviewApplyRequest& request);

    sdk::PreviewCommandResult Play();

    sdk::PreviewCommandResult Pause();

    sdk::PreviewCommandResult Continue();

    sdk::PreviewCommandResult Advance();

    sdk::PreviewCommandResult SelectChoice(const int index);

    sdk::PreviewCommandResult SeekStory(
        const sdk::PreviewStorySeekRequest& request);

    sdk::PreviewTimelineApplyResult ApplyTimeline(
        const sdk::PreviewTimelineApplyRequest& request);

    sdk::PreviewCommandResult SeekTimeline(
        const sdk::PreviewTimelineSeekRequest& request);

    sdk::PreviewCommandResult CaptureCheckpoint();

    sdk::PreviewCommandResult RestoreCheckpoint(
        const std::uint64_t checkpointId);

    sdk::PreviewCommandResult Resize(const int width, const int height,
                                     const float scale);

    // `realDeltaSeconds`: the frame's real elapsed time
    // (RuntimeSession::Update).
    sdk::PreviewCommandResult Tick(std::uint64_t nowMs, float deltaSeconds,
                                   float realDeltaSeconds);
    sdk::PreviewCommandResult Tick(const std::uint64_t nowMs, const float deltaSeconds) {
        return Tick(nowMs, deltaSeconds, deltaSeconds);
    }

    sdk::PreviewSessionState State() const;

    std::vector<sdk::PreviewSessionDiagnostic> Diagnostics() const;

    std::vector<sdk::PreviewSessionEvent> Events();

private:
    struct StoredCheckpoint {
        sdk::PreviewCheckpoint info;
        RuntimeSession::GameState runtime;
        std::shared_ptr<const void> external;
    };

    sdk::PreviewApplyResult Install(const sdk::PreviewApplyRequest& request,
                                    const bool patch);

    void BeginCommand();

    vn::ExecutionVerdict OperationVerdict(const vn::Command& command, const bool seeking);
    // Passes an extension command without running it: says so once per
    // command (a warning naming what is not shown) and gives its `-> name`
    // the declared stand-in value.
    vn::ExecutionVerdict SkipCommand(const vn::Command& command, const vn::CommandDescriptor* descriptor,
                                     std::string reason);

    void BuildOperationMap();

    int OperationIndexForSource(const std::string& sourceId) const;

    int CurrentOperationIndex() const;

    int CodeIndexForOperation(const int operationIndex) const;

    sdk::PreviewCheckpoint CaptureInternal(const bool emit);

    void MaybeCaptureCheckpoint();

    bool RestoreStored(const StoredCheckpoint& checkpoint);

    void ClearCheckpoints();

    sdk::PreviewPlaybackState PlaybackState() const;

    void AddDiagnostic(sdk::PreviewSessionDiagnostic diagnostic);

    void EmitState(const sdk::PreviewSessionStatus status);

    sdk::PreviewCommandResult Success(const sdk::PreviewSessionStatus status);

    sdk::PreviewCommandResult Failure(const sdk::PreviewSessionStatus status,
                                      std::string code, std::string message,
                                      const int operationIndex = -1);

    sdk::PreviewCommandResult FailureFromDiagnostics(
        const sdk::PreviewSessionStatus status,
        std::string fallbackCode = {}, std::string fallbackMessage = {},
        const int operationIndex = -1);

    sdk::PreviewCommandResult RuntimeFailure(
        const sdk::PreviewSessionStatus status);

    sdk::PreviewCommandResult StatusFailure(
        const sdk::PreviewSessionStatus resultStatus, const Status& status);

    sdk::PreviewApplyResult ApplyFailure(
        const sdk::PreviewSessionStatus status) const;

    sdk::PreviewApplyResult RuntimeApplyFailure(
        const sdk::PreviewSessionStatus status);

    sdk::PreviewTimelineApplyResult TimelineApplyFailure(
        const sdk::PreviewSessionStatus status) const;

    sdk::PreviewTimelineApplyResult TimelineApplyStatusFailure(
        const Status& status);

    RuntimeSession& m_runtime;
    PreviewSessionOptions m_options;
    // What the session needs of the applied Runtime IR: its identity and
    // each operation's Story Block (the commands are in the runtime's
    // program), not the whole parsed document or its text.
    struct AppliedDocument {
        std::string documentId;
        std::uint64_t committedRevision = 0;
        std::vector<std::string> sourceIds;

        static AppliedDocument Of(const sdk::RuntimeIrDocument& document) {
            AppliedDocument applied{document.documentId,
                                    document.committedRevision, {}};
            applied.sourceIds.reserve(document.operations.size());
            for (const auto& operation : document.operations)
                applied.sourceIds.push_back(operation.sourceId);
            return applied;
        }
    };
    AppliedDocument m_document;
    std::string m_sourcePath;
    // Views of m_document.sourceIds (rebuilt whenever it changes).
    std::unordered_map<std::string_view, int> m_operationBySource;
    std::unordered_map<std::string, std::uint64_t> m_timelineRevisions;
    std::vector<int> m_branchPath;
    std::vector<StoredCheckpoint> m_checkpoints;
    std::vector<sdk::PreviewSessionDiagnostic> m_diagnostics;
    std::vector<sdk::PreviewSessionEvent> m_events;
    std::uint64_t m_nextCheckpointId = 1;
    std::size_t m_lastAutomaticBucket = 0;
    int m_width = 0;
    int m_height = 0;
    float m_scale = 1.0f;
    bool m_hasDocument = false;
    bool m_replaying = false;
    bool m_safetyBlocked = false;
    // Commands already reported as skipped in this request.
    std::vector<std::string> m_skipReported;
};

}  // namespace px::preview
