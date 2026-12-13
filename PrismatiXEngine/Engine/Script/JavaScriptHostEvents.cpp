#include "Engine/Script/JavaScriptHostInternal.h"

// Events, and invoking registered commands and Actions.

namespace px::script {

namespace {

class JavaScriptActionProvider final : public ui::IActionProvider {
public:
    explicit JavaScriptActionProvider(ScriptHost& host) : m_host(host) {}
    [[nodiscard]] std::string_view ProviderId() const override { return "script"; }
    [[nodiscard]] ui::ActionOrigin Origin() const override {
        return ui::ActionOrigin::ScriptExtension;
    }
    [[nodiscard]] bool CanInvoke(const std::string_view action) const override {
        return m_host.HasAction(action);
    }
    Status Invoke(const ui::ActionInvocation& invocation) override {
        return m_host.InvokeAction(invocation);
    }
    ui::ProviderActionStart Start(const ui::ActionInvocation& invocation) override {
        return m_host.StartAction(invocation);
    }
    [[nodiscard]] ui::ActionExecutionState Poll(
        const std::uint64_t handle) const override {
        return m_host.ActionState(handle);
    }
    void Cancel(const std::uint64_t handle) override {
        m_host.CancelAction(handle);
    }
    void CancelWithReason(const std::uint64_t handle,
                          const ui::ActionCancelReason reason) override {
        m_host.CancelAction(
            handle, reason == ui::ActionCancelReason::Restart
                        ? CancellationReason::Restart
                    : reason == ui::ActionCancelReason::Closed
                        ? CancellationReason::Closed
                        : CancellationReason::Cancelled);
    }

private:
    ScriptHost& m_host;
};

}  // namespace

JSValue ScriptHost::Impl::On(JSContext* context, JSValueConst,
                                 const int count, JSValueConst* values) {
    auto* self = From(context);
    if (self->insidePersistentCallback)
        return JS_ThrowTypeError(
            context, "registrations are forbidden inside a persistent callback");
    if (!self->HasCapability("runtime"))
        return self->PermissionDenied("runtime", "Engine.On");
    if (count != 2 || !JS_IsString(values[0]) ||
        !JS_IsFunction(context, values[1]))
        return JS_ThrowTypeError(context, "Engine.On requires an event and function");
    const auto event = self->String(values[0]);
    if (!event || event->empty()) return JS_ThrowTypeError(context, "event id is empty");
    const std::uint64_t id = self->nextListenerId++;
    self->events[*event].push_back({id, JS_DupValue(context, values[1])});
    self->listenerEvents.emplace(id, *event);
    return JS_NewInt64(context, static_cast<std::int64_t>(id));
}

JSValue ScriptHost::Impl::Off(JSContext* context, JSValueConst,
                                  const int count, JSValueConst* values) {
    auto* self = From(context);
    if (!self->HasCapability("runtime"))
        return self->PermissionDenied("runtime", "Engine.off");
    std::int64_t id = 0;
    if (count < 1 || !JS_IsNumber(values[0]) ||
        JS_ToInt64(context, &id, values[0]) != 0)
        return JS_ThrowTypeError(
            context, "Engine.off requires the listener id Engine.on returned");
    return JS_NewBool(context, id > 0 && self->RemoveListener(
                                             static_cast<std::uint64_t>(id)));
}

JSValue ScriptHost::Impl::ListenerCountOf(JSContext* context, JSValueConst,
                                              const int count,
                                              JSValueConst* values) {
    auto* self = From(context);
    if (!self->HasCapability("runtime"))
        return self->PermissionDenied("runtime", "Engine.listenerCount");
    std::string event;
    if (count >= 1 && !JS_IsUndefined(values[0]) &&
        !self->StringArgument(count, values, 0, event))
        return JS_ThrowTypeError(
            context, "Engine.listenerCount takes an optional event id");
    return JS_NewInt64(context,
                       static_cast<std::int64_t>(self->CountListeners(event)));
}

bool ScriptHost::Impl::RemoveListener(const std::uint64_t id) {
    const auto owner = listenerEvents.find(id);
    if (owner == listenerEvents.end()) return false;
    const auto list = events.find(owner->second);
    if (list != events.end()) {
        const auto listener = std::ranges::find(
            list->second, id, &EventListener::id);
        if (listener != list->second.end()) {
            JS_FreeValue(context, listener->callback);
            list->second.erase(listener);
        }
        if (list->second.empty()) events.erase(list);
    }
    listenerEvents.erase(owner);
    return true;
}

std::size_t ScriptHost::Impl::CountListeners(
    const std::string_view event) const {
    if (!event.empty()) {
        const auto found = events.find(std::string(event));
        return found == events.end() ? 0 : found->second.size();
    }
    return listenerEvents.size();
}

JSValue ScriptHost::Impl::EmitEvent(JSContext* context, JSValueConst,
                                        const int count, JSValueConst* values) {
    auto* self = From(context);
    if (self->insideStateProviderCallback)
        return JS_ThrowTypeError(
            context,
            "event emission is forbidden inside a state provider callback");
    if (!self->HasCapability("runtime"))
        return self->PermissionDenied("runtime", "Engine.Emit");
    if (count < 1 || !JS_IsString(values[0]))
        return JS_ThrowTypeError(context, "Engine.Emit requires an event id");
    const auto event = self->String(values[0]);
    if (!event || event->empty()) return JS_ThrowTypeError(context, "event id is empty");
    EventPayload payload;
    if (count >= 2 && !JS_IsUndefined(values[1])) {
        const auto converted = self->FromJavaScript(values[1]);
        if (!converted || !IsJsonValue(*converted))
            return JS_ThrowTypeError(
                context, "Engine.Emit payload must be a recursive JSON value");
        payload = converted->Clone();
    }
    const Status status =
        (self->eventRoot ? self->eventRoot : &self->host)->Emit(*event, payload);
    if (status) return self->SettledPromise(false, JS_UNDEFINED);
    JSValue error = JS_NewError(context);
    JS_SetPropertyStr(context, error, "name",
                      JS_NewString(context, "EventDispatchError"));
    JS_SetPropertyStr(context, error, "code",
                      JS_NewString(context, "PXJS7201"));
    const auto details = status.Diagnostics().empty()
                             ? std::string("event dispatch failed")
                             : diag::Describe(status.Diagnostics().front());
    JS_SetPropertyStr(context, error, "message",
                      JS_NewString(context, details.c_str()));
    JSValue promise = self->SettledPromise(true, error);
    JS_FreeValue(context, error);
    return promise;
}

JSValue ScriptHost::Impl::CommandArguments(const vn::Command& command) {
    JSValue arguments = JS_NewObject(context);
    // "$result" and its type: where the Story keeps what the handler
    // returns (`-> name`), not an argument of the handler.
    for (const auto& argument : command.args)
        if (!argument.key.starts_with('$'))
            JS_SetPropertyStr(context, arguments, argument.key.c_str(),
                              JS_NewString(context, argument.value.c_str()));
    for (const auto& [name, value] : command.typedArgs)
        if (!name.starts_with('$'))
            JS_SetPropertyStr(context, arguments, name.c_str(),
                              ToJavaScript(value));
    return arguments;
}

JSValue ScriptHost::Impl::CommandContext(JSValueConst signal) {
    JSValue commandContext = JS_NewObject(context);
    JS_SetPropertyStr(context, commandContext, "abortSignal",
                      JS_DupValue(context, signal));
    return commandContext;
}

std::pair<JSValue, JSValue> ScriptHost::Impl::ActionArguments(
    const ui::ActionInvocation& invocation, JSValueConst signal) {
    JSValue arguments = JS_NewObject(context);
    for (const auto& [name, value] : invocation.arguments)
        JS_SetPropertyStr(context, arguments, name.c_str(),
                          ToJavaScript(value));
    JSValue actionContext = JS_NewObject(context);
    JS_SetPropertyStr(context, actionContext, "scene",
                      JS_NewString(context,
                                   invocation.context.sourceScene.c_str()));
    JS_SetPropertyStr(context, actionContext, "node",
                      JS_NewString(context,
                          invocation.context.sourceNode.ToString().c_str()));
    JS_SetPropertyStr(context, actionContext, "signal",
                      JS_NewString(context,
                                   invocation.context.signal.c_str()));
    JS_SetPropertyStr(context, actionContext, "route",
                      JS_NewString(context,
                                   invocation.context.currentRoute.c_str()));
    JS_SetPropertyStr(context, actionContext, "preview",
                      JS_NewBool(context, invocation.context.preview));
    JS_SetPropertyStr(context, actionContext, "abortSignal",
                      JS_DupValue(context, signal));
    return {arguments, actionContext};
}

Status ScriptHost::DispatchEventInCurrentRealm(
    const std::string& event, const EventPayload& payloadValue) {
    if (!m_impl->Ready())
        return Status::Fail(ScriptDiagnostic(
            "PXJS7200", "JavaScript event realm is unavailable", event));
    const auto found = m_impl->events.find(event);
    if (found == m_impl->events.end()) return Status::Ok();
    Impl::EntryScope entry(*m_impl);
    // Listeners added while this event is delivered wait for the next one;
    // listeners removed meanwhile (Engine.off) are skipped.
    std::vector<Impl::EventListener> snapshot;
    snapshot.reserve(found->second.size());
    for (const auto& listener : found->second)
        snapshot.push_back({listener.id, JS_DupValue(m_impl->context, listener.callback)});
    JSValue payload = m_impl->ToJavaScript(payloadValue);
    Status status = Status::Ok();
    for (const auto& listener : snapshot) {
        if (!m_impl->listenerEvents.contains(listener.id)) continue;
        m_impl->BeginExecution();
        JSValue result = JS_Call(m_impl->context, listener.callback, JS_UNDEFINED, 1, &payload);
        m_impl->EndExecution();
        if (JS_IsException(result)) {
            const auto details = m_impl->Exception();
            m_impl->Error("event:" + event, details);
            JS_FreeValue(m_impl->context, result);
            status = Status::Fail(ScriptDiagnostic(
                "PXJS7202", "JavaScript event handler failed", details,
                m_impl->extensionId));
            break;
        }
        if (JS_IsPromise(result)) {
            if (!m_impl->DrainJobs())
                m_impl->Error("event:" + event, m_impl->Exception());
            const auto promiseState = JS_PromiseState(m_impl->context, result);
            if (promiseState != JS_PROMISE_FULFILLED) {
                const auto details = promiseState == JS_PROMISE_REJECTED
                                         ? m_impl->PromiseFailure(result)
                                         : std::string(
                                               "event Promise exceeded the pending-job budget or awaited a non-event operation");
                m_impl->Error("event:" + event, details);
                JS_FreeValue(m_impl->context, result);
                status = Status::Fail(ScriptDiagnostic(
                    "PXJS7203", "JavaScript event Promise failed", details,
                    m_impl->extensionId));
                break;
            }
        }
        JS_FreeValue(m_impl->context, result);
    }
    JS_FreeValue(m_impl->context, payload);
    for (auto& listener : snapshot) JS_FreeValue(m_impl->context, listener.callback);
    return status;
}

Status ScriptHost::Emit(const std::string& event,
                            const EventPayload& payload) {
    if (m_impl->eventRoot && m_impl->eventRoot != this)
        return m_impl->eventRoot->Emit(event, payload);
    if (event.empty())
        return Status::Fail(ScriptDiagnostic(
            "PXJS7204", "Event id cannot be empty"));
    // A load, rollback or new game replaced the backlog: "dialogue.line"
    // starts again from it rather than delivering its lines as new.
    if (event == "state.restored") m_impl->dialogueLinesPrimed = false;
    if (!IsJsonValue(payload))
        return Status::Fail(ScriptDiagnostic(
            "PXJS7205", "Event payload is not a recursive JSON value", event));

    constexpr std::uint32_t kMaxEventDepth = 32;
    constexpr std::size_t kEventDispatchBudget = 256;
    const std::uint32_t depth =
        m_impl->dispatchingEvents ? m_impl->currentEventDepth + 1 : 0;
    if (depth > kMaxEventDepth)
        return Status::Fail(ScriptDiagnostic(
            "PXJS7206", "Event recursion depth exceeded", event));
    m_impl->eventQueue.push_back(
        {.name = event, .payload = payload.Clone(), .depth = depth});
    if (m_impl->dispatchingEvents) return Status::Ok();

    m_impl->dispatchingEvents = true;
    Status status;
    const auto merge = [&](const Status& next) {
        for (const auto& diagnostic : next.Diagnostics()) status.Add(diagnostic);
    };
    std::size_t dispatched = 0;
    while (!m_impl->eventQueue.empty() && dispatched++ < kEventDispatchBudget) {
        auto current = std::move(m_impl->eventQueue.front());
        m_impl->eventQueue.pop_front();
        m_impl->currentEventDepth = current.depth;
        merge(DispatchEventInCurrentRealm(current.name, current.payload));
        if (!status) break;
        for (const auto& realm : m_impl->extensionRealms) {
            merge(realm->DispatchEventInCurrentRealm(
                current.name, current.payload));
            if (!status) break;
        }
        if (!status) break;
    }
    if (status && !m_impl->eventQueue.empty())
        status.Add(ScriptDiagnostic(
            "PXJS7207", "Event dispatch budget exceeded",
            m_impl->eventQueue.front().name));
    if (!status) m_impl->eventQueue.clear();
    m_impl->currentEventDepth = 0;
    m_impl->dispatchingEvents = false;
    return status;
}

bool ScriptHost::InvokeCommand(const vn::Command& command) {
    const auto found = m_impl->commands.find(command.type);
    if (found == m_impl->commands.end()) {
        for (const auto& realm : m_impl->extensionRealms)
            if (realm->m_impl->commands.contains(command.type))
                return realm->InvokeCommand(command);
        return false;
    }
    Impl::EntryScope entry(*m_impl);
    auto [signal, abort] = m_impl->CreateCancellation();
    JSValue parameters[] = {m_impl->CommandArguments(command),
                            m_impl->CommandContext(signal)};
    JS_FreeValue(m_impl->context, signal);
    EngineOperationJournal journal;
    std::optional<Impl::FlowRequest> flow;
    // What the handler ended with, for the command's `-> name`, once its
    // scopes have closed (the Story may move then).
    std::optional<JSValue> finished;
    {
        Impl::JournalScope journalScope(*m_impl, journal);
        Impl::CommandScope commandScope(*m_impl, &command, &flow);
        m_impl->BeginPromiseCapture();
        m_impl->BeginExecution();
        JSValue result = JS_Call(m_impl->context, found->second, JS_UNDEFINED, 2, parameters);
        m_impl->EndExecution();
        JS_FreeValue(m_impl->context, parameters[0]);
        JS_FreeValue(m_impl->context, parameters[1]);
        if (JS_IsException(result)) {
            m_impl->EndPromiseCapture();
            m_impl->DiscardCreatedPromiseWait();
            m_impl->Error("command:" + command.type, m_impl->Exception());
            JS_FreeValue(m_impl->context, result);
            JS_FreeValue(m_impl->context, abort);
            return true;
        }
        if (m_impl->IsGenerator(result)) {
            m_impl->EndPromiseCapture();
            m_impl->DiscardCreatedPromiseWait();
            Impl::WaitToken wait;
            JSValue returned = JS_UNDEFINED;
            const auto step = m_impl->StepGenerator(
                result, wait, "command:" + command.type, std::nullopt, &returned);
            if (step == Impl::StepResult::Yielded) {
                Impl::PendingCommandContinuation pending;
                pending.continuation = result;
                pending.abort = abort;
                pending.command = command;
                pending.yieldIndex = 1;
                pending.wait = std::move(wait);
                pending.journal = std::move(journal);
                pending.flow = std::move(flow);
                m_impl->pendingCommands.push_back(std::move(pending));
                return true;
            }
            JS_FreeValue(m_impl->context, result);
            JS_FreeValue(m_impl->context, abort);
            if (step != Impl::StepResult::Finished) {
                JS_FreeValue(m_impl->context, returned);
                return true;
            }
            finished = returned;
        } else if (JS_IsPromise(result)) {
            JSValue resume = JS_UNDEFINED;
            JSValue reject = JS_UNDEFINED;
            Impl::WaitToken wait;
            const auto step = m_impl->ObservePromise(
                result, resume, reject, wait, "command:" + command.type);
            if (step == Impl::StepResult::Yielded) {
                Impl::PendingCommandContinuation pending;
                pending.flavor = Impl::ContinuationFlavor::Promise;
                pending.continuation = result;
                pending.resume = resume;
                pending.reject = reject;
                pending.abort = abort;
                pending.command = command;
                pending.yieldIndex = 1;
                pending.wait = std::move(wait);
                pending.journal = std::move(journal);
                pending.flow = std::move(flow);
                m_impl->pendingCommands.push_back(std::move(pending));
                return true;
            }
            JS_FreeValue(m_impl->context, resume);
            JS_FreeValue(m_impl->context, reject);
            if (step == Impl::StepResult::Finished)
                finished = JS_PromiseResult(m_impl->context, result);
            JS_FreeValue(m_impl->context, result);
            JS_FreeValue(m_impl->context, abort);
            if (!finished) return true;
        } else {
            const bool orphanedWait = m_impl->createdPromiseWait.has_value();
            m_impl->EndPromiseCapture();
            m_impl->DiscardCreatedPromiseWait();
            JS_FreeValue(m_impl->context, abort);
            if (orphanedWait) {
                m_impl->Error("command:" + command.type,
                              "command created an engine wait without returning an async Promise");
                JS_FreeValue(m_impl->context, result);
                return true;
            }
            finished = result;
        }
    }
    m_impl->FinishCommand(command, *finished, flow);
    JS_FreeValue(m_impl->context, *finished);
    return true;
}

std::shared_ptr<ui::IActionProvider> ScriptHost::CreateActionProvider() {
    return std::make_shared<JavaScriptActionProvider>(*this);
}

bool ScriptHost::HasAction(const std::string_view action) const {
    if (m_impl->actions.contains(std::string(action))) return true;
    return std::ranges::any_of(m_impl->extensionRealms, [&](const auto& realm) {
        return realm->HasAction(action);
    });
}

Status ScriptHost::InvokeAction(const ui::ActionInvocation& invocation) {
    return StartAction(invocation).status;
}

ui::ProviderActionStart ScriptHost::StartAction(
    const ui::ActionInvocation& invocation) {
    const auto found = m_impl->actions.find(invocation.action);
    if (found == m_impl->actions.end()) {
        for (const auto& realm : m_impl->extensionRealms)
            if (realm->HasAction(invocation.action))
                return realm->StartAction(invocation);
        return {.status = Status::Fail(ScriptDiagnostic(
                    "PXJS7420", "JavaScript action callback is missing",
                    invocation.action))};
    }
    Impl::EntryScope entry(*m_impl);
    auto [signal, abort] = m_impl->CreateCancellation();
    auto [arguments, actionContext] = m_impl->ActionArguments(invocation, signal);
    JS_FreeValue(m_impl->context, signal);
    JSValue parameters[] = {arguments, actionContext};
    EngineOperationJournal journal;
    Impl::JournalScope journalScope(*m_impl, journal);
    m_impl->BeginPromiseCapture();
    m_impl->BeginExecution();
    JSValue result = JS_Call(m_impl->context, found->second, JS_UNDEFINED, 2, parameters);
    m_impl->EndExecution();
    JS_FreeValue(m_impl->context, arguments);
    JS_FreeValue(m_impl->context, actionContext);
    if (JS_IsException(result)) {
        m_impl->EndPromiseCapture();
        m_impl->DiscardCreatedPromiseWait();
        const auto error = m_impl->Exception();
        m_impl->Error("action:" + invocation.action, error);
        JS_FreeValue(m_impl->context, result);
        JS_FreeValue(m_impl->context, abort);
        return {.status = Status::Fail(ScriptDiagnostic(
                    "PXJS7421", "JavaScript action failed", error))};
    }
    if (m_impl->IsGenerator(result)) {
        m_impl->EndPromiseCapture();
        m_impl->DiscardCreatedPromiseWait();
        Impl::WaitToken wait;
        const auto step = m_impl->StepGenerator(
            result, wait, "action:" + invocation.action);
        if (step == Impl::StepResult::Yielded) {
            const std::uint64_t handle = m_impl->nextActionHandle++;
            Impl::PendingActionContinuation pending;
            pending.continuation = result;
            pending.abort = abort;
            pending.id = handle;
            pending.invocation = invocation;
            pending.yieldIndex = 1;
            pending.wait = std::move(wait);
            pending.journal = std::move(journal);
            m_impl->pendingActions.push_back(std::move(pending));
            return {.status = Status::Ok(), .handle = handle, .pending = true};
        }
        JS_FreeValue(m_impl->context, result);
        JS_FreeValue(m_impl->context, abort);
        if (step == Impl::StepResult::Failed)
            return {.status = Status::Fail(ScriptDiagnostic(
                        "PXJS7422", "JavaScript Action continuation failed",
                        invocation.action))};
        return {.status = Status::Ok()};
    }
    if (JS_IsPromise(result)) {
        JSValue resume = JS_UNDEFINED;
        JSValue reject = JS_UNDEFINED;
        Impl::WaitToken wait;
        const auto step = m_impl->ObservePromise(
            result, resume, reject, wait, "action:" + invocation.action);
        if (step == Impl::StepResult::Yielded) {
            const std::uint64_t handle = m_impl->nextActionHandle++;
            Impl::PendingActionContinuation pending;
            pending.flavor = Impl::ContinuationFlavor::Promise;
            pending.continuation = result;
            pending.resume = resume;
            pending.reject = reject;
            pending.abort = abort;
            pending.id = handle;
            pending.invocation = invocation;
            pending.yieldIndex = 1;
            pending.wait = std::move(wait);
            pending.journal = std::move(journal);
            m_impl->pendingActions.push_back(std::move(pending));
            return {.status = Status::Ok(), .handle = handle, .pending = true};
        }
        JS_FreeValue(m_impl->context, resume);
        JS_FreeValue(m_impl->context, reject);
        JS_FreeValue(m_impl->context, result);
        JS_FreeValue(m_impl->context, abort);
        if (step == Impl::StepResult::Failed)
            return {.status = Status::Fail(ScriptDiagnostic(
                        "PXJS7423", "JavaScript async Action failed",
                        invocation.action))};
        return {.status = Status::Ok()};
    }
    const bool orphanedWait = m_impl->createdPromiseWait.has_value();
    m_impl->EndPromiseCapture();
    m_impl->DiscardCreatedPromiseWait();
    JS_FreeValue(m_impl->context, result);
    JS_FreeValue(m_impl->context, abort);
    if (orphanedWait)
        return {.status = Status::Fail(ScriptDiagnostic(
                    "PXJS7424",
                    "JavaScript Action created an engine wait without returning an async Promise",
                    invocation.action))};
    return {.status = Status::Ok()};
}

ui::ActionExecutionState ScriptHost::ActionState(
    const std::uint64_t handle) const {
    const auto pending = std::ranges::find(m_impl->pendingActions, handle,
                                           &Impl::PendingActionContinuation::id);
    if (pending != m_impl->pendingActions.end())
        return pending->cancelRequested ? ui::ActionExecutionState::Cancelled
                                        : ui::ActionExecutionState::Running;
    if (const auto found = m_impl->actionTerminalStates.find(handle);
        found != m_impl->actionTerminalStates.end())
        return found->second;
    for (const auto& realm : m_impl->extensionRealms) {
        const auto state = realm->ActionState(handle);
        if (state != ui::ActionExecutionState::Unknown) return state;
    }
    return ui::ActionExecutionState::Unknown;
}

void ScriptHost::CancelAction(const std::uint64_t handle,
                                  const CancellationReason reason) {
    const auto found = std::ranges::find(m_impl->pendingActions, handle,
                                         &Impl::PendingActionContinuation::id);
    if (found != m_impl->pendingActions.end()) {
        if (found->cancelRequested) return;
        found->cancelRequested = reason;
        m_impl->actionTerminalStates[handle] = ui::ActionExecutionState::Cancelled;
        m_impl->cancellationsQueued = true;
        FlushCancellations();
        return;
    }
    for (const auto& realm : m_impl->extensionRealms)
        if (realm->ActionState(handle) != ui::ActionExecutionState::Unknown) {
            realm->CancelAction(handle, reason);
            return;
        }
}

std::size_t ScriptHost::ListenerCount(const std::string_view event) const {
    std::size_t count = m_impl->CountListeners(event);
    for (const auto& realm : m_impl->extensionRealms)
        count += realm->ListenerCount(event);
    return count;
}

}  // namespace px::script
