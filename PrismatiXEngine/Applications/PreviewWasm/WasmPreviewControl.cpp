// WasmPreview: control requests (px_preview_control): playback, seeking,
// input, saves, the script debugger and focus reports.
#include "Applications/PreviewWasm/WasmPreview.h"

namespace px::preview_wasm {

int WasmPreview::Control(const char* envelopeUtf8) {
    if (!m_session) return 0;
    const auto accepted =
        m_protocol.AcceptControl(envelopeUtf8 ? envelopeUtf8 : "");
    if (!accepted.Accepted()) return 0;
    const auto& request = *accepted.request;
    const Json payload = Json::parse(request.payloadJson);
    const std::string& command = request.command;
    if (command == "play" || command == "continue") {
        m_operationFocusOverride.reset();
        const bool restarting = command == "play" &&
            m_session->VM().State() == px::vn::VMState::Finished;
        const auto previewResult = command == "play"
            ? m_core.Preview()->Play()
            : m_core.Preview()->Continue();
        if (!previewResult.accepted) {
            EmitPreviewDiagnostics(previewResult, "PXWASM-PLAY-001");
            return 0;
        }
        if (restarting) {
            m_choices.clear();
            m_autoTimerStartedAtMs = 0;
            m_lastFocus.clear();
            m_lastVmState.clear();
            if (!m_uiPreviewActive)
                (void)m_hud.ShowHUD(CurrentDialogueView());
        }
        if (command == "play" && m_performanceSequence &&
            m_performanceTime >= m_performanceSequence->duration) {
            m_performanceTime = 0.0;
            m_lastPerformanceEventTime = 0.0;
            const auto plan = m_performanceSequence->Sample(0.0);
            px::preview::ApplyPerformancePreviewPlan(
                *m_session, plan);
            if (!ApplyPerformanceUi(plan)) return 0;
            m_performanceAudioSignature = plan.audio.signature;
        }
        m_paused = false;
        SetPerformanceAudioPaused(false);
        m_protocol.Emit("audioState",
                        Json{{"status", "unlockRequested"}}.dump());
    } else if (command == "pause") {
        const auto previewResult = m_core.Preview()->Pause();
        if (!previewResult.accepted && !m_performanceSequence) {
            EmitPreviewDiagnostics(previewResult, "PXWASM-DEBUG-001");
            return 0;
        }
        m_paused = true;
        SetPerformanceAudioPaused(true);
    } else if (command == "step") {
        m_operationFocusOverride.reset();
        if (m_session->VM().State() != px::vn::VMState::Paused ||
            m_session->VM().ManuallyPaused()) {
            EmitControlDiagnostic(
                "PXWASM-DEBUG-002",
                "Story step requires a breakpoint-paused Runtime. Continue from a manual pause or set a breakpoint first.");
            return 0;
        }
        m_session->VM().DebugStep();
        m_paused = true;
        SetPerformanceAudioPaused(true);
    } else if (command == "advance") {
        m_operationFocusOverride.reset();
        const auto previewResult = m_core.Preview()->Advance();
        if (!previewResult.accepted) {
            EmitPreviewDiagnostics(previewResult, "PXWASM-ADVANCE-001");
            return 0;
        }
    } else if (command == "input") {
        m_operationFocusOverride.reset();
        if (payload.value("action", std::string{}) != "pointerClick" ||
            !payload.contains("x") || !payload["x"].is_number() ||
            !payload.contains("y") || !payload["y"].is_number()) {
            EmitControlDiagnostic(
                "PXWASM-INPUT-001",
                "Preview input requires a pointerClick action with finite logical coordinates.");
            return 0;
        }
        const float x = payload["x"].get<float>();
        const float y = payload["y"].get<float>();
        int width = 0;
        int height = 0;
        m_runtime.Renderer().GetLogicalSize(width, height);
        if (!std::isfinite(x) || !std::isfinite(y) || x < 0.0f ||
            y < 0.0f || x > static_cast<float>(width) ||
            y > static_cast<float>(height)) {
            EmitControlDiagnostic(
                "PXWASM-INPUT-002",
                "Preview pointer coordinates are outside the Runtime logical surface.");
            return 0;
        }
        m_pendingPointerClick = px::Vec2{x, y};
    } else if (command == "selectChoice") {
        m_operationFocusOverride.reset();
        const int index = payload.value("index", -1);
        if (index < 0 ||
            index >= static_cast<int>(m_session->VM().Choices().size()))
            return 0;
        const auto previewResult = m_core.Preview()->SelectChoice(index);
        if (!previewResult.accepted) {
            EmitPreviewDiagnostics(previewResult, "PXWASM-CHOICE-001");
            return 0;
        }
    } else if (command == "setAudioLevels") {
        const auto levels = payload.find("levels");
        if (levels == payload.end() || !levels->is_object() ||
            levels->empty()) {
            EmitControlDiagnostic(
                "PXWASM-AUDIO-001",
                "setAudioLevels requires at least one named audio bus level.");
            return 0;
        }
        const auto applyLevel = [&](const char* name,
                                    const auto& setter) -> bool {
            const auto value = levels->find(name);
            if (value == levels->end()) return true;
            if (!value->is_number_integer()) return false;
            const int volume = value->get<int>();
            if (volume < 0 || volume > 128) return false;
            setter(volume);
            return true;
        };
        if (!applyLevel("main", [this](const int value) {
                m_runtime.Audio().SetMainVolume(value);
            }) ||
            !applyLevel("music", [this](const int value) {
                m_runtime.Audio().SetBGMVolume(value);
            }) ||
            !applyLevel("voice", [this](const int value) {
                m_runtime.Audio().SetVoiceVolume(value);
            }) ||
            !applyLevel("sfx", [this](const int value) {
                m_runtime.Audio().SetSEVolume(value);
            }) ||
            !applyLevel("ambience", [this](const int value) {
                m_runtime.Audio().SetAmbienceVolume(value);
            })) {
            EmitControlDiagnostic(
                "PXWASM-AUDIO-002",
                "Audio bus levels must be integers from 0 through 128.");
            return 0;
        }
        const auto audio = m_runtime.Audio().CaptureState();
        m_protocol.Emit(
            "audioState",
            Json{{"status", audio.mainVolume == 0 ? "muted" : "running"},
                 {"main", audio.mainVolume},
                 {"music", audio.musicVolume},
                 {"voice", audio.voiceVolume},
                 {"sfx", audio.sfxVolume},
                 {"ambience", audio.ambienceVolume}}
                .dump());
    } else if ((command == "seekStory" || command == "seek") &&
               (payload.contains("operation") ||
                payload.contains("blockId"))) {
        int operationIndex = -1;
        const auto operation = payload.find("operation");
        const auto blockId = payload.find("blockId");
        if (operation != payload.end()) {
            if (!operation->is_number_integer()) {
                EmitControlDiagnostic(
                    "PXWASM-OP-SEEK-001",
                    "Story operation seek requires an integer operation index.");
                return 0;
            }
            operationIndex = operation->get<int>();
        } else if (blockId != payload.end() && blockId->is_string()) {
            const std::string requestedSourceId = blockId->get<std::string>();
            const auto found = std::find(m_operationSourceIds.begin(),
                                         m_operationSourceIds.end(),
                                         requestedSourceId);
            if (found != m_operationSourceIds.end()) {
                operationIndex = static_cast<int>(
                    std::distance(m_operationSourceIds.begin(), found));
            }
        }
        if (m_operationSourceIds.empty() || operationIndex < 0) {
            EmitControlDiagnostic(
                "PXWASM-OP-SEEK-001",
                "The requested Story Block does not map to an operation in the applied Runtime IR.");
            return 0;
        }
        std::vector<int> branchPath;
        if (const auto encodedPath = payload.find("branchPath");
            encodedPath != payload.end()) {
            if (!encodedPath->is_array()) {
                EmitControlDiagnostic(
                    "PXWASM-OP-SEEK-004",
                    "Story seek branchPath must be an array of choice indices.");
                return 0;
            }
            for (const auto& choice : *encodedPath) {
                // -1 (vn::kChoiceTimedOut): a timed choice ran out.
                if (!choice.is_number_integer() || choice.get<int>() < px::vn::kChoiceTimedOut) {
                    EmitControlDiagnostic(
                        "PXWASM-OP-SEEK-004",
                        "Story seek branchPath must contain choice indices, or -1 for a timed choice that ran out.");
                    return 0;
                }
                branchPath.push_back(choice.get<int>());
            }
        }
        const auto previewResult = m_core.Preview()->SeekStory(
            {operationIndex, std::move(branchPath)});
        if (!previewResult.accepted) {
            EmitPreviewDiagnostics(previewResult, "PXWASM-OP-SEEK-002");
            return 0;
        }
        m_operationFocusOverride = operationIndex;
        m_choices.clear();
        m_session->Stage().Update(3600.0f);
        if (m_session->VM().State() == px::vn::VMState::WaitingClick)
            m_session->Dialogue().ShowAll();
        if (m_session->VM().State() == px::vn::VMState::WaitingChoice) {
            for (const auto& choice : m_session->VM().Choices())
                m_choices.push_back(choice.text);
        }
        m_paused = true;
        SetPerformanceAudioPaused(true);
        if (!m_uiPreviewActive)
            (void)m_hud.ShowHUD(CurrentDialogueView());
        m_lastFocus.clear();
        m_lastVmState.clear();
        m_protocol.Emit(
            "state",
            Json{{"status", "paused"},
                 {"mode", "wasm"},
                 {"reason", "operationSeek"},
                 {"operation", operationIndex + 1},
                 {"operationIndex", operationIndex},
                 {"operationTotal", m_operationSourceIds.size()}}
                .dump());
        EmitFocus(true);
    } else if (command == "applyTimeline") {
        const auto timelineValue = payload.find("timeline");
        const std::string timelineId = payload.value(
            "timelineDocumentId", std::string{});
        const std::uint64_t timelineRevision = payload.value(
            "timelineRevision", std::uint64_t{0});
        if (timelineValue == payload.end() ||
            !(timelineValue->is_string() || timelineValue->is_object()) ||
            timelineId.empty()) {
            EmitControlDiagnostic(
                "PXWASM-TIMELINE-APPLY-001",
                "Timeline apply requires timelineDocumentId, timelineRevision, and canonical timeline content.");
            return 0;
        }
        const std::string timeline = timelineValue->is_string()
            ? timelineValue->get<std::string>() : timelineValue->dump();
        const auto previewResult = m_core.Preview()->ApplyTimeline(
            {timelineId, timelineRevision, timeline,
             payload.value("sourcePath",
                           "memory://preview/timeline.pxtimeline"),
             payload.value("time", 0.0),
             payload.value("speed", 1.0)});
        if (!previewResult.accepted) {
            EmitPreviewDiagnostics(previewResult,
                                   "PXWASM-TIMELINE-APPLY-002");
            return 0;
        }
        m_paused = true;
        SetPerformanceAudioPaused(true);
        m_protocol.Emit(
            "state",
            Json{{"status", "paused"},
                 {"reason", "timelineApplied"},
                 {"timelineDocumentId", timelineId},
                 {"timelineRevision", timelineRevision},
                 {"playbackHandle", previewResult.playbackHandle},
                 {"timelineTime", payload.value("time", 0.0)}}.dump());
    } else if (command == "seekTimeline" &&
               payload.contains("playbackHandle")) {
        const auto handle = payload.find("playbackHandle");
        const double time = payload.value(
            "time", std::numeric_limits<double>::quiet_NaN());
        if (handle == payload.end() || !handle->is_number_unsigned()) {
            EmitControlDiagnostic(
                "PXWASM-TIMELINE-SEEK-001",
                "Timeline seek requires an unsigned playbackHandle.");
            return 0;
        }
        const auto previewResult = m_core.Preview()->SeekTimeline(
            {handle->get<std::uint64_t>(), time});
        if (!previewResult.accepted) {
            EmitPreviewDiagnostics(previewResult,
                                   "PXWASM-TIMELINE-SEEK-002");
            return 0;
        }
        m_paused = true;
        SetPerformanceAudioPaused(true);
    } else if (command == "seek" || command == "seekTimeline") {
        m_operationFocusOverride.reset();
        const double time = payload.value(
            "time", std::numeric_limits<double>::quiet_NaN());
        if (!std::isfinite(time) || time < 0.0 ||
            !m_performanceSequence) {
            m_protocol.Emit(
                "diagnostics",
                Json{{"diagnostics",
                      Json::array({{{"severity", "error"},
                                    {"code", "PXWASM-PERFORMANCE-010"},
                                    {"category", "Preview.Performance"},
                                    {"message", !m_performanceSequence
                                                    ? "No Performance document is applied to this Preview session."
                                                    : "Performance seek time is invalid."},
                                    {"suggestion", "Apply the saved Stage Performance, then seek again."},
                                    {"source", {{"documentId", request.documentId}}}}})}}
                    .dump());
            return 0;
        }
        const auto plan = m_performanceSequence->Sample(time);
        px::preview::ApplyPerformancePreviewPlan(*m_session, plan);
        if (!ApplyPerformanceUi(plan)) return 0;
        m_performanceAudioSignature = plan.audio.signature;
        m_paused = true;
        SetPerformanceAudioPaused(true);
        m_performanceTime = plan.seekTime;
        m_lastPerformanceEventTime = plan.seekTime;
        m_performanceRevision = plan.revision;
        m_protocol.Emit(
            "state",
            Json{{"status", "paused"},
                 {"mode", "wasm"},
                 {"performanceTime", plan.seekTime},
                 {"performanceRevision", plan.revision},
                 {"performanceNodeCount", plan.nodes.size()}}
                .dump());
    } else if (command == "activateUiControl") {
        const std::string nodeId = payload.value("nodeId", std::string{});
        if (!m_uiPreviewActive || nodeId.empty()) return 0;
        m_lastUiAction.clear();
        const auto status = m_hud.ActivateUiControl(nodeId);
        if (!status) {
            Json diagnostics = Json::array();
            for (const auto& diagnostic : status.Diagnostics()) {
                diagnostics.push_back(
                    {{"severity", "error"},
                     {"code", diagnostic.code},
                     {"category", diagnostic.category},
                     {"message", diagnostic.message},
                     {"details", diagnostic.details},
                     {"source", {{"documentId", request.documentId},
                                 {"blockId", nodeId}}}});
            }
            m_protocol.Emit("diagnostics",
                            Json{{"diagnostics", diagnostics}}.dump());
            return 0;
        }
        m_protocol.Emit(
            "debug",
            Json{{"kind", "uiControlActivated"},
                 {"nodeId", nodeId},
                 {"actionId", m_lastUiAction}}
                .dump());
    } else if (command == "simulateProgression") {
        if (!payload.contains("progression") ||
            !payload["progression"].is_object() ||
            !payload.contains("state") || !payload["state"].is_object()) {
            EmitControlDiagnostic(
                "PXWASM-PROGRESSION-CONTROL-001",
                "simulateProgression requires a canonical Progression document and profile state.");
            return 0;
        }
        const auto simulated = px::preview::SimulateProgressionPreview(
            Json{{"document", payload["progression"]},
                 {"state", payload["state"]}}
                .dump());
        if (!simulated) {
            Json diagnostics = Json::array();
            for (const auto& diagnostic : simulated.Diagnostics()) {
                diagnostics.push_back(
                    {{"severity", "error"},
                     {"code", diagnostic.code},
                     {"category", diagnostic.category},
                     {"message", diagnostic.message},
                     {"details", diagnostic.details},
                     {"suggestion",
                      "Fix the identified Progression draft field and simulate again."},
                     {"source",
                      {{"documentId", diagnostic.source.resourceId},
                       {"blockId", diagnostic.source.nodeId},
                       {"path", diagnostic.source.path},
                       {"property", diagnostic.source.property},
                       {"line", diagnostic.source.line}}}});
            }
            m_protocol.Emit(
                "diagnostics",
                Json{{"diagnostics", std::move(diagnostics)}}.dump());
            return 0;
        }
        Json nodes = Json::array();
        for (const auto& node : simulated.Value().nodes) {
            nodes.push_back(
                {{"nodeId", node.nodeId},
                 {"unlocked", node.unlocked},
                 {"unmetRequirementIds", node.unmetRequirementIds}});
        }
        m_protocol.Emit(
            "debug",
            Json{{"kind", "progressionSimulation"},
                 {"result",
                  {{"revision", simulated.Value().revision},
                   {"nodes", std::move(nodes)}}}}
                .dump());
        return 1;
    } else if (command == "setBreakpoints") {
        const auto lines = payload.find("lines");
        if (lines == payload.end() || !lines->is_array()) {
            EmitControlDiagnostic(
                "PXWASM-DEBUG-003",
                "setBreakpoints requires an array of positive source lines.");
            return 0;
        }
        std::set<int> requestedLines;
        for (const auto& line : *lines) {
            if (!line.is_number_integer() || line.get<int>() <= 0) {
                EmitControlDiagnostic(
                    "PXWASM-DEBUG-003",
                    "Story breakpoint lines must be positive integers.");
                return 0;
            }
            requestedLines.insert(line.get<int>());
        }
        auto resolved = m_core.SetStoryBreakpoints(requestedLines);
        EmitDebugControlResult(command, false, std::move(resolved.verified),
                               std::move(resolved.unresolved));
        return 1;
    } else if (command == "setScriptBreakpoints") {
        const auto breakpoints = payload.find("breakpoints");
        if (!m_core.Scripts() || breakpoints == payload.end() ||
            !breakpoints->is_array()) {
            EmitControlDiagnostic(
                "PXWASM-SCRIPT-DEBUG-002",
                "setScriptBreakpoints requires source and line objects after a script extension graph is applied.");
            return 0;
        }
        std::vector<px::script::DebugBreakpoint> acceptedBreakpoints;
        Json verified = Json::array();
        Json unresolved = Json::array();
        for (const auto& breakpoint : *breakpoints) {
            if (!breakpoint.is_object() ||
                !breakpoint.contains("source") ||
                !breakpoint["source"].is_string() ||
                !breakpoint.contains("line") ||
                !breakpoint["line"].is_number_integer()) {
                EmitControlDiagnostic(
                    "PXWASM-SCRIPT-DEBUG-003",
                    "Script breakpoints require a project-relative source and positive line.");
                return 0;
            }
            std::string source = breakpoint["source"].get<std::string>();
            constexpr std::string_view projectPrefix = "/project/";
            if (source.starts_with(projectPrefix))
                source.erase(0, projectPrefix.size());
            const int line = breakpoint["line"].get<int>();
            const bool safe = line > 0 && !source.empty() &&
                              !source.starts_with('/') &&
                              source.find("..") == std::string::npos &&
                              source.starts_with("Content/Extensions/") &&
                              source.ends_with(".js");
            const auto contents = safe
                                      ? m_runtime.VFS().ReadText(source)
                                      : std::nullopt;
            const Json item{{"source", source}, {"line", line}};
            const std::size_t lineCount =
                contents ? 1 + static_cast<std::size_t>(
                                   std::ranges::count(*contents, '\n'))
                         : 0;
            if (contents && static_cast<std::size_t>(line) <= lineCount) {
                acceptedBreakpoints.push_back({source, line});
                verified.push_back(item);
            } else {
                unresolved.push_back(item);
            }
        }
        m_core.SetScriptBreakpoints(std::move(acceptedBreakpoints));
        EmitDebugControlResult(
            command, false, nullptr, nullptr,
            Json{{"scriptBreakpoints", std::move(verified)},
                 {"unresolvedScriptBreakpoints", std::move(unresolved)}});
        return 1;
    } else if (command == "scriptPause") {
        if (!m_core.Scripts() || !m_core.Scripts()->DebugPause()) {
            EmitControlDiagnostic(
                "PXWASM-SCRIPT-DEBUG-004",
                "Script execution is already paused or no script debug session is available.");
            return 0;
        }
        EmitDebugControlResult(command, false);
        return 1;
    } else if (command == "scriptContinue") {
        if (!m_core.Scripts() || !m_core.Scripts()->DebugContinue()) {
            EmitControlDiagnostic(
                "PXWASM-SCRIPT-DEBUG-005",
                "Script continue requires paused execution.");
            return 0;
        }
        EmitDebugControlResult(command, false);
        return 1;
    } else if (command == "scriptStep") {
        if (!m_core.Scripts() || !m_core.Scripts()->DebugStep()) {
            EmitControlDiagnostic(
                "PXWASM-SCRIPT-DEBUG-006",
                "Script step requires paused execution.");
            return 0;
        }
        EmitDebugControlResult(command, false);
        return 1;
    } else if (command == "evaluateScriptWatches") {
        const auto watches = payload.find("watches");
        if (!m_core.Scripts() || !m_core.Scripts()->CaptureDebugState().paused ||
            watches == payload.end() || !watches->is_array()) {
            EmitControlDiagnostic(
                "PXWASM-SCRIPT-DEBUG-007",
                "Script watch evaluation requires paused execution and an array of expressions.");
            return 0;
        }
        auto results = m_core.EvaluateScriptWatches(*watches);
        if (!results) {
            EmitControlDiagnostic(
                "PXWASM-SCRIPT-DEBUG-008",
                "Script watch expressions must be strings up to 256 characters.");
            return 0;
        }
        EmitDebugControlResult(
            command, false, nullptr, nullptr,
            Json{{"scriptWatches", std::move(*results)}});
        return 1;
    } else if (command == "capture") {
        const auto checkpoint = m_core.Preview()->CaptureCheckpoint();
        if (!checkpoint.accepted || !checkpoint.checkpoint) {
            EmitPreviewDiagnostics(checkpoint, "PXWASM-CAPTURE-001");
            return 0;
        }
        EmitFocus(true);
        EmitDebugControlResult(
            command, true, nullptr, nullptr,
            Json{{"checkpointId", checkpoint.checkpoint->id},
                 {"operationIndex",
                  checkpoint.checkpoint->operationIndex},
                 {"branchPath", checkpoint.checkpoint->branchPath}});
        (void)m_core.Preview()->Events();
        return 1;
    } else if (command == "restoreCheckpoint") {
        const auto checkpointId = payload.find("checkpointId");
        if (checkpointId == payload.end() ||
            !checkpointId->is_number_unsigned()) {
            EmitControlDiagnostic(
                "PXWASM-CHECKPOINT-001",
                "restoreCheckpoint requires an unsigned checkpointId.");
            return 0;
        }
        const auto restored = m_core.Preview()->RestoreCheckpoint(
            checkpointId->get<std::uint64_t>());
        if (!restored.accepted) {
            EmitPreviewDiagnostics(restored,
                                   "PXWASM-CHECKPOINT-002");
            return 0;
        }
        m_paused = true;
        SetPerformanceAudioPaused(true);
        EmitDebugControlResult(
            command, true, nullptr, nullptr,
            Json{{"checkpointId", checkpointId->get<std::uint64_t>()}});
        (void)m_core.Preview()->Events();
        return 1;
    } else if (command == "stop") {
        StopPerformanceAudio();
        m_stopped = true;
        m_previewSaves.clear();
        m_protocol.Emit("state",
                        Json{{"status", "stopped"}, {"mode", "wasm"}}.dump());
    } else {
        return 0;
    }
    if (command != "activateUiControl" && command != "seek" &&
        command != "seekStory" && command != "seekTimeline")
        EmitDebugControlResult(command, false);
    (void)m_core.Preview()->Events();
    return 1;
}

void WasmPreview::EmitControlDiagnostic(const std::string_view code,
                                        const std::string_view message) {
    m_protocol.Emit(
        "diagnostics",
        Json{{"diagnostics",
              Json::array({{{"severity", "error"},
                            {"code", code},
                            {"category", "Preview.Debugger"},
                            {"message", message},
                            {"suggestion",
                             "Apply the current committed revision and retry the debugger command."},
                            {"source",
                             {{"documentId", m_protocol.DocumentId()},
                              {"blockId", m_session
                                              ? m_session->VM().CurrentSourceId()
                                              : std::string{}},
                              {"line", m_session
                                           ? m_session->VM().CurrentSourceLine()
                                           : 0}}}}})}}
            .dump());
}

void WasmPreview::EmitDebugControlResult(
    const std::string_view action, const bool includeSnapshot,
    Json breakpointLines,
    Json unresolvedBreakpoints,
    Json extra) {
    if (!m_session) return;
    Json event = {{"kind", "controlResult"},
                  {"action", action},
                  {"state", action == "stop"
                                ? std::string_view{"stopped"}
                                : px::preview::VMStateName(m_session->VM().State())},
                  {"programCounter", m_session->VM().ProgramCounter()},
                  {"sourceLine", m_session->VM().CurrentSourceLine()},
                  {"sourceId", m_session->VM().CurrentSourceId()},
                  {"sourceDocumentId", m_protocol.DocumentId()},
                  {"script", m_session->VM().CurrentScript()},
                  {"choiceCount", m_session->VM().Choices().size()},
                  {"variables", nullptr},
                  {"callStack", nullptr},
                  {"runtimeSnapshot", nullptr},
                  {"breakpointLines", std::move(breakpointLines)},
                  {"unresolvedBreakpoints",
                   std::move(unresolvedBreakpoints)},
                  {"scriptBreakpoints", nullptr},
                  {"unresolvedScriptBreakpoints", nullptr},
                  {"scriptBackend", nullptr},
                  {"scriptPaused", nullptr},
                  {"scriptPauseReason", nullptr},
                  {"scriptCallStack", nullptr},
                  {"scriptWatches", nullptr}};
    if (const auto* scripts = m_core.Scripts()) {
        const auto& script = scripts->CaptureDebugState();
        event["scriptBackend"] = scripts->BackendId();
        event["scriptPaused"] = script.paused;
        event["scriptPauseReason"] = script.reason;
        event["scriptCallStack"] = m_core.ScriptCallStack();
    }
    if (extra.is_object()) {
        for (auto entry = extra.begin(); entry != extra.end(); ++entry)
            event[entry.key()] = entry.value();
    }
    if (includeSnapshot) {
        const auto state = m_session->CaptureState();
        event["variables"] = Json::object();
        for (const auto& [name, value] : state.variables)
            event["variables"][name] = value;
        event["callStack"] = Json::array();
        for (const auto& frame : state.vm.callStack)
            event["callStack"].push_back(
                {{"script", frame.script},
                 {"programCounter", frame.pc}});
        event["runtimeSnapshot"] = px::preview::RuntimeSnapshotJson(
            state, kRuntimeSnapshotItemLimit, state.ui.behavior, "runtime");
    }
    m_protocol.Emit("debug", event.dump());
}

void WasmPreview::EmitScriptDebugStateIfChanged() {
    if (!m_core.Scripts() || !m_session) return;
    const auto& script = m_core.Scripts()->CaptureDebugState();
    std::string signature = script.paused ? "paused:" : "running:";
    signature += script.reason;
    for (const auto& frame : script.frames) {
        signature += ":" + frame.source + ":" + frame.function +
                     ":" + std::to_string(frame.line);
        for (const auto& local : frame.locals)
            signature += ":" + local.name + "=" + local.value;
    }
    if (signature == m_lastScriptDebugSignature) return;
    m_lastScriptDebugSignature = std::move(signature);

    Json breakpoints = Json::array();
    for (const auto& breakpoint : m_core.ScriptBreakpoints())
        breakpoints.push_back(
            {{"source", breakpoint.source}, {"line", breakpoint.line}});
    m_protocol.Emit(
        "debug",
        Json{{"kind", "scriptState"},
             {"scope", "debugger"},
             {"state", px::preview::VMStateName(m_session->VM().State())},
             {"scriptBackend", m_core.Scripts()->BackendId()},
             {"scriptPaused", script.paused},
             {"scriptPauseReason", script.reason},
             {"scriptCallStack", m_core.ScriptCallStack()},
             {"scriptBreakpoints", std::move(breakpoints)},
             {"unresolvedScriptBreakpoints", Json::array()},
             {"scriptWatches", Json::array()}}
            .dump());
}

void WasmPreview::EmitFocus(const bool force) {
    if (!m_session) return;
    const std::string state(px::preview::VMStateName(m_session->VM().State()));
    if (state != m_lastVmState) {
        m_lastVmState = state;
        m_protocol.Emit(
            "state",
            Json{{"status", state},
                 {"mode", "wasm"},
                 {"reason", "vmTransition"}}
                .dump());
    }
    const auto& code = m_session->VM().CurrentProgram().code;
    int operationIndex = m_session->VM().ProgramCounter();
    if (m_operationFocusOverride && *m_operationFocusOverride >= 0 &&
        *m_operationFocusOverride < static_cast<int>(code.size())) {
        operationIndex = *m_operationFocusOverride;
    } else if (m_session->VM().State() == px::vn::VMState::WaitingClick &&
               operationIndex > 0) {
        --operationIndex;
    }
    if (operationIndex < 0 || operationIndex >= static_cast<int>(code.size()))
        operationIndex = -1;
    const std::string sourceId = operationIndex >= 0
        ? code[static_cast<std::size_t>(operationIndex)].sourceId
        : std::string{};
    const int line = operationIndex >= 0
        ? code[static_cast<std::size_t>(operationIndex)].line
        : 0;
    const std::string signature = state + ":" + sourceId + ":" +
                                  std::to_string(line) + ":" +
                                  std::to_string(operationIndex);
    if (!force && signature == m_lastFocus) return;
    m_lastFocus = signature;
    m_protocol.Emit(
        "runtimeFocus",
        Json{{"vmState", state},
             {"blockId", sourceId},
             {"line", line},
             {"operation", operationIndex >= 0 ? operationIndex + 1 : 0},
             {"operationIndex", operationIndex},
             {"operationTotal", code.size()}}
            .dump());
}

}  // namespace px::preview_wasm
