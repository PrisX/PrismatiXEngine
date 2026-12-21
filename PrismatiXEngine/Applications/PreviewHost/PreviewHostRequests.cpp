// PreviewHost::Handle: one protocol request, by type.
#include "Applications/PreviewHost/PreviewHost.h"

namespace px::preview_host {

void PreviewHost::Handle(const Json& request) {
    m_events->SetContext(request);
    const std::string requestId = request.value("requestId", std::string{});
    if (request.value("protocol", std::string{}) != kProtocol ||
        request.value("schemaRevision", 0U) != kSchemaRevision ||
        request.value("protocolVersion", 0U) != kProtocolVersion) {
        Write(Error(request, "protocol-mismatch", "Unsupported preview protocol contract"));
        return;
    }
    if (requestId.empty() || request.value("sessionId", std::string{}).empty() || !request.contains("documentId") ||
        !request["documentId"].is_string() || !request.contains("revision") ||
        !request["revision"].is_number_unsigned()) {
        Write(Error(request, "invalid-envelope", "sessionId, requestId, documentId and revision are required"));
        return;
    }
    const auto type = RequiredString(request, "type");
    if (!type) {
        Write(Error(request, "missing-type", "Preview request type is required"));
        return;
    }
    if (*type == "hello") {
        Json response = Response(request, "ready");
        // 2: binary Runtime IR files (format revision 2); JSON (1) is still read.
        response["runtimeIrSchemaRevision"] = 2;
        response["uiSchemaRevision"] = 1;
        response["renderMode"] = "nativeWindow";
        Write(response);
        spdlog::info("PreviewHost protocol session is ready");
        m_events->Push("state", Json{ { "scope", "host" }, { "state", "ready" }, { "reason", "handshakeCompleted" } });
        m_events->Push("debug", Json{ { "scope", "debugger" }, { "state", "detached" }, { "paused", false }, { "reason", "runtimeNotLoaded" } });
    }
    else if (*type == "shutdown") {
        Write(Response(request, "shutdownAccepted"));
        QueueExited("shutdownRequested", true);
        m_shutdown = true;
    }
    else if (*type == "applyRuntimeIr") {
        Apply(request, false);
    }
    else if (*type == "patchRuntimeIr") {
        Apply(request, true);
    }
    else if (*type == "applyUiScene") {
        ApplyUiScene(request);
    }
    else if (*type == "activateUiControl") {
        ActivateUiControl(request);
    }
    else if (*type == "seekStory") {
        if (!m_core.Preview()) {
            Write(Error(request, "runtime-not-loaded", "Load a document before seeking Story Preview"));
            return;
        }
        const auto operation = request.find("operationIndex");
        if (operation == request.end() || !operation->is_number_integer()) {
            Write(Error(request, "invalid-story-seek", "seekStory requires an integer operationIndex"));
            return;
        }
        std::vector<int> branchPath;
        if (const auto encoded = request.find("branchPath");
            encoded != request.end()) {
            if (!encoded->is_array()) {
                Write(Error(request, "invalid-story-seek", "seekStory branchPath must be an array"));
                return;
            }
            for (const auto& choice : *encoded) {
                // -1 (vn::kChoiceTimedOut): a timed choice ran out.
                if (!choice.is_number_integer() || choice.get<int>() < px::vn::kChoiceTimedOut) {
                    Write(Error(request, "invalid-story-seek",
                                "seekStory branchPath must contain choice indices, or -1 for a timed choice that ran out"));
                    return;
                }
                branchPath.push_back(choice.get<int>());
            }
        }
        const auto sought = m_core.Preview()->SeekStory(
            {operation->get<int>(), std::move(branchPath)});
        if (!sought.accepted) {
            WritePreviewFailure(request, "story-seek-rejected",
                                "Story seek could not be completed.", sought);
            return;
        }
        m_settleHudFrames = 2;
        Json response = RuntimeStateResponse(request, "storySeekAccepted");
        response["operationIndex"] = operation->get<int>();
        Write(response);
    }
    else if (*type == "applyTimeline") {
        const auto projectRoot = RequiredString(request, "projectRoot");
        const auto documentId = RequiredString(request, "documentId");
        const auto timeline = RequiredString(request, "timeline");
        if (!projectRoot || !documentId || !timeline) {
            Write(Error(request, "invalid-timeline-apply",
                        "applyTimeline requires projectRoot, documentId, and canonical timeline text"));
            return;
        }
        if (!EnsureRuntime(*projectRoot)) {
            Write(Error(request,
                        m_runtimeStartupErrorCode.empty()
                            ? "runtime-start-failed"
                            : m_runtimeStartupErrorCode,
                        m_runtimeStartupErrorMessage.empty()
                            ? "Native preview runtime could not start"
                            : m_runtimeStartupErrorMessage));
            return;
        }
        const double start = request.value("time", 0.0);
        const double speed = request.value("speed", 1.0);
        const std::string sourcePath = request.value(
            "sourcePath", "memory://preview/timeline.pxtimeline");
        const auto applied = m_core.Preview()->ApplyTimeline(
            {*documentId, request.value("revision", std::uint64_t{0}),
             *timeline, sourcePath, start, speed});
        if (!applied.accepted) {
            WritePreviewFailure(request, "timeline-apply-rejected",
                                "Runtime Timeline could not be applied.",
                                applied);
            return;
        }
        Json response = RuntimeStateResponse(request, "timelineApplied");
        response["playbackHandle"] = applied.playbackHandle;
        response["time"] = start;
        Write(response);
    }
    else if (*type == "seekTimeline") {
        if (!m_core.Preview()) {
            Write(Error(request, "runtime-not-loaded", "Load a document before seeking a Runtime Timeline"));
            return;
        }
        const auto handle = request.find("playbackHandle");
        const auto seconds = request.find("time");
        if (handle == request.end() || !handle->is_number_unsigned() ||
            seconds == request.end() || !seconds->is_number()) {
            Write(Error(request, "invalid-timeline-seek", "seekTimeline requires playbackHandle and time"));
            return;
        }
        const auto sought = m_core.Preview()->SeekTimeline(
            {handle->get<std::uint64_t>(), seconds->get<double>()});
        if (!sought.accepted) {
            WritePreviewFailure(request, "timeline-seek-rejected",
                                "Runtime Timeline seek could not be completed.",
                                sought);
            return;
        }
        Json response = RuntimeStateResponse(request, "timelineSeekAccepted");
        response["playbackHandle"] = handle->get<std::uint64_t>();
        response["time"] = seconds->get<double>();
        Write(response);
    }
    else if (*type == "resize") {
        if (!m_core.Preview()) {
            Write(Error(request, "runtime-not-loaded", "Load a document before resizing Preview"));
            return;
        }
        const auto width = request.find("width");
        const auto height = request.find("height");
        const double scale = request.value("scale", 1.0);
        if (width == request.end() || !width->is_number_integer() ||
            height == request.end() || !height->is_number_integer()) {
            Write(Error(request, "invalid-preview-size", "resize requires integer width and height"));
            return;
        }
        const auto resized = m_core.Preview()->Resize(
            width->get<int>(), height->get<int>(),
            static_cast<float>(scale));
        if (!resized.accepted) {
            WritePreviewFailure(request, "preview-resize-rejected",
                                "Preview could not be resized.", resized);
            return;
        }
        Write(RuntimeStateResponse(request, "resizeAccepted"));
    }
    else if (*type == "advance") {
        if (!m_session) {
            Write(Error(request, "runtime-not-loaded", "Load a document before advancing Preview"));
            return;
        }
        const auto state = m_session->VM().State();
        if (state != px::vn::VMState::WaitingClick && state != px::vn::VMState::WaitingTimer) {
            Write(Error(request, "preview-cannot-advance", "Advance requires a click- or timer-waiting Runtime"));
            return;
        }
        const auto advanced = m_core.Preview()->Advance();
        if (!advanced.accepted) {
            WritePreviewFailure(request, "preview-cannot-advance",
                                "Preview could not advance.", advanced);
            return;
        }
        Write(RuntimeStateResponse(request, "advanceAccepted"));
    }
    else if (*type == "pointerClick") {
        // A click on the game screen at logical coordinates: a control there
        // takes it; otherwise it advances the Story on the HUD or under a
        // story overlay, as a reader's click does.
        if (!m_session) {
            Write(Error(request, "runtime-not-loaded", "Load a document before clicking Preview"));
            return;
        }
        const auto x = request.find("x");
        const auto y = request.find("y");
        int width = 0;
        int height = 0;
        m_runtime->Renderer().GetLogicalSize(width, height);
        if (x == request.end() || y == request.end() || !x->is_number() || !y->is_number() ||
            !std::isfinite(x->get<double>()) || !std::isfinite(y->get<double>()) || x->get<double>() < 0.0 ||
            y->get<double>() < 0.0 || x->get<double>() > width || y->get<double>() > height) {
            Write(Error(request, "invalid-pointer",
                        "pointerClick needs x and y inside the game's logical screen (0 to its width and height)"));
            return;
        }
        m_pendingPointerClick = px::Vec2{x->get<float>(), y->get<float>()};
        Write(RuntimeStateResponse(request, "pointerClickQueued"));
    }
    else if (*type == "selectChoice") {
        if (!m_session || m_session->VM().State() != px::vn::VMState::WaitingChoice) {
            Write(Error(request, "preview-not-waiting-choice", "Choice selection requires a choice-waiting Runtime"));
            return;
        }
        const auto index = request.find("index");
        if (index == request.end() || !index->is_number_integer() || index->get<int>() < 0 ||
            static_cast<std::size_t>(index->get<int>()) >= m_session->VM().Choices().size()) {
            Write(Error(request, "invalid-choice-index", "Choice index must identify a current Runtime choice"));
            return;
        }
        const auto selected =
            m_core.Preview()->SelectChoice(index->get<int>());
        if (!selected.accepted) {
            WritePreviewFailure(request, "invalid-choice-index",
                                "Preview could not select the choice.",
                                selected);
            return;
        }
        Write(RuntimeStateResponse(request, "choiceAccepted"));
    }
    else if (*type == "setAudioLevels") {
        if (!m_session || !m_runtime) {
            Write(Error(request, "runtime-not-loaded", "Load a document before controlling Preview audio"));
            return;
        }
        const auto levels = request.find("levels");
        if (levels == request.end() || !levels->is_object() || levels->empty()) {
            Write(Error(request, "invalid-audio-levels", "setAudioLevels requires at least one named level"));
            return;
        }
        static const std::set<std::string> allowed = { "main", "music", "voice", "sfx", "ambience" };
        for (const auto& [name, value] : levels->items()) {
            if (!allowed.contains(name) || !value.is_number_integer() || value.get<int>() < 0 || value.get<int>() > 128) {
                Write(Error(request, "invalid-audio-levels", "Audio levels must use known channels and integer values from 0 to 128"));
                return;
            }
        }
        auto& audio = m_runtime->Audio();
        if (levels->contains("main")) audio.SetMainVolume((*levels)["main"].get<int>());
        if (levels->contains("music")) audio.SetBGMVolume((*levels)["music"].get<int>());
        if (levels->contains("voice")) audio.SetVoiceVolume((*levels)["voice"].get<int>());
        if (levels->contains("sfx")) audio.SetSEVolume((*levels)["sfx"].get<int>());
        if (levels->contains("ambience")) audio.SetAmbienceVolume((*levels)["ambience"].get<int>());
        const auto applied = audio.CaptureState();
        Json response = RuntimeStateResponse(request, "audioLevelsSet");
        response["audioLevels"] = { { "main", applied.mainVolume },
                                    { "music", applied.musicVolume },
                                    { "voice", applied.voiceVolume },
                                    { "sfx", applied.sfxVolume },
                                    { "ambience", applied.ambienceVolume } };
        Write(response);
    }
    else if (*type == "setReducedMotion") {
        // The Player's reducedMotion setting, kept across documents.
        const auto value = request.find("value");
        if (value == request.end() || !value->is_boolean()) {
            Write(Error(request, "invalid-setting", "setReducedMotion takes \"value\": true or false"));
            return;
        }
        m_core.SetReducedMotion(value->get<bool>());
        Json response = Response(request, "reducedMotionSet");
        response["reducedMotion"] = m_core.ReducedMotion();
        Write(response);
    }
    else if (*type == "play" || *type == "continue") {
        if (!m_session) {
            Write(Error(request, "runtime-not-loaded", "Load a document before controlling Preview"));
            return;
        }
        const auto controlled = *type == "play"
            ? m_core.Preview()->Play()
            : m_core.Preview()->Continue();
        if (!controlled.accepted) {
            WritePreviewFailure(request, "preview-cannot-play",
                                "Preview could not resume.", controlled);
            return;
        }
        if (*type == "play" && request.value("showTitle", false)) {
            (void)m_core.Preview()->Pause();
            const auto shown = m_hud.ShowTitle();
            if (!shown) {
                Write(Error(request, "preview-title-rejected", StatusMessage(shown, "Title could not be shown")));
                return;
            }
        }
        Write(RuntimeStateResponse(request, *type == "play" ? "playAccepted" : "continueAccepted"));
    }
    else if (*type == "pause") {
        if (!m_session) {
            Write(Error(request, "runtime-not-loaded", "Load a document before controlling Preview"));
            return;
        }
        const auto paused = m_core.Preview()->Pause();
        if (!paused.accepted) {
            WritePreviewFailure(request, "preview-cannot-pause",
                                "Preview is already paused or has finished.",
                                paused);
            return;
        }
        Write(RuntimeStateResponse(request, "pauseAccepted"));
    }
    else if (*type == "step") {
        if (!m_session || m_session->VM().State() != px::vn::VMState::Paused || m_session->VM().ManuallyPaused()) {
            Write(Error(request, "invalid-debug-state", "Step requires a breakpoint-paused runtime"));
            return;
        }
        m_session->VM().DebugStep();
        Write(RuntimeStateResponse(request, "stepAccepted"));
    }
    else if (*type == "storyDebug") {
        // The Story debugger (docs/studio-preview.md#story-debugger): the
        // response carries its answer as `result`; stops and the story's end
        // follow as "debug" events {"scope": "storyDebug", "event": {...}}.
        // Before a document is loaded, breakpoints and watches wait for it
        // (each apply binds them again).
        if (!m_storyDebugger) m_storyDebugger = std::make_unique<px::debug::StoryDebugger>();
        if (!m_storyDebugger->Attached() && m_session) m_storyDebugger->Attach(m_session.get());
        Json response = Response(request, "storyDebugResult");
        response["result"] = m_storyDebugger->Handle(request.value("request", Json()));
        Write(response);
        PushStoryDebugEvents();
    }
    else if (*type == "capture") {
        if (!m_session) {
            Write(Error(request, "runtime-not-loaded", "Load a document before capturing Preview state"));
            return;
        }
        const auto checkpoint = m_core.Preview()->CaptureCheckpoint();
        if (!checkpoint.accepted || !checkpoint.checkpoint) {
            WritePreviewFailure(request, "capture-rejected",
                                "Preview checkpoint could not be captured.",
                                checkpoint);
            return;
        }
        Json response = RuntimeStateResponse(request, "stateCaptured");
        const auto state = m_session->CaptureState();
        response["variables"] = px::preview::ScalarVariablesJson(state);
        response["callStack"] = Json::array();
        for (const auto& frame : state.vm.callStack) {
            response["callStack"].push_back({ { "script", frame.script }, { "programCounter", frame.pc } });
        }
        response["runtimeSnapshot"] = RuntimeSnapshotPayload(state);
        response["checkpointId"] = checkpoint.checkpoint->id;
        response["operationIndex"] = checkpoint.checkpoint->operationIndex;
        response["branchPath"] = checkpoint.checkpoint->branchPath;
        Write(response);
    }
    else if (*type == "restoreCheckpoint") {
        if (!m_core.Preview()) {
            Write(Error(request, "runtime-not-loaded", "Load a document before restoring Preview state"));
            return;
        }
        const auto checkpointId = request.find("checkpointId");
        if (checkpointId == request.end() ||
            !checkpointId->is_number_unsigned()) {
            Write(Error(request, "invalid-checkpoint", "restoreCheckpoint requires an unsigned checkpointId"));
            return;
        }
        const auto restored = m_core.Preview()->RestoreCheckpoint(
            checkpointId->get<std::uint64_t>());
        if (!restored.accepted) {
            WritePreviewFailure(request, "checkpoint-restore-rejected",
                                "Preview checkpoint could not be restored.",
                                restored);
            return;
        }
        Json response = RuntimeStateResponse(request, "checkpointRestored");
        response["checkpointId"] = checkpointId->get<std::uint64_t>();
        Write(response);
    }
    else if (*type == "setBreakpoints") {
        if (!m_session) {
            Write(Error(request, "runtime-not-loaded", "Load a document before setting breakpoints"));
            return;
        }
        const auto breakpoints = request.find("lines");
        if (breakpoints == request.end() || !breakpoints->is_array()) {
            Write(Error(request, "invalid-breakpoints", "setBreakpoints requires an array of positive source lines"));
            return;
        }
        std::set<int> requestedLines;
        for (const auto& line : *breakpoints) {
            if (!line.is_number_integer() || line.get<int>() <= 0) {
                Write(Error(request, "invalid-breakpoints", "breakpoint lines must be positive integers"));
                return;
            }
            requestedLines.insert(line.get<int>());
        }
        auto resolved = m_core.SetStoryBreakpoints(requestedLines);
        Json response = RuntimeStateResponse(request, "breakpointsSet");
        response["breakpointLines"] = std::move(resolved.verified);
        response["unresolvedBreakpoints"] = std::move(resolved.unresolved);
        Write(response);
    }
    else if (*type == "setScriptBreakpoints") {
        if (!m_core.Scripts() || m_projectRoot.empty()) {
            Write(Error(request, "runtime-not-loaded", "Load a document before setting script breakpoints"));
            return;
        }
        const auto breakpoints = request.find("breakpoints");
        if (breakpoints == request.end() || !breakpoints->is_array()) {
            Write(Error(request, "invalid-script-breakpoints", "setScriptBreakpoints requires source and line objects"));
            return;
        }
        std::vector<px::script::DebugBreakpoint> verifiedBreakpoints;
        Json verified = Json::array();
        Json unresolved = Json::array();
        for (const auto& breakpoint : *breakpoints) {
            if (!breakpoint.is_object() || !breakpoint.contains("source") || !breakpoint["source"].is_string() ||
                !breakpoint.contains("line") || !breakpoint["line"].is_number_integer()) {
                Write(Error(request, "invalid-script-breakpoints", "Script breakpoints require a project-relative source and positive line"));
                return;
            }
            const auto source = SafeProjectRelativePath(breakpoint["source"].get<std::string>());
            const int line = breakpoint["line"].get<int>();
            if (!source || line <= 0) {
                Write(Error(request, "invalid-script-breakpoints", "Script breakpoint paths and lines must be safe and positive"));
                return;
            }
            const auto loaded = ReadProjectFile(px::PathToUtf8(m_projectRoot), *source);
            std::size_t lineCount = 0;
            if (loaded) {
                lineCount = 1 + static_cast<std::size_t>(std::count(loaded->second.begin(), loaded->second.end(), '\n'));
            }
            const Json item{ { "source", *source }, { "line", line } };
            if (loaded && static_cast<std::size_t>(line) <= lineCount) {
                verifiedBreakpoints.push_back({ *source, line });
                verified.push_back(item);
            }
            else {
                unresolved.push_back(item);
            }
        }
        m_core.SetScriptBreakpoints(std::move(verifiedBreakpoints));
        Json response = RuntimeStateResponse(request, "scriptBreakpointsSet");
        response["scriptBreakpoints"] = std::move(verified);
        response["unresolvedScriptBreakpoints"] = std::move(unresolved);
        Write(response);
    }
    else if (*type == "scriptPause") {
        if (!m_core.Scripts() || !m_core.Scripts()->DebugPause()) {
            Write(Error(request, "script-cannot-pause", "Script execution is already paused or no debug session is available"));
            return;
        }
        Write(RuntimeStateResponse(request, "scriptPauseAccepted"));
    }
    else if (*type == "scriptContinue") {
        if (!m_core.Scripts() || !m_core.Scripts()->DebugContinue()) {
            Write(Error(request, "invalid-script-debug-state", "Continue requires paused script execution"));
            return;
        }
        Write(RuntimeStateResponse(request, "scriptContinueAccepted"));
    }
    else if (*type == "scriptStep") {
        if (!m_core.Scripts() || !m_core.Scripts()->DebugStep()) {
            Write(Error(request, "invalid-script-debug-state", "Step requires paused script execution"));
            return;
        }
        Write(RuntimeStateResponse(request, "scriptStepAccepted"));
    }
    else if (*type == "evaluateScriptWatches") {
        if (!m_core.Scripts() || !m_core.Scripts()->CaptureDebugState().paused) {
            Write(Error(request, "invalid-script-debug-state", "Watch evaluation requires paused script execution"));
            return;
        }
        const auto watches = request.find("watches");
        if (watches == request.end() || !watches->is_array()) {
            Write(Error(request, "invalid-script-watches", "evaluateScriptWatches requires an array of watch expressions"));
            return;
        }
        const auto evaluated = m_core.EvaluateScriptWatches(*watches);
        if (!evaluated) {
            Write(Error(request, "invalid-script-watches", "Script watches must be strings up to 256 characters"));
            return;
        }
        Json response = RuntimeStateResponse(request, "scriptWatchesEvaluated");
        response["scriptWatches"] = *evaluated;
        Write(response);
    }
    else if (*type == "stop") {
        m_core.Stop();
        if (m_storyDebugger) m_storyDebugger->Attach(nullptr);
        m_session.reset();
        m_runtime.reset();
        m_projectRoot.clear();
        m_appliedRevisions.clear();
        m_appliedUiRevisions.clear();
        m_appliedUiDocuments.clear();
        m_runtimeSources.clear();
        m_showUiPreview = false;
        m_activeUiSceneId.clear();
        m_activeUiRevision = 0;
        m_lastRuntimeState.clear();
        m_lastDebugState.clear();
        m_lastUiDebugState.clear();
        Write(Response(request, "stopAccepted"));
        m_events->Push("state", Json{ { "scope", "host" }, { "state", "stopped" }, { "reason", "stopAccepted" } });
        m_events->Push("debug", Json{ { "scope", "debugger" }, { "state", "detached" }, { "paused", false }, { "reason", "runtimeStopped" } });
    }
    else {
        Write(Error(request, "unknown-request", "Unknown preview request type"));
    }
}

}  // namespace px::preview_host
