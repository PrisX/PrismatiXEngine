#pragma once

// ScriptHost::Impl and the helpers shared by the translation units that
// implement ScriptHost (ScriptHost*.cpp). Nothing here is part of
// the engine's API; see ScriptHost.h for that.

#include "Engine/Script/ScriptHost.h"

#include "Engine/Diagnostics/Diagnostic.h"
#include "Engine/Core/SemanticVersion.h"
#include "Engine/SDK/ContractVersions.h"
#include "Engine/Animation/Timeline.h"
#include "Engine/Audio/AudioEngine.h"
#include "Engine/Graphics/Renderer2D.h"
#include "Engine/Native/NativePluginHost.h"
#include "Engine/Script/ScriptRawGraphics.h"
#include "Engine/IO/VFS.h"
#include "Engine/Platform/Input.h"
#include "Engine/Platform/PlatformInfo.h"
#include "Engine/Progression/GlobalProfile.h"
#include "Engine/Support/Logger.h"
#include "Engine/UI/Actions/ActionCatalog.h"
#include "Engine/UI/UIRouter.h"
#include "Engine/VN/Commands/CommandRegistry.h"
#include "Engine/VN/Runtime/Dialogue.h"
#include "Engine/VN/Runtime/Stage.h"
#include "Engine/VN/Runtime/VariableStore.h"

#include <nlohmann/json.hpp>
#include <quickjs.h>
#include <random>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cctype>
#include <cmath>
#include <SDL3/SDL_stdinc.h>
#include <deque>
#include <limits>
#include <iterator>
#include <ranges>
#include <set>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace px::script::js_host {

constexpr auto kExecutionBudget = std::chrono::milliseconds(250);

diag::Diagnostic ScriptDiagnostic(std::string code, std::string message,
                                  std::string details = {},
                                  std::string source = {});

std::string NormalizeDebugSource(std::string source);

// EngineRaw (layer 1) and EngineNative (layer 2) methods, by magic number.
enum class RawOp : int {
    Limits, Stats, CreateMesh, UpdateMesh, UploadVertices, UploadIndices,
    DestroyMesh, CreateTexture, UploadTexture, DestroyTexture, CreateTarget,
    UpdateTarget, DestroyTarget, Clear, UploadGeometry, UploadBatch,
};
constexpr std::pair<RawOp, const char*> kRawMethods[] = {
    {RawOp::Limits, "Limits"}, {RawOp::Stats, "Stats"},
    {RawOp::CreateMesh, "CreateMesh"}, {RawOp::UpdateMesh, "UpdateMesh"},
    {RawOp::UploadVertices, "UploadVertices"}, {RawOp::UploadIndices, "UploadIndices"},
    {RawOp::DestroyMesh, "DestroyMesh"}, {RawOp::CreateTexture, "CreateTexture"},
    {RawOp::UploadTexture, "UploadTexture"}, {RawOp::DestroyTexture, "DestroyTexture"},
    {RawOp::CreateTarget, "CreateTarget"}, {RawOp::UpdateTarget, "UpdateTarget"},
    {RawOp::DestroyTarget, "DestroyTarget"}, {RawOp::Clear, "Clear"},
    {RawOp::UploadGeometry, "UploadGeometry"}, {RawOp::UploadBatch, "UploadBatch"},
};

enum class NativeOp : int { Services, Has, Request, TakeMessages };
constexpr std::pair<NativeOp, const char*> kNativeMethods[] = {
    {NativeOp::Services, "Services"}, {NativeOp::Has, "Has"},
    {NativeOp::Request, "Request"}, {NativeOp::TakeMessages, "TakeMessages"},
};

bool IsJsonValue(const Variant& value, const int depth = 0);

// A journaled engine call as the author wrote it, e.g. stage.background("a.png", true).
std::string JournalCallText(std::string_view operation, const VariantArray& arguments);
// Why a load or rollback could not replay a command handler: which call
// differed (call is 1-based; recorded is null when the replay made more calls
// than were recorded, made null when it made fewer) and what the handler must do.
std::string JournalDivergence(std::size_t call, const EngineOperationJournalEntry* recorded,
                              std::string_view operation, const VariantArray* arguments);
// Throws an InternalError with the whole message (JS_ThrowInternalError cuts
// its message at 256 bytes, which cut the divergence's guidance off).
JSValue ThrowInternalError(JSContext* context, const std::string& message);

}  // namespace px::script::js_host

namespace px::script {

// The class body below and every ScriptHost*.cpp use the helpers above
// unqualified, as they did when all of this was one file.
using namespace js_host;

class ScriptHost::Impl {
public:
    Impl(ScriptHost& owner, ScriptServices services);

    ~Impl();

    [[nodiscard]] bool Ready() const { return runtime && context; }
    [[nodiscard]] vn::CommandRegistry& Commands() const {
        return services.commands ? *services.commands : vn::CommandRegistry::Global();
    }

    struct WaitToken {
        std::string kind;
        std::uint64_t handle = 0;
        float remainingSeconds = 0.0f;
        std::string failure;
        // "prompt": the route; "input": the input actions, comma-separated.
        std::string key;
        // "input": the input frame the wait began in; only later presses count.
        std::uint64_t inputFrame = 0;
        // Set when the wait is resolved with a value (ctx.ui.resolve, an
        // input press). The handler resumes with it; the value is also in the
        // handler's journal as "wait.result", so a replay resumes the same way.
        std::optional<Variant> result;
    };

    // ctx.session.jump/call: where the Story goes when the command ends.
    struct FlowRequest {
        bool call = false;
        std::string label;
    };

    enum class ContinuationFlavor { Generator, Promise };

    struct PendingCommandContinuation {
        ContinuationFlavor flavor = ContinuationFlavor::Generator;
        JSValue continuation = JS_UNDEFINED;
        JSValue resume = JS_UNDEFINED;
        // Rejects the engine wait an async handler is suspended on.
        JSValue reject = JS_UNDEFINED;
        // Fires the handler's abort signal (see CreateCancellation).
        JSValue abort = JS_UNDEFINED;
        // Set when cancellation was requested while JavaScript was running;
        // the entry is no longer live and FlushCancellations ends it.
        std::optional<CancellationReason> cancelRequested;
        vn::Command command;
        std::uint32_t yieldIndex = 0;
        WaitToken wait;
        EngineOperationJournal journal;
        std::optional<FlowRequest> flow;
    };

    struct PendingActionContinuation {
        ContinuationFlavor flavor = ContinuationFlavor::Generator;
        JSValue continuation = JS_UNDEFINED;
        JSValue resume = JS_UNDEFINED;
        JSValue reject = JS_UNDEFINED;
        JSValue abort = JS_UNDEFINED;
        std::optional<CancellationReason> cancelRequested;
        std::uint64_t id = 0;
        ui::ActionInvocation invocation;
        std::uint32_t yieldIndex = 0;
        WaitToken wait;
        EngineOperationJournal journal;
    };

    struct PromiseWaitCapability {
        WaitToken wait;
        JSValue resolve = JS_UNDEFINED;
        JSValue reject = JS_UNDEFINED;
    };

    struct EventListener {
        std::uint64_t id = 0;
        JSValue callback = JS_UNDEFINED;
    };

    enum class StepResult { Yielded, Finished, Failed };

    struct StateProvider {
        std::uint32_t version = 0;
        JSValue capture = JS_UNDEFINED;
        JSValue restore = JS_UNDEFINED;
        JSValue migrate = JS_UNDEFINED;
    };

    class JournalScope {
    public:
        JournalScope(Impl& owner, EngineOperationJournal& recording)
            : owner(owner), previousRecording(owner.recordingJournal),
              previousReplay(owner.replayJournal),
              previousCursor(owner.replayJournalCursor),
              previousPersistent(owner.insidePersistentCallback) {
            owner.recordingJournal = &recording;
            owner.replayJournal = nullptr;
            owner.replayJournalCursor = 0;
            owner.insidePersistentCallback = true;
        }
        JournalScope(Impl& owner, const EngineOperationJournal& replay)
            : owner(owner), previousRecording(owner.recordingJournal),
              previousReplay(owner.replayJournal),
              previousCursor(owner.replayJournalCursor),
              previousPersistent(owner.insidePersistentCallback) {
            owner.recordingJournal = nullptr;
            owner.replayJournal = &replay;
            owner.replayJournalCursor = 0;
            owner.insidePersistentCallback = true;
        }
        ~JournalScope() {
            owner.recordingJournal = previousRecording;
            owner.replayJournal = previousReplay;
            owner.replayJournalCursor = previousCursor;
            owner.insidePersistentCallback = previousPersistent;
        }

    private:
        Impl& owner;
        EngineOperationJournal* previousRecording = nullptr;
        const EngineOperationJournal* previousReplay = nullptr;
        std::size_t previousCursor = 0;
        bool previousPersistent = false;
    };

    class CommandScope {
    public:
        CommandScope(Impl& owner, const vn::Command* command,
                     std::optional<FlowRequest>* flow = nullptr)
            : owner(owner), previous(owner.activeCommand),
              previousFlow(owner.activeFlow) {
            owner.activeCommand = command;
            owner.activeFlow = flow;
        }
        ~CommandScope() {
            owner.activeCommand = previous;
            owner.activeFlow = previousFlow;
        }
    private:
        Impl& owner;
        const vn::Command* previous;
        std::optional<FlowRequest>* previousFlow;
    };

    class StateCallbackScope {
    public:
        explicit StateCallbackScope(Impl& owner)
            : owner(owner), previous(owner.insideStateProviderCallback),
              previousPersistent(owner.insidePersistentCallback) {
            owner.insideStateProviderCallback = true;
            owner.insidePersistentCallback = true;
        }
        ~StateCallbackScope() {
            owner.insideStateProviderCallback = previous;
            owner.insidePersistentCallback = previousPersistent;
        }

    private:
        Impl& owner;
        bool previous = false;
        bool previousPersistent = false;
    };

    template <typename Pending>
    void FreeContinuation(Pending& pending) {
        JS_FreeValue(context, pending.continuation);
        JS_FreeValue(context, pending.resume);
        JS_FreeValue(context, pending.reject);
        JS_FreeValue(context, pending.abort);
        pending.continuation = JS_UNDEFINED;
        pending.resume = JS_UNDEFINED;
        pending.reject = JS_UNDEFINED;
        pending.abort = JS_UNDEFINED;
    }

    void DiscardCreatedPromiseWait() {
        if (!createdPromiseWait) return;
        JS_FreeValue(context, createdPromiseWait->resolve);
        JS_FreeValue(context, createdPromiseWait->reject);
        createdPromiseWait.reset();
    }

    // Counts the host calls of this realm that are running JavaScript.
    // Cancellation requested inside one is deferred until the outermost
    // returns (the handler being cancelled may be the one on the stack, and
    // the pending lists may be under iteration).
    class EntryScope {
    public:
        explicit EntryScope(Impl& owner) : owner(owner) { ++owner.entryDepth; }
        ~EntryScope() {
            if (--owner.entryDepth == 0 && owner.cancellationsQueued)
                owner.host.FlushCancellations();
        }
        EntryScope(const EntryScope&) = delete;
        EntryScope& operator=(const EntryScope&) = delete;

    private:
        Impl& owner;
    };

    static int Interrupt(JSRuntime*, void* opaque) {
        const auto* self = static_cast<Impl*>(opaque);
        return self && self->executing &&
               std::chrono::steady_clock::now() >= self->deadline;
    }

    static char* NormalizeModule(JSContext* context, const char* baseName,
                                 const char* moduleName, void* opaque);

    static JSModuleDef* LoadModule(JSContext* context, const char* moduleName,
                                   void* opaque);

    void BeginExecution() {
        executing = true;
        deadline = std::chrono::steady_clock::now() + kExecutionBudget;
    }

    void EndExecution() { executing = false; }

    [[nodiscard]] std::optional<std::string> String(JSValueConst value) const;

    [[nodiscard]] std::string Exception();

    void Console(const ConsoleLevel level, std::string message,
                 std::string source = {}, const int line = 0) const;

    [[nodiscard]] std::pair<std::string, int> CurrentLocation();

    void Error(const std::string& source, std::string message) const {
        Console(ConsoleLevel::Error, message, source);
        diag::Emit(ScriptDiagnostic("PXJS7001", "JavaScript execution failed",
                                    std::move(message), source));
    }

    static Impl* From(JSContext* context) {
        return static_cast<Impl*>(JS_GetContextOpaque(context));
    }

    // A ctx.net.fetch wait: sends its request (wait.key) the first time,
    // then resolves with the answer, {status, ok, text, contentType, error}.
    // A failure to reach the server is an answer too (ok false, error), so
    // it is journaled and replayed like any other.
    bool PollNet(WaitToken& wait, EngineOperationJournal& journal);

    [[nodiscard]] bool HasCapability(const std::string_view capability) const {
        return !isExtensionRealm || capabilities.contains(std::string(capability));
    }

    JSValue PermissionDenied(const std::string_view capability,
                             const std::string_view operation) const;

    JSValue SettledPromise(const bool rejected, JSValueConst value);

    static JSValue Log(JSContext* context, JSValueConst, const int count,
                       JSValueConst* values);

    static JSValue Warn(JSContext* context, JSValueConst, const int count,
                        JSValueConst* values);

    static JSValue ErrorLog(JSContext* context, JSValueConst, const int count,
                            JSValueConst* values);

    static JSValue RegisterCommand(JSContext* context, JSValueConst, const int count,
                                   JSValueConst* values);

    static JSValue RegisterAction(JSContext* context, JSValueConst, const int count,
                                  JSValueConst* values);

    static JSValue FilterLines(JSContext* context, JSValueConst, const int count,
                               JSValueConst* values);

    // This realm's line filter applied to `text` (unchanged without one).
    [[nodiscard]] std::string ApplyLineFilter(std::string text, const vn::LineFilterInput& line);

    static JSValue RegisterStateProvider(JSContext* context, JSValueConst,
                                         const int count,
                                         JSValueConst* values);

    static JSValue On(JSContext* context, JSValueConst, const int count,
                      JSValueConst* values);

    // Engine.off(listener): removes the listener Engine.on returned. True
    // when it was registered; removing twice is harmless.
    static JSValue Off(JSContext* context, JSValueConst, const int count,
                       JSValueConst* values);

    // Engine.listenerCount(event?): live native listeners in this realm.
    static JSValue ListenerCountOf(JSContext* context, JSValueConst,
                                   const int count, JSValueConst* values);

    bool RemoveListener(const std::uint64_t id);

    [[nodiscard]] std::size_t CountListeners(const std::string_view event) const;

    static JSValue EmitEvent(JSContext* context, JSValueConst, const int count,
                             JSValueConst* values);

    [[nodiscard]] bool StringArgument(const int count, JSValueConst* values,
                                      const int index, std::string& result) const;

    [[nodiscard]] bool NumberArgument(const int count, JSValueConst* values,
                                      const int index, double& result) const;

    [[nodiscard]] bool IntegerArgument(const int count, JSValueConst* values,
                                       const int index, std::int64_t& result) const {
        return index < count && JS_IsNumber(values[index]) &&
               JS_ToInt64(context, &result, values[index]) == 0;
    }

    [[nodiscard]] bool BoolArgument(const int count, JSValueConst* values,
                                    const int index, bool& result) const;

    [[nodiscard]] std::optional<Variant> FromJavaScript(
        JSValueConst value, const int depth = 0) const;

    [[nodiscard]] std::optional<double> NumberProperty(JSValueConst object,
                                                        const char* name) const;

    [[nodiscard]] std::optional<std::string> StringProperty(
        JSValueConst object, const char* name) const;

    JSValue CreatePromiseWait(WaitToken wait);

    [[nodiscard]] std::string DebugValue(JSValueConst value) const;

    [[nodiscard]] bool BreakpointMatches(const std::string& source,
                                         const int line) const;

    [[nodiscard]] bool ShouldPauseAt(const std::string& source, const int line,
                                     std::string& reason);

    void CaptureDebugPoint(const std::string& source, const int line,
                           JSValueConst locals, std::string function,
                           std::string reason);

    JSValue RuntimeOperationLive(const std::string_view operation, const int count,
                                 JSValueConst* values);
    // The areas RuntimeOperationLive hands on (ScriptHost*Api.cpp).
    JSValue StageOperation(const std::string_view operation, const int count,
                           JSValueConst* values);
    JSValue AnimationOperation(const std::string_view operation, const int count,
                               JSValueConst* values);
    JSValue EffectOperation(const std::string_view operation, const int count,
                            JSValueConst* values);
    JSValue AudioOperation(const std::string_view operation, const int count,
                           JSValueConst* values);
    JSValue VideoOperation(const std::string_view operation, const int count,
                           JSValueConst* values);
    JSValue InputOperation(const std::string_view operation, const int count,
                           JSValueConst* values);

    [[nodiscard]] bool JournaledOperation(
        const std::string_view operation) const;

    JSValue RuntimeOperation(const std::string_view operation, const int count,
                             JSValueConst* values);

    static JSValue RuntimeCall(JSContext* context, JSValueConst, const int count,
                               JSValueConst* values);

    // Throws `TypeError` or `RangeError` carrying `code`.
    JSValue ThrowCoded(const bool range, const std::string_view code,
                       const std::string& message) const;

    // The bytes of a typed array of `elementSize`-byte elements (`allowed`
    // typed array kinds only), or nullptr.
    const std::uint8_t* TypedArrayBytes(JSValueConst value,
                                        std::initializer_list<int> allowed,
                                        std::size_t& bytes, int& kind) const;

    // Reads one upload part's arrays into `upload` (vertices: Float32Array,
    // firstVertex: integer, indices: Uint16Array or Uint32Array; undefined
    // leaves a part out). Runs no script code: the values are already read.
    bool RawUploadPart(JSValueConst vertices, JSValueConst firstVertex, JSValueConst indices,
                       ScriptRawGraphics::Upload& upload) const;

    // UploadBatch([{mesh, vertices?, firstVertex?, indices?}, ...]): one upload.
    JSValue UploadBatch(const int count, JSValueConst* values);

    JSValue RawOperation(const RawOp op, const int count, JSValueConst* values);

    static JSValue RawMethod(JSContext* context, JSValueConst, const int count,
                             JSValueConst* values, const int magic) {
        return From(context)->RawOperation(static_cast<RawOp>(magic), count, values);
    }

    [[nodiscard]] bool DeclaresNativeService(const std::string_view service) const {
        return std::ranges::find(nativeServices, service) != nativeServices.end();
    }

    JSValue NativeOperation(const NativeOp op, const int count, JSValueConst* values);

    static JSValue NativeMethod(JSContext* context, JSValueConst, const int count,
                                JSValueConst* values, const int magic) {
        return From(context)->NativeOperation(static_cast<NativeOp>(magic), count, values);
    }

    // Loads the manifest's native library for this platform, if it has one.
    // A library that is missing, unsigned or altered leaves its services
    // unavailable (requests throw PXJS7901); it never stops the game.
    void LoadNative(const nlohmann::json& manifest);

    void BindEngine();

    // The abort signal handed to every command and Action handler
    // (`context.abortSignal`) and the AbortError it is aborted with. Both
    // stay private to the host: the script evaluates to the two factories
    // instead of publishing globals.
    void BindCancellation();

    // A fresh [signal, abort] pair; undefined values when the realm has none.
    [[nodiscard]] std::pair<JSValue, JSValue> CreateCancellation();

    [[nodiscard]] JSValue AbortErrorValue(const CancellationReason reason,
                                          const std::string& label);

    [[nodiscard]] bool IsAbortError(JSValueConst value, JSValueConst expected) const {
        if (JS_IsStrictEqual(context, value, expected)) return true;
        return JS_IsObject(value) && StringProperty(value, "name") == "AbortError";
    }

    // Runs queued Promise jobs within the per-call budget; false when one threw.
    bool DrainJobs();

    [[nodiscard]] std::string ValueText(JSValueConst value) const;

    // Ends a running handler. Its abort signal fires first (onabort, then
    // listeners in the order they were added); then the engine wait it is
    // suspended on rejects with the AbortError (async handlers), or the
    // AbortError is thrown at its `yield` (generators, which get return() if
    // they yield again), so catch/finally blocks run now. Engine waits
    // created while it unwinds throw the same AbortError. Engine operations
    // run live but are not journaled: the continuation is discarded.
    template <typename Pending>
    void CancelContinuation(Pending& pending, const CancellationReason reason,
                            const std::string& source, const std::string& label,
                            const vn::Command* command = nullptr) {
        ++entryDepth;
        EngineOperationJournal scratch;
        JournalScope journalScope(*this, scratch);
        CommandScope commandScope(*this, command);
        if (pending.wait.kind == "debug" || pending.wait.kind == "debug-resume") {
            debug = {};
            JS_FreeValue(context, debugLocals);
            debugLocals = JS_UNDEFINED;
        }
        JSValue error = AbortErrorValue(reason, label);
        if (JS_IsFunction(context, pending.abort)) {
            BeginExecution();
            JSValue failure = JS_Call(context, pending.abort, JS_UNDEFINED, 1, &error);
            EndExecution();
            if (JS_IsException(failure)) Error(source, Exception());
            else if (!JS_IsUndefined(failure))
                Error(source, "abort listener failed: " + ValueText(failure));
            JS_FreeValue(context, failure);
        }
        JSValue previous = cancellationError;
        cancellationError = JS_DupValue(context, error);
        EndPromiseCapture();
        DiscardCreatedPromiseWait();
        if (pending.flavor == ContinuationFlavor::Promise) {
            if (JS_IsFunction(context, pending.reject)) {
                BeginExecution();
                JSValue rejected =
                    JS_Call(context, pending.reject, JS_UNDEFINED, 1, &error);
                EndExecution();
                if (JS_IsException(rejected)) Error(source, Exception());
                JS_FreeValue(context, rejected);
                if (!DrainJobs()) Error(source, Exception());
                const auto state = JS_PromiseState(context, pending.continuation);
                if (state == JS_PROMISE_REJECTED) {
                    JSValue thrown = JS_PromiseResult(context, pending.continuation);
                    if (!IsAbortError(thrown, error)) Error(source, ValueText(thrown));
                    JS_FreeValue(context, thrown);
                } else if (state == JS_PROMISE_PENDING) {
                    Console(ConsoleLevel::Warning,
                            source + " was cancelled (" +
                                std::string(CancellationKind(reason)) +
                                ") but did not finish: it awaits something other "
                                "than an engine wait");
                }
            }
        } else if (JS_IsObject(pending.continuation)) {
            bool finished = false;
            for (const char* method : {"throw", "return"}) {
                JSValue function =
                    JS_GetPropertyStr(context, pending.continuation, method);
                if (!JS_IsFunction(context, function)) {
                    JS_FreeValue(context, function);
                    break;
                }
                JSValue argument = std::string_view(method) == "throw"
                                       ? JS_DupValue(context, error)
                                       : JS_UNDEFINED;
                BeginExecution();
                JSValue result = JS_Call(context, function, pending.continuation,
                                         1, &argument);
                EndExecution();
                JS_FreeValue(context, argument);
                JS_FreeValue(context, function);
                if (JS_IsException(result)) {
                    JSValue thrown = JS_GetException(context);
                    if (!IsAbortError(thrown, error)) Error(source, ValueText(thrown));
                    JS_FreeValue(context, thrown);
                    finished = true;
                } else if (JS_IsObject(result)) {
                    JSValue done = JS_GetPropertyStr(context, result, "done");
                    finished = JS_ToBool(context, done) > 0;
                    JS_FreeValue(context, done);
                } else {
                    finished = true;
                }
                JS_FreeValue(context, result);
                if (finished) break;
            }
            if (!finished)
                Console(ConsoleLevel::Warning,
                        source + " was cancelled (" +
                            std::string(CancellationKind(reason)) +
                            ") but kept yielding; it was dropped");
            if (!DrainJobs()) Error(source, Exception());
        }
        DiscardCreatedPromiseWait();
        JS_FreeValue(context, cancellationError);
        cancellationError = previous;
        JS_FreeValue(context, error);
        FreeContinuation(pending);
        --entryDepth;
    }

    [[nodiscard]] Result<ExtensionStates> CaptureStateProviders();

    Status RestoreStateProviders(const ExtensionStates& snapshots);

    [[nodiscard]] JSValue ToJavaScript(const Variant& value, const int depth = 0);

    [[nodiscard]] bool IsGenerator(JSValueConst value) const;

    void BeginPromiseCapture() {
        DiscardCreatedPromiseWait();
        acceptingPromiseWait = true;
    }

    void EndPromiseCapture() { acceptingPromiseWait = false; }

    [[nodiscard]] std::string PromiseFailure(JSValueConst promise);

    StepResult ObservePromise(JSValueConst promise, JSValue& resume,
                              JSValue& reject, WaitToken& wait,
                              const std::string& source);

    // `resolved`: what the wait the handler is suspended on resolved with
    // (none: undefined). StepGenerator puts a finished generator's return
    // value in `returned` when it is given.
    StepResult StepPromise(JSValueConst promise, JSValue& resume,
                           JSValue& reject, WaitToken& wait,
                           const std::string& source,
                           const std::optional<Variant>& resolved = std::nullopt);

    StepResult StepGenerator(JSValueConst generator, WaitToken& wait,
                             const std::string& source,
                             const std::optional<Variant>& resolved = std::nullopt,
                             JSValue* returned = nullptr);

    // Resolves a wait with `value`: the handler resumes with it on its next
    // step, and `journal` records it ("wait.result") so a replay of the
    // handler resumes with the same value.
    static void ResolveWait(WaitToken& wait, EngineOperationJournal& journal,
                            Variant value);

    // During a replay: the value the next recorded wait resolved with, read
    // from the replay journal ("wait.result"), or none.
    [[nodiscard]] std::optional<Variant> TakeReplayedResult();

    // Is `route` on the route stack or among the open modals?
    [[nodiscard]] bool RouteOpen(std::string_view route) const;

    // A Story command handler ended normally with `value` (its return value,
    // what its Promise fulfilled with, a generator's return): stores the
    // value in the Story variable the command's `-> name` names, then moves
    // the Story where ctx.session.jump/call asked.
    void FinishCommand(const vn::Command& command, JSValueConst value,
                       const std::optional<FlowRequest>& flow);
    // Moves the Story where `flow` asks (a skipped command's jump too).
    void ApplyFlow(const vn::Command& command, const FlowRequest& flow);

    [[nodiscard]] JSValue CommandArguments(const vn::Command& command);

    // The second argument of a command handler: { abortSignal }.
    [[nodiscard]] JSValue CommandContext(JSValueConst signal);

    [[nodiscard]] std::pair<JSValue, JSValue> ActionArguments(
        const ui::ActionInvocation& invocation, JSValueConst signal);

    struct ReplayedContinuation {
        ContinuationFlavor flavor = ContinuationFlavor::Generator;
        JSValue continuation = JS_UNDEFINED;
        JSValue resume = JS_UNDEFINED;
        JSValue reject = JS_UNDEFINED;
        WaitToken wait;
    };

    [[nodiscard]] std::optional<ReplayedContinuation> ReplayToBoundary(
        JSValueConst callback, const int argumentCount, JSValueConst* arguments,
        const std::uint32_t yieldIndex, const std::string& source,
        const EngineOperationJournal& journal);

    ScriptHost& host;
    ScriptServices services;
    ScriptRenderTree renderTree;
    // Layer-1 drawing (EngineRaw): presentation only, never saved or journaled.
    ScriptRawGraphics raw{services.renderer};
    // ctx.random: the generator's first state for this session (set on first
    // use) and its current state. Unused, nothing is saved, and restoring a
    // checkpoint without it returns to the first state.
    std::optional<std::uint64_t> randomInitial;
    std::uint64_t randomState = 0;
    bool randomUsed = false;

    std::uint64_t& RandomState();
    // Layer-2 native services (EngineNative) of this extension's library.
    std::unique_ptr<native::NativePluginHost> nativeHost;
    std::vector<std::string> nativeServices;
    std::string nativeUnavailable;
    JSRuntime* runtime = nullptr;
    JSContext* context = nullptr;
    std::unordered_map<std::string, JSValue> commands;
    // Engine.FilterLines: this realm's line filter, and whether it has failed
    // (reported once).
    JSValue lineFilter = JS_UNDEFINED;
    bool lineFilterReported = false;
    std::unordered_map<std::string, JSValue> actions;
    std::unordered_map<std::string, std::vector<EventListener>> events;
    std::unordered_map<std::uint64_t, std::string> listenerEvents;
    std::uint64_t nextListenerId = 1;
    JSValue createCancellation = JS_UNDEFINED;
    JSValue makeAbortError = JS_UNDEFINED;
    // The AbortError of the handler being cancelled right now.
    JSValue cancellationError = JS_UNDEFINED;
    int entryDepth = 0;
    bool cancellationsQueued = false;
    // Cancelled entries a restore replaced before FlushCancellations ran.
    std::vector<std::pair<PendingCommandContinuation, CancellationReason>> retiredCommands;
    std::vector<std::pair<PendingActionContinuation, CancellationReason>> retiredActions;
    std::unordered_set<std::string> declaredCommands;
    std::unordered_set<std::string> declaredActions;
    std::unordered_set<std::string> loadedActionSources;
    std::unordered_set<std::string> loadedCommandSources;
    std::unordered_map<std::string, StateProvider> stateProviders;
    std::string activeExtension;
    std::string extensionId;
    std::string moduleRoot;
    std::unordered_map<std::string, std::string> moduleSources;
    std::unordered_set<std::string> capabilities;
    // The manifest's net.origins: where ctx.net.fetch may go ("net").
    std::vector<std::string> netOrigins;
    // The manifest's data files (data[]) the game does not have: ctx.assets
    // reads each one's declared default instead (PXJS7002), by path.
    std::unordered_map<std::string, std::string> dataDefaults;
    bool isExtensionRealm = false;
    bool ownsRegistrations = true;
    ScriptHost* eventRoot = nullptr;
    std::vector<std::unique_ptr<ScriptHost>> extensionRealms;
    struct QueuedEvent {
        std::string name;
        EventPayload payload;
        std::uint32_t depth = 0;
    };
    std::deque<QueuedEvent> eventQueue;
    bool dispatchingEvents = false;
    std::uint32_t currentEventDepth = 0;
    std::vector<PendingCommandContinuation> pendingCommands;
    std::vector<PendingActionContinuation> pendingActions;
    std::unordered_map<std::uint64_t, ui::ActionExecutionState>
        actionTerminalStates;
    std::optional<PromiseWaitCapability> createdPromiseWait;
    // The backlog sequence of the newest line "dialogue.line" delivered.
    std::uint64_t lastDialogueLine = 0;
    bool dialogueLinesPrimed = false;
    EngineOperationJournal* recordingJournal = nullptr;
    const vn::Command* activeCommand = nullptr;
    // The running Story command's jump/call request (ctx.session.jump).
    std::optional<FlowRequest>* activeFlow = nullptr;
    const EngineOperationJournal* replayJournal = nullptr;
    std::size_t replayJournalCursor = 0;
    bool insidePersistentCallback = false;
    bool insideStateProviderCallback = false;
    bool acceptingPromiseWait = false;
    std::uint64_t nextActionHandle = 1;
    std::uint64_t nextRealmNamespace = 1;
    DebugSnapshot debug;
    JSValue debugLocals = JS_UNDEFINED;
    std::unordered_map<std::string, std::set<int>> debugBreakpoints;
    bool debugPauseRequested = false;
    bool debugStepRequested = false;
    bool executing = false;
    std::chrono::steady_clock::time_point deadline{};
};

}  // namespace px::script
