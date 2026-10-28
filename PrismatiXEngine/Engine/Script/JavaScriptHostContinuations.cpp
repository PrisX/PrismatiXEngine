#include "Engine/Script/JavaScriptHostInternal.h"

// Suspended commands and Actions: generators, promises, waits, the frame
// update that resumes them, their capture and restore, and cancellation.

namespace px::script {

bool JavaScriptHost::Impl::IsGenerator(JSValueConst value) const {
    if (!JS_IsObject(value)) return false;
    JSValue next = JS_GetPropertyStr(context, value, "next");
    const bool generator = JS_IsFunction(context, next);
    JS_FreeValue(context, next);
    return generator;
}

std::string JavaScriptHost::Impl::PromiseFailure(JSValueConst promise) {
    JSValue reason = JS_PromiseResult(context, promise);
    std::string message = ValueText(reason);
    JS_FreeValue(context, reason);
    return message;
}

JavaScriptHost::Impl::StepResult JavaScriptHost::Impl::ObservePromise(
    JSValueConst promise, JSValue& resume, JSValue& reject, WaitToken& wait,
    const std::string& source) {
    int jobs = 0;
    while (JS_IsJobPending(runtime) && jobs++ < 64) {
        JSContext* jobContext = nullptr;
        BeginExecution();
        const int result = JS_ExecutePendingJob(runtime, &jobContext);
        EndExecution();
        if (result < 0) {
            EndPromiseCapture();
            DiscardCreatedPromiseWait();
            Error(source, Exception());
            return StepResult::Failed;
        }
    }
    if (JS_IsJobPending(runtime)) {
        EndPromiseCapture();
        DiscardCreatedPromiseWait();
        Error(source, "JavaScript Promise exceeded the pending-job budget");
        return StepResult::Failed;
    }
    EndPromiseCapture();

    const auto state = JS_PromiseState(context, promise);
    if (state == JS_PROMISE_REJECTED) {
        DiscardCreatedPromiseWait();
        Error(source, PromiseFailure(promise));
        return StepResult::Failed;
    }
    if (state == JS_PROMISE_FULFILLED) {
        if (createdPromiseWait) {
            DiscardCreatedPromiseWait();
            Error(source, "async callback created an engine wait without awaiting it");
            return StepResult::Failed;
        }
        wait = {};
        return StepResult::Finished;
    }
    if (state != JS_PROMISE_PENDING || !createdPromiseWait) {
        DiscardCreatedPromiseWait();
        Error(source,
              "async callback suspended outside a persistent Engine wait operation");
        return StepResult::Failed;
    }

    wait = std::move(createdPromiseWait->wait);
    resume = createdPromiseWait->resolve;
    reject = createdPromiseWait->reject;
    createdPromiseWait.reset();
    return StepResult::Yielded;
}

JavaScriptHost::Impl::StepResult JavaScriptHost::Impl::StepPromise(
    JSValueConst promise, JSValue& resume, JSValue& reject, WaitToken& wait,
    const std::string& source) {
    if (JS_IsUndefined(resume)) {
        Error(source, "JavaScript Promise continuation has no engine resolver");
        return StepResult::Failed;
    }
    BeginPromiseCapture();
    JSValue argument = JS_UNDEFINED;
    BeginExecution();
    JSValue result = JS_Call(context, resume, JS_UNDEFINED, 1, &argument);
    EndExecution();
    JS_FreeValue(context, resume);
    JS_FreeValue(context, reject);
    resume = JS_UNDEFINED;
    reject = JS_UNDEFINED;
    if (JS_IsException(result)) {
        EndPromiseCapture();
        DiscardCreatedPromiseWait();
        Error(source, Exception());
        JS_FreeValue(context, result);
        return StepResult::Failed;
    }
    JS_FreeValue(context, result);
    return ObservePromise(promise, resume, reject, wait, source);
}

JavaScriptHost::Impl::StepResult JavaScriptHost::Impl::StepGenerator(
    JSValueConst generator, WaitToken& wait, const std::string& source) {
    JSValue next = JS_GetPropertyStr(context, generator, "next");
    if (!JS_IsFunction(context, next)) {
        JS_FreeValue(context, next);
        Error(source, "JavaScript continuation no longer has a next() function");
        return StepResult::Failed;
    }
    BeginExecution();
    JSValue result = JS_Call(context, next, generator, 0, nullptr);
    EndExecution();
    JS_FreeValue(context, next);
    if (JS_IsException(result)) {
        Error(source, Exception());
        JS_FreeValue(context, result);
        return StepResult::Failed;
    }
    if (!JS_IsObject(result)) {
        JS_FreeValue(context, result);
        Error(source, "JavaScript generator returned a malformed iterator result");
        return StepResult::Failed;
    }
    JSValue doneValue = JS_GetPropertyStr(context, result, "done");
    const int done = JS_ToBool(context, doneValue);
    JS_FreeValue(context, doneValue);
    if (done < 0) {
        JS_FreeValue(context, result);
        Error(source, Exception());
        return StepResult::Failed;
    }
    if (done != 0) {
        JS_FreeValue(context, result);
        wait = {};
        return StepResult::Finished;
    }

    JSValue yielded = JS_GetPropertyStr(context, result, "value");
    JS_FreeValue(context, result);
    if (!JS_IsObject(yielded)) {
        JS_FreeValue(context, yielded);
        Error(source,
              "JavaScript generators must yield an Engine await token");
        return StepResult::Failed;
    }
    JSValue kindValue = JS_GetPropertyStr(context, yielded, "kind");
    const auto kind = JS_IsString(kindValue) ? String(kindValue) : std::nullopt;
    JS_FreeValue(context, kindValue);
    if (!kind || (*kind != "timer" && *kind != "animation" &&
                  *kind != "screen-effect" && *kind != "video" &&
                  *kind != "audio")) {
        JS_FreeValue(context, yielded);
        Error(source, "JavaScript generator yielded an unknown wait token");
        return StepResult::Failed;
    }
    WaitToken parsed;
    parsed.kind = *kind;
    if (parsed.kind == "timer") {
        JSValue secondsValue = JS_GetPropertyStr(context, yielded, "seconds");
        double seconds = 0.0;
        const bool valid = JS_IsNumber(secondsValue) &&
                           JS_ToFloat64(context, &seconds, secondsValue) == 0 &&
                           std::isfinite(seconds) && seconds >= 0.0;
        JS_FreeValue(context, secondsValue);
        if (!valid) {
            JS_FreeValue(context, yielded);
            Error(source, "JavaScript timer wait token is invalid");
            return StepResult::Failed;
        }
        parsed.remainingSeconds = static_cast<float>(seconds);
    } else {
        JSValue handleValue = JS_GetPropertyStr(context, yielded, "handle");
        std::int64_t handle = 0;
        const bool valid = JS_IsNumber(handleValue) &&
                           JS_ToInt64(context, &handle, handleValue) == 0 &&
                           handle >= 0;
        JS_FreeValue(context, handleValue);
        if (!valid) {
            JS_FreeValue(context, yielded);
            Error(source, "JavaScript animation wait token is invalid");
            return StepResult::Failed;
        }
        parsed.handle = static_cast<std::uint64_t>(handle);
    }
    JS_FreeValue(context, yielded);
    wait = std::move(parsed);
    return StepResult::Yielded;
}

std::optional<JavaScriptHost::Impl::ReplayedContinuation> JavaScriptHost::Impl::ReplayToBoundary(
    JSValueConst callback, const int argumentCount, JSValueConst* arguments,
    const std::uint32_t yieldIndex, const std::string& source,
    const EngineOperationJournal& journal) {
    JournalScope journalScope(*this, journal);
    BeginPromiseCapture();
    BeginExecution();
    JSValue continuation = JS_Call(context, callback, JS_UNDEFINED,
                                   argumentCount, arguments);
    EndExecution();
    if (JS_IsException(continuation)) {
        EndPromiseCapture();
        DiscardCreatedPromiseWait();
        Error(source, Exception());
        JS_FreeValue(context, continuation);
        return std::nullopt;
    }

    ReplayedContinuation replayed;
    replayed.continuation = continuation;
    StepResult result = StepResult::Failed;
    if (IsGenerator(continuation)) {
        EndPromiseCapture();
        DiscardCreatedPromiseWait();
        for (std::uint32_t index = 0; index < yieldIndex; ++index) {
            result = StepGenerator(continuation, replayed.wait, source);
            if (result != StepResult::Yielded) break;
        }
    } else if (JS_IsPromise(continuation)) {
        replayed.flavor = ContinuationFlavor::Promise;
        result = ObservePromise(continuation, replayed.resume,
                                replayed.reject, replayed.wait, source);
        for (std::uint32_t index = 1;
             result == StepResult::Yielded && index < yieldIndex; ++index) {
            result = StepPromise(continuation, replayed.resume,
                                 replayed.reject, replayed.wait, source);
        }
    } else {
        EndPromiseCapture();
        DiscardCreatedPromiseWait();
        Error(source,
              "checkpoint callback no longer returns a persistent continuation");
    }

    if (result == StepResult::Yielded &&
        replayJournalCursor == journal.size()) return replayed;
    if (result == StepResult::Yielded)
        Error(source,
              "engine operation journal contains calls beyond the restored checkpoint");
    JS_FreeValue(context, replayed.continuation);
    JS_FreeValue(context, replayed.resume);
    JS_FreeValue(context, replayed.reject);
    return std::nullopt;
}

void JavaScriptHost::Update(const float deltaSeconds) {
    if (!m_impl->runtime) return;
    Impl::EntryScope entry(*m_impl);
    m_impl->raw.BeginFrame();

    for (const auto& realm : m_impl->extensionRealms)
        realm->Update(deltaSeconds);

    const auto ready = [this, deltaSeconds](Impl::WaitToken& wait) {
        if (wait.kind == "dialogue") return wait.remainingSeconds > 0.0f;
        if (wait.kind == "debug") return false;
        if (wait.kind == "debug-resume") return true;
        if (wait.kind == "animation")
            return !m_impl->services.timeline ||
                   !m_impl->services.timeline->Playing(wait.handle);
        if (wait.kind == "screen-effect")
            return !m_impl->services.renderer ||
                   !m_impl->services.renderer->ScreenEffectPlaying(wait.handle);
        if (wait.kind == "video") {
            if (!m_impl->services.videoStatus) return true;
            const std::string state = m_impl->services.videoStatus(wait.handle);
            return state != "playing" && state != "paused";
        }
        if (wait.kind == "audio") {
            if (!m_impl->services.audio) {
                wait.failure = "Audio service became unavailable while awaiting playback";
                return true;
            }
            const auto status = m_impl->services.audio->Status(
                audio::AudioEngine::AudioHandle{wait.handle});
            if (status == audio::AudioEngine::PlaybackStatus::Invalid) {
                wait.failure = "Awaited audio handle is invalid or no longer retained: " +
                               std::to_string(wait.handle);
                return true;
            }
            if (status == audio::AudioEngine::PlaybackStatus::Failed) {
                wait.failure = "Awaited audio playback failed: " +
                               std::to_string(wait.handle);
                return true;
            }
            return status == audio::AudioEngine::PlaybackStatus::Completed ||
                   status == audio::AudioEngine::PlaybackStatus::Stopped;
        }
        if (wait.kind == "timer") {
            wait.remainingSeconds -= std::max(0.0f, deltaSeconds);
            return wait.remainingSeconds <= 0.0f;
        }
        return true;
    };

    for (auto iterator = m_impl->pendingCommands.begin();
         iterator != m_impl->pendingCommands.end();) {
        if (iterator->cancelRequested || !ready(iterator->wait)) {
            ++iterator;
            continue;
        }
        const auto source = "command:" + iterator->command.type;
        Impl::JournalScope journalScope(*m_impl, iterator->journal);
        Impl::CommandScope commandScope(*m_impl, &iterator->command);
        const auto result = !iterator->wait.failure.empty()
                                ? (m_impl->Error(source, iterator->wait.failure),
                                   Impl::StepResult::Failed)
                            : iterator->flavor == Impl::ContinuationFlavor::Promise
                                ? m_impl->StepPromise(
                                      iterator->continuation, iterator->resume,
                                      iterator->reject, iterator->wait, source)
                                : m_impl->StepGenerator(
                                      iterator->continuation, iterator->wait,
                                      source);
        if (result == Impl::StepResult::Yielded) {
            ++iterator->yieldIndex;
            ++iterator;
            continue;
        }
        m_impl->FreeContinuation(*iterator);
        iterator = m_impl->pendingCommands.erase(iterator);
    }

    for (auto iterator = m_impl->pendingActions.begin();
         iterator != m_impl->pendingActions.end();) {
        if (iterator->cancelRequested || !ready(iterator->wait)) {
            ++iterator;
            continue;
        }
        const auto source = "action:" + iterator->invocation.action;
        Impl::JournalScope journalScope(*m_impl, iterator->journal);
        const auto result = !iterator->wait.failure.empty()
                                ? (m_impl->Error(source, iterator->wait.failure),
                                   Impl::StepResult::Failed)
                            : iterator->flavor == Impl::ContinuationFlavor::Promise
                                ? m_impl->StepPromise(
                                      iterator->continuation, iterator->resume,
                                      iterator->reject, iterator->wait, source)
                                : m_impl->StepGenerator(
                                      iterator->continuation, iterator->wait,
                                      source);
        if (result == Impl::StepResult::Yielded) {
            ++iterator->yieldIndex;
            ++iterator;
            continue;
        }
        m_impl->actionTerminalStates[iterator->id] =
            result == Impl::StepResult::Finished
                ? ui::ActionExecutionState::Completed
                : ui::ActionExecutionState::Failed;
        m_impl->FreeContinuation(*iterator);
        iterator = m_impl->pendingActions.erase(iterator);
    }

    int jobs = 0;
    while (JS_IsJobPending(m_impl->runtime) && jobs++ < 64) {
        JSContext* context = nullptr;
        m_impl->BeginExecution();
        const int result = JS_ExecutePendingJob(m_impl->runtime, &context);
        m_impl->EndExecution();
        if (result < 0) {
            m_impl->Error("promise-job", m_impl->Exception());
            break;
        }
    }
}

bool JavaScriptHost::AdvanceDialogueWait(vn::Dialogue& dialogue) {
    for (const auto& realm : m_impl->extensionRealms)
        if (realm->AdvanceDialogueWait(dialogue)) return true;
    for (auto& pending : m_impl->pendingCommands) {
        if (pending.cancelRequested || pending.wait.kind != "dialogue") continue;
        if (!dialogue.Finished()) dialogue.ShowAll();
        else pending.wait.remainingSeconds = 1.0f;
        return true;
    }
    return false;
}

bool JavaScriptHost::HasPendingCommand() const {
    return std::ranges::any_of(m_impl->pendingCommands,
                               [](const auto& pending) {
                                   return !pending.cancelRequested;
                               }) ||
           std::ranges::any_of(m_impl->extensionRealms, [](const auto& realm) {
               return realm->HasPendingCommand();
           });
}

bool JavaScriptHost::HasPendingAction() const {
    return std::ranges::any_of(m_impl->pendingActions,
                               [](const auto& pending) {
                                   return !pending.cancelRequested;
                               }) ||
           std::ranges::any_of(m_impl->extensionRealms, [](const auto& realm) {
               return realm->HasPendingAction();
           });
}

PendingCommandsState JavaScriptHost::CapturePending() const {
    PendingCommandsState state;
    state.reserve(m_impl->pendingCommands.size());
    for (const auto& pending : m_impl->pendingCommands) {
        if (pending.cancelRequested) continue;
        state.push_back({.sourceId = m_impl->extensionId,
                         .command = pending.command,
                         .yieldIndex = pending.yieldIndex,
                         .waitKind = pending.wait.kind,
                         .handle = pending.wait.handle,
                         .remainingSeconds = pending.wait.remainingSeconds,
                         .journal = pending.journal});
    }
    for (const auto& realm : m_impl->extensionRealms) {
        auto child = realm->CapturePending();
        state.insert(state.end(), std::make_move_iterator(child.begin()),
                     std::make_move_iterator(child.end()));
    }
    return state;
}

PendingActionsState JavaScriptHost::CapturePendingActions() const {
    PendingActionsState state;
    state.reserve(m_impl->pendingActions.size());
    for (const auto& pending : m_impl->pendingActions) {
        if (pending.cancelRequested) continue;
        state.push_back({.sourceId = m_impl->extensionId,
                         .id = pending.id,
                         .invocation = pending.invocation,
                         .yieldIndex = pending.yieldIndex,
                         .waitKind = pending.wait.kind,
                         .handle = pending.wait.handle,
                         .remainingSeconds = pending.wait.remainingSeconds,
                         .journal = pending.journal});
    }
    for (const auto& realm : m_impl->extensionRealms) {
        auto child = realm->CapturePendingActions();
        state.insert(state.end(), std::make_move_iterator(child.begin()),
                     std::make_move_iterator(child.end()));
    }
    return state;
}

Status JavaScriptHost::RestorePending(const PendingCommandsState& state) {
    if (m_impl->isExtensionRealm)
        return RestorePendingInCurrentRealm(state);

    PendingCommandsState local;
    std::unordered_map<JavaScriptHost*, PendingCommandsState> grouped;
    for (const auto& saved : state) {
        if (saved.sourceId.empty()) {
            local.push_back(saved);
            continue;
        }
        const auto realm = std::ranges::find_if(
            m_impl->extensionRealms, [&](const auto& candidate) {
                return candidate->m_impl->extensionId == saved.sourceId;
            });
        if (realm == m_impl->extensionRealms.end())
            return Status::Fail(ScriptDiagnostic(
                "PXJS7505", "Saved JavaScript extension realm is unavailable",
                saved.sourceId));
        grouped[realm->get()].push_back(saved);
    }
    Status status = RestorePendingInCurrentRealm(local);
    if (!status) return status;
    for (const auto& realm : m_impl->extensionRealms) {
        status = realm->RestorePendingInCurrentRealm(grouped[realm.get()]);
        if (!status) return status;
    }
    return Status::Ok();
}

Status JavaScriptHost::RestorePendingInCurrentRealm(
    const PendingCommandsState& state) {
    Impl::EntryScope entry(*m_impl);
    std::vector<Impl::PendingCommandContinuation> candidate;
    candidate.reserve(state.size());

    const auto fail = [this, &candidate](std::string code, std::string message,
                             std::string details) {
        for (auto& pending : candidate)
            m_impl->FreeContinuation(pending);
        candidate.clear();
        return Status::Fail(ScriptDiagnostic(
            std::move(code), std::move(message), std::move(details)));
    };

    for (const auto& saved : state) {
        const bool validTimer = saved.waitKind != "timer" ||
                                (std::isfinite(saved.remainingSeconds) &&
                                 saved.remainingSeconds >= 0.0f);
        const bool validDialogue = saved.waitKind != "dialogue" ||
                                   saved.remainingSeconds == 0.0f ||
                                   saved.remainingSeconds == 1.0f;
        if (saved.yieldIndex == 0 || !validTimer || !validDialogue ||
            (saved.waitKind != "timer" && saved.waitKind != "animation" &&
             saved.waitKind != "screen-effect" && saved.waitKind != "video" &&
            saved.waitKind != "audio" && saved.waitKind != "dialogue")) {
            return fail("PXJS7501", "Saved JavaScript await checkpoint is invalid",
                        saved.command.type);
        }
        const auto callback = m_impl->commands.find(saved.command.type);
        if (callback == m_impl->commands.end()) {
            return fail("PXJS7502", "Saved JavaScript command is no longer registered",
                        saved.command.type);
        }

        auto [signal, abort] = m_impl->CreateCancellation();
        JSValue parameters[] = {m_impl->CommandArguments(saved.command),
                                m_impl->CommandContext(signal)};
        JS_FreeValue(m_impl->context, signal);
        Impl::CommandScope commandScope(*m_impl, &saved.command);
        auto replayed = m_impl->ReplayToBoundary(
            callback->second, 2, parameters, saved.yieldIndex,
            "restore-command:" + saved.command.type, saved.journal);
        JS_FreeValue(m_impl->context, parameters[0]);
        JS_FreeValue(m_impl->context, parameters[1]);
        if (!replayed) {
            JS_FreeValue(m_impl->context, abort);
            return fail("PXJS7503", "JavaScript command checkpoint replay failed",
                        saved.command.type);
        }
        if (replayed->wait.kind != saved.waitKind) {
            JS_FreeValue(m_impl->context, replayed->continuation);
            JS_FreeValue(m_impl->context, replayed->resume);
            JS_FreeValue(m_impl->context, replayed->reject);
            JS_FreeValue(m_impl->context, abort);
            return fail("PXJS7504", "JavaScript command await structure changed",
                        saved.command.type);
        }

        Impl::PendingCommandContinuation pending;
        pending.flavor = replayed->flavor;
        pending.continuation = replayed->continuation;
        pending.resume = replayed->resume;
        pending.reject = replayed->reject;
        pending.abort = abort;
        pending.command = saved.command;
        pending.yieldIndex = saved.yieldIndex;
        pending.wait = {.kind = saved.waitKind,
                        .handle = saved.waitKind == "video"
                                      ? replayed->wait.handle
                                      : saved.handle,
                        .remainingSeconds = saved.remainingSeconds};
        pending.journal = saved.journal;
        candidate.push_back(std::move(pending));
    }
    for (auto& pending : m_impl->pendingCommands) {
        if (pending.cancelRequested) {
            const auto reason = *pending.cancelRequested;
            m_impl->retiredCommands.emplace_back(std::move(pending), reason);
        } else {
            m_impl->FreeContinuation(pending);
        }
    }
    m_impl->pendingCommands = std::move(candidate);
    return Status::Ok();
}

Status JavaScriptHost::RestorePendingActions(const PendingActionsState& state) {
    if (m_impl->isExtensionRealm)
        return RestorePendingActionsInCurrentRealm(state);

    PendingActionsState local;
    std::unordered_map<JavaScriptHost*, PendingActionsState> grouped;
    for (const auto& saved : state) {
        if (saved.sourceId.empty()) {
            local.push_back(saved);
            continue;
        }
        const auto realm = std::ranges::find_if(
            m_impl->extensionRealms, [&](const auto& candidate) {
                return candidate->m_impl->extensionId == saved.sourceId;
            });
        if (realm == m_impl->extensionRealms.end())
            return Status::Fail(ScriptDiagnostic(
                "PXJS7514", "Saved JavaScript Action realm is unavailable",
                saved.sourceId));
        grouped[realm->get()].push_back(saved);
    }
    Status status = RestorePendingActionsInCurrentRealm(local);
    if (!status) return status;
    for (const auto& realm : m_impl->extensionRealms) {
        status = realm->RestorePendingActionsInCurrentRealm(grouped[realm.get()]);
        if (!status) return status;
    }
    return Status::Ok();
}

Status JavaScriptHost::RestorePendingActionsInCurrentRealm(
    const PendingActionsState& state) {
    Impl::EntryScope entry(*m_impl);
    std::vector<Impl::PendingActionContinuation> candidate;
    candidate.reserve(state.size());

    const auto fail = [this, &candidate](std::string code, std::string message,
                             std::string details) {
        for (auto& pending : candidate)
            m_impl->FreeContinuation(pending);
        candidate.clear();
        return Status::Fail(ScriptDiagnostic(
            std::move(code), std::move(message), std::move(details)));
    };

    std::unordered_set<std::uint64_t> ids;
    for (const auto& saved : state) {
        const bool validTimer = saved.waitKind != "timer" ||
                                (std::isfinite(saved.remainingSeconds) &&
                                 saved.remainingSeconds >= 0.0f);
        if (saved.id == 0 || !ids.insert(saved.id).second ||
            saved.yieldIndex == 0 || !validTimer ||
            (saved.waitKind != "timer" && saved.waitKind != "animation" &&
             saved.waitKind != "screen-effect" && saved.waitKind != "video" &&
             saved.waitKind != "audio")) {
            return fail("PXJS7510", "Saved JavaScript Action checkpoint is invalid",
                        saved.invocation.action);
        }
        const auto callback = m_impl->actions.find(saved.invocation.action);
        if (callback == m_impl->actions.end()) {
            return fail("PXJS7511", "Saved JavaScript Action is no longer registered",
                        saved.invocation.action);
        }

        auto [signal, abort] = m_impl->CreateCancellation();
        auto [arguments, actionContext] =
            m_impl->ActionArguments(saved.invocation, signal);
        JS_FreeValue(m_impl->context, signal);
        JSValue parameters[] = {arguments, actionContext};
        auto replayed = m_impl->ReplayToBoundary(
            callback->second, 2, parameters, saved.yieldIndex,
            "restore-action:" + saved.invocation.action, saved.journal);
        JS_FreeValue(m_impl->context, arguments);
        JS_FreeValue(m_impl->context, actionContext);
        if (!replayed) {
            JS_FreeValue(m_impl->context, abort);
            return fail("PXJS7512", "JavaScript Action checkpoint replay failed",
                        saved.invocation.action);
        }
        if (replayed->wait.kind != saved.waitKind) {
            JS_FreeValue(m_impl->context, replayed->continuation);
            JS_FreeValue(m_impl->context, replayed->resume);
            JS_FreeValue(m_impl->context, replayed->reject);
            JS_FreeValue(m_impl->context, abort);
            return fail("PXJS7513", "JavaScript Action await structure changed",
                        saved.invocation.action);
        }

        Impl::PendingActionContinuation pending;
        pending.flavor = replayed->flavor;
        pending.continuation = replayed->continuation;
        pending.resume = replayed->resume;
        pending.reject = replayed->reject;
        pending.abort = abort;
        pending.id = saved.id;
        pending.invocation = saved.invocation;
        pending.yieldIndex = saved.yieldIndex;
        pending.wait = {.kind = saved.waitKind,
                        .handle = saved.waitKind == "video"
                                      ? replayed->wait.handle
                                      : saved.handle,
                        .remainingSeconds = saved.remainingSeconds};
        pending.journal = saved.journal;
        candidate.push_back(std::move(pending));
    }
    for (auto& pending : m_impl->pendingActions) {
        if (pending.cancelRequested) {
            const auto reason = *pending.cancelRequested;
            m_impl->retiredActions.emplace_back(std::move(pending), reason);
        } else {
            m_impl->FreeContinuation(pending);
        }
    }
    m_impl->pendingActions = std::move(candidate);
    m_impl->actionTerminalStates.clear();
    for (const auto& pending : m_impl->pendingActions)
        m_impl->nextActionHandle =
            std::max(m_impl->nextActionHandle, pending.id + 1);
    return Status::Ok();
}

void JavaScriptHost::CancelPending(const CancellationReason reason) {
    for (const auto& realm : m_impl->extensionRealms) realm->CancelPending(reason);
    for (auto& pending : m_impl->pendingCommands)
        if (!pending.cancelRequested) pending.cancelRequested = reason;
    for (auto& pending : m_impl->pendingActions)
        if (!pending.cancelRequested) pending.cancelRequested = reason;
    m_impl->actionTerminalStates.clear();
    m_impl->debug = {};
    JS_FreeValue(m_impl->context, m_impl->debugLocals);
    m_impl->debugLocals = JS_UNDEFINED;
    m_impl->debugPauseRequested = false;
    m_impl->debugStepRequested = false;
    m_impl->cancellationsQueued = true;
    FlushCancellations();
}

bool JavaScriptHost::CancelPendingCommands(const CancellationReason reason) {
    bool cancelled = false;
    for (const auto& realm : m_impl->extensionRealms)
        cancelled = realm->CancelPendingCommands(reason) || cancelled;
    for (auto& pending : m_impl->pendingCommands) {
        if (pending.cancelRequested) continue;
        pending.cancelRequested = reason;
        cancelled = true;
    }
    if (cancelled) {
        m_impl->cancellationsQueued = true;
        FlushCancellations();
    }
    return cancelled;
}

// Ends every handler whose cancellation was requested: Story commands
// first, then Actions, each in the order they started. Deferred while this
// realm is running JavaScript, so the outermost host call does it last.
void JavaScriptHost::FlushCancellations() {
    if (!m_impl->Ready() || m_impl->entryDepth > 0 || !m_impl->cancellationsQueued)
        return;
    // A cancelled handler's finally may cancel another (bounded rounds).
    for (int round = 0; round < 64 && m_impl->cancellationsQueued; ++round) {
        m_impl->cancellationsQueued = false;
        auto commands = std::move(m_impl->retiredCommands);
        m_impl->retiredCommands.clear();
        auto actions = std::move(m_impl->retiredActions);
        m_impl->retiredActions.clear();
        for (auto iterator = m_impl->pendingCommands.begin();
             iterator != m_impl->pendingCommands.end();) {
            if (!iterator->cancelRequested) {
                ++iterator;
                continue;
            }
            const auto reason = *iterator->cancelRequested;
            commands.emplace_back(std::move(*iterator), reason);
            iterator = m_impl->pendingCommands.erase(iterator);
        }
        for (auto iterator = m_impl->pendingActions.begin();
             iterator != m_impl->pendingActions.end();) {
            if (!iterator->cancelRequested) {
                ++iterator;
                continue;
            }
            const auto reason = *iterator->cancelRequested;
            actions.emplace_back(std::move(*iterator), reason);
            iterator = m_impl->pendingActions.erase(iterator);
        }
        for (auto& [pending, reason] : commands) {
            const auto source = "command:" + pending.command.type;
            m_impl->CancelContinuation(pending, reason, source,
                                       "Story command '" + pending.command.type + "'",
                                       &pending.command);
        }
        for (auto& [pending, reason] : actions) {
            const auto source = "action:" + pending.invocation.action;
            m_impl->CancelContinuation(pending, reason, source,
                                       "Action '" + pending.invocation.action + "'");
        }
    }
    if (m_impl->cancellationsQueued) {
        // Handlers that keep cancelling each other are dropped silently.
        for (auto& pending : m_impl->pendingCommands)
            if (pending.cancelRequested) m_impl->FreeContinuation(pending);
        std::erase_if(m_impl->pendingCommands,
                      [](const auto& pending) { return pending.cancelRequested.has_value(); });
        for (auto& pending : m_impl->pendingActions)
            if (pending.cancelRequested) m_impl->FreeContinuation(pending);
        std::erase_if(m_impl->pendingActions,
                      [](const auto& pending) { return pending.cancelRequested.has_value(); });
        for (auto& [pending, _] : m_impl->retiredCommands) m_impl->FreeContinuation(pending);
        for (auto& [pending, _] : m_impl->retiredActions) m_impl->FreeContinuation(pending);
        m_impl->retiredCommands.clear();
        m_impl->retiredActions.clear();
        m_impl->cancellationsQueued = false;
        m_impl->Error("cancellation", "cancelled handlers kept cancelling each other; the rest were dropped");
    }
}

}  // namespace px::script
