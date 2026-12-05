#include "Engine/Progression/SaveSystem.h"
#include "Engine/Progression/SaveJsonInternal.h"
#include "Engine/Support/Utf8Path.h"

#include "Engine/Progression/Persist.h"
#include "Engine/Diagnostics/Diagnostic.h"
#include "Engine/IO/AtomicFile.h"

#include <charconv>
#include <filesystem>
#include <limits>
#include <stdexcept>
#include <type_traits>

namespace px::progress {

namespace {
constexpr std::string_view kSaveFormat = "PrismatiXSave";
constexpr int kSaveSchemaRevision = 1;
using save_json::kMaxSaveCollectionItems;
using save_json::StageFromJson;
using save_json::StageToJson;

template<class T>
T IntegerField(const Json& object, const char* key, T fallback = T{}) {
    if (!object.contains(key)) return fallback;
    const auto& value = object.at(key);
    if (value.is_number_unsigned()) {
        const auto number = value.get<std::uint64_t>();
        if (number > static_cast<std::uint64_t>((std::numeric_limits<T>::max)()))
            throw std::out_of_range(std::string(key) + " exceeds integer range");
        return static_cast<T>(number);
    }
    if (value.is_number_integer()) {
        const auto number = value.get<std::int64_t>();
        if constexpr (std::is_unsigned_v<T>) {
            if (number < 0) throw std::out_of_range(std::string(key) + " must be nonnegative");
        }
        if (number < static_cast<std::int64_t>((std::numeric_limits<T>::min)()) ||
            (number >= 0 && static_cast<std::uint64_t>(number) >
                static_cast<std::uint64_t>((std::numeric_limits<T>::max)())))
            throw std::out_of_range(std::string(key) + " exceeds integer range");
        return static_cast<T>(number);
    }
    throw std::invalid_argument(std::string(key) + " must be an integer");
}

void SaveLoadError(const std::string& path, std::string message, std::string details = {}) {
    diag::Diagnostic diagnostic{.severity=diag::Severity::Error,.code="PXSAVE6101",
                                .category="Persistence.Save",.message=std::move(message),
                                .details=std::move(details)};
    diagnostic.source.path=path;diag::Emit(std::move(diagnostic));
}

bool HasSupportedHeader(const Json& json) {
    if (!json.is_object() ||
        json.value("format", std::string{}) != kSaveFormat)
        return false;
    const int revision = IntegerField<int>(json, "schemaRevision");
    return revision == kSaveSchemaRevision;
}

Json ColorToJson(const Color color) {
    return Json::array({color.r, color.g, color.b, color.a});
}

Color ColorFromJson(const Json& json, const Color fallback) {
    if (!json.is_array() || json.size() != 4) {
        return fallback;
    }
    Color color;
    const auto channel = [&json](const std::size_t index) {
        const int value = json.at(index).get<int>();
        if (value < 0 || value > 255) {
            throw std::out_of_range("color channel must be in the range 0..255");
        }
        return static_cast<std::uint8_t>(value);
    };
    color.r = channel(0);
    color.g = channel(1);
    color.b = channel(2);
    color.a = channel(3);
    return color;
}

const char* VMStateName(const vn::VMState state) {
    switch (state) {
        case vn::VMState::Idle: return "idle";
        case vn::VMState::Running: return "running";
        case vn::VMState::WaitingClick: return "waiting-click";
        case vn::VMState::WaitingChoice: return "waiting-choice";
        case vn::VMState::WaitingTimer: return "waiting-timer";
        case vn::VMState::WaitingVideo: return "waiting-video";
        case vn::VMState::WaitingExternal: return "waiting-external";
        case vn::VMState::Paused: return "paused";
        case vn::VMState::Finished: return "finished";
    }
    return "idle";
}

vn::VMState VMExecutionStateFromJson(const Json& json) {
    const std::string value = json.get<std::string>();
    if (value == "idle") return vn::VMState::Idle;
    if (value == "running") return vn::VMState::Running;
    if (value == "waiting-click") return vn::VMState::WaitingClick;
    if (value == "waiting-choice") return vn::VMState::WaitingChoice;
    if (value == "waiting-timer") return vn::VMState::WaitingTimer;
    if (value == "waiting-video") return vn::VMState::WaitingVideo;
    if (value == "waiting-external") return vn::VMState::WaitingExternal;
    if (value == "paused") return vn::VMState::Paused;
    if (value == "finished") return vn::VMState::Finished;
    throw std::invalid_argument("unknown VM state: " + value);
}

Json RuntimeValueToJson(const vn::Value& value, int depth);
vn::Value RuntimeValueFromJson(const Json& json, int depth);

Json VMStateToJson(const vn::VMRuntimeState& state) {
    Json callStack = Json::array();
    for (const auto& frame : state.callStack) {
        Json saved = {{"script", frame.script}, {"pc", frame.pc}};
        // The [call] it returns after, by stable identity (relocated on load).
        if (!frame.callSourceId.empty()) {
            saved["callSourceId"] = frame.callSourceId;
            saved["callOperationId"] = frame.callOperationId;
        }
        // A Story subroutine's locals and where its result goes; only a
        // [call] with parameters or a result writes them.
        if (!frame.locals.empty()) {
            Json locals = Json::object();
            for (const auto& [name, value] : frame.locals) locals[name] = RuntimeValueToJson(value, 0);
            saved["locals"] = std::move(locals);
        }
        if (!frame.result.empty()) {
            saved["result"] = frame.result;
            saved["resultType"] = frame.resultType;
            saved["resultScope"] = frame.resultScope;
        }
        callStack.push_back(std::move(saved));
    }
    Json choices = Json::array();
    for (const auto& choice : state.choices) {
        Json saved = {{"text", choice.text}, {"target", choice.target},
                      {"sourceId", choice.sourceId},
                      {"operationId", choice.operationId}};
        // A greyed-out option (Story else=disabled); left out otherwise.
        if (choice.disabled) {
            saved["disabled"] = true;
            if (!choice.reason.empty()) saved["reason"] = choice.reason;
        }
        choices.push_back(std::move(saved));
    }
    Json json = {{"scriptPath", state.scriptPath},
            {"pc", state.pc},
            {"state", VMStateName(state.state)},
            {"callStack", std::move(callStack)},
            {"choices", std::move(choices)},
            {"speaker", state.speaker},
            {"pendingVoice", state.pendingVoice},
            {"textColor", ColorToJson(state.textColor)},
            {"outlineColor", ColorToJson(state.outlineColor)},
            {"textSpeed", state.textSpeed},
            {"textEffect", state.textEffect},
            {"chapter", state.chapter},
            {"currentBgm", state.currentBgm},
            {"timerRemainingMs", state.timerRemainingMs},
            {"currentLineSeen", state.currentLineSeen}};
    // The Story random generator, as hex like an extension's saved ctx.random;
    // at a choice whose options drew, also the generator before they drew.
    const auto hex = [](const std::uint64_t value) {
        char text[17]{};
        (void)std::to_chars(text, text + 16, value, 16);
        return std::string(text);
    };
    if (state.randomState) json["random"] = hex(*state.randomState);
    if (state.choiceRandomState) json["choiceRandom"] = hex(*state.choiceRandomState);
    // Saved inside an option's lines: where a load goes on if the line is gone.
    if (state.optionBody) json["optionBody"] = save_json::OptionBodyToJson(*state.optionBody);
    // A timed choice that is up: the time it has left and what it takes.
    if (state.choiceTimeout) {
        json["choiceTimeout"] = {{"totalMs", state.choiceTimeout->totalMs},
                                 {"remainingMs", state.choiceTimeout->remainingMs},
                                 {"choice", state.choiceTimeout->choice},
                                 {"target", state.choiceTimeout->target},
                                 {"option", state.choiceTimeout->option}};
    }
    return json;
}

std::optional<std::uint64_t> ReadRandomState(const Json& json, const char* key = "random") {
    const auto found = json.find(key);
    if (found == json.end()) return std::nullopt;
    const std::string text = found->is_string() ? found->get<std::string>() : std::string{};
    std::uint64_t value = 0;
    if (text.empty() || text.size() > 16 ||
        std::from_chars(text.data(), text.data() + text.size(), value, 16).ptr !=
            text.data() + text.size())
        throw std::invalid_argument(std::string("vm.") + key + " is not a generator state");
    return value;
}

vn::VMRuntimeState VMStateFromJson(const Json& json) {
    if (!json.is_object()) throw std::invalid_argument("vm must be an object");
    vn::VMRuntimeState state;
    state.scriptPath = json.value("scriptPath", std::string{});
    state.pc = IntegerField<int>(json, "pc");
    state.state = VMExecutionStateFromJson(json.value("state", Json("idle")));
    const Json& stack = json.value("callStack", Json::array());
    if (!stack.is_array() || stack.size() > kMaxSaveCollectionItems) {
        throw std::invalid_argument("vm.callStack is not a valid bounded array");
    }
    for (const auto& frame : stack) {
        if (!frame.is_object()) throw std::invalid_argument("VM call frame must be an object");
        vn::VMCallFrameState restored{frame.value("script", std::string{}), IntegerField<int>(frame, "pc")};
        restored.callSourceId = frame.value("callSourceId", std::string{});
        restored.callOperationId = frame.value("callOperationId", std::string{});
        if (const auto locals = frame.find("locals"); locals != frame.end()) {
            if (!locals->is_object() || locals->size() > kMaxSaveCollectionItems)
                throw std::invalid_argument("VM call frame locals must be a bounded object");
            for (auto local = locals->begin(); local != locals->end(); ++local)
                restored.locals.emplace(local.key(), RuntimeValueFromJson(local.value(), 0));
        }
        restored.result = frame.value("result", std::string{});
        restored.resultType = frame.value("resultType", std::string{});
        restored.resultScope = frame.value("resultScope", std::string{});
        state.callStack.push_back(std::move(restored));
    }
    const Json& choices = json.value("choices", Json::array());
    if (!choices.is_array() || choices.size() > kMaxSaveCollectionItems) {
        throw std::invalid_argument("vm.choices is not a valid bounded array");
    }
    for (const auto& choice : choices) {
        if (!choice.is_object()) throw std::invalid_argument("VM choice must be an object");
        state.choices.push_back(
            {choice.value("text", std::string{}), choice.value("target", std::string{}),
             choice.value("sourceId", std::string{}),
             choice.value("operationId", std::string{}), choice.value("disabled", false),
             choice.value("reason", std::string{})});
    }
    state.speaker = json.value("speaker", std::string{});
    state.pendingVoice = json.value("pendingVoice", std::string{});
    state.textColor = ColorFromJson(json.value("textColor", Json::array()), state.textColor);
    state.outlineColor =
        ColorFromJson(json.value("outlineColor", Json::array()), state.outlineColor);
    state.textSpeed = json.value("textSpeed", state.textSpeed);
    state.textEffect = json.value("textEffect", std::string{});
    state.chapter = json.value("chapter", std::string{});
    state.currentBgm = json.value("currentBgm", std::string{});
    state.timerRemainingMs = IntegerField<std::uint64_t>(json, "timerRemainingMs");
    state.currentLineSeen = json.value("currentLineSeen", true);
    state.randomState = ReadRandomState(json);
    state.choiceRandomState = ReadRandomState(json, "choiceRandom");
    if (const auto timeout = json.find("choiceTimeout"); timeout != json.end()) {
        if (!timeout->is_object()) throw std::invalid_argument("vm.choiceTimeout must be an object");
        vn::ChoiceTimeout value;
        value.totalMs = IntegerField<std::uint64_t>(*timeout, "totalMs");
        value.remainingMs = IntegerField<std::uint64_t>(*timeout, "remainingMs");
        value.choice = IntegerField<int>(*timeout, "choice");
        value.target = timeout->value("target", std::string{});
        value.option = timeout->value("option", false);
        if (value.remainingMs > value.totalMs || value.choice < -1 ||
            value.choice >= static_cast<int>(state.choices.size()))
            throw std::invalid_argument("vm.choiceTimeout is not a valid countdown");
        state.choiceTimeout = std::move(value);
    }
    if (const auto body = json.find("optionBody"); body != json.end())
        state.optionBody = save_json::OptionBodyFromJson(*body);
    return state;
}

Json DialogueToJson(const vn::DialogueSnapshot& snapshot) {
    const auto& state = snapshot.state;
    return {{"speaker", state.speaker},
            {"fullText", state.fullText},
            {"displayText", state.displayText},
            {"voice", state.voice},
            {"currentChar", state.currentChar},
            {"totalChars", state.totalChars},
            {"finished", state.finished},
            {"textColor", ColorToJson(state.textColor)},
            {"outlineColor", ColorToJson(state.outlineColor)},
            {"effect", state.effect},
            {"effectProgress", state.effectProgress},
            {"faceCharacter", state.faceCharacter},
            {"faceExpression", state.faceExpression},
            {"speedMs", snapshot.speedMs}};
}

// Story [w] stops and [nw], written only by lines that have them.
Json DialogueWithRevealToJson(const vn::DialogueSnapshot& snapshot) {
    Json json = DialogueToJson(snapshot);
    const auto& state = snapshot.state;
    if (!state.clickStops.empty()) {
        json["clickStops"] = state.clickStops;
        json["stopsPassed"] = state.stopsPassed;
        json["held"] = state.held;
    }
    if (state.advanceAtEnd) json["advanceAtEnd"] = true;
    // An [extend]ed message: where its last part starts.
    if (state.extendedFrom > 0) json["extendedFrom"] = state.extendedFrom;
    return json;
}

Json RouteStateToJson(const ui::RouteState& state) {
    return {{"stack", state.stack}, {"modals", state.modals}};
}

ui::RouteState RouteStateFromJson(const Json& json) {
    if (!json.is_object()) throw std::invalid_argument("routes must be an object");
    ui::RouteState state;
    const auto readRoutes = [](const Json& values, std::vector<std::string>& output) {
        if (!values.is_array() || values.size() > kMaxSaveCollectionItems) {
            throw std::invalid_argument("route state must be a bounded array");
        }
        for (const auto& value : values) {
            if (!value.is_string()) throw std::invalid_argument("route id must be a string");
            output.push_back(value.get<std::string>());
        }
    };
    readRoutes(json.value("stack", Json::array()), state.stack);
    readRoutes(json.value("modals", Json::array()), state.modals);
    return state;
}

Json RuntimeValueToJson(const vn::Value& value, const int depth) {
    if (depth > 64) throw std::invalid_argument("variable value nesting exceeds 64 levels");
    switch (value.Type()) {
        case VariantType::Null: return nullptr;
        case VariantType::Bool: return *value.TryGet<bool>();
        case VariantType::Integer: return *value.TryGet<std::int64_t>();
        case VariantType::Number: return *value.TryGet<double>();
        case VariantType::String: return *value.TryGet<std::string>();
        case VariantType::Array: {
            const auto* array = value.AsArray();
            if (array->size() > kMaxSaveCollectionItems) {
                throw std::invalid_argument("variable list exceeds save limits");
            }
            Json json = Json::array();
            for (const auto& item : *array) json.push_back(RuntimeValueToJson(item, depth + 1));
            return json;
        }
        case VariantType::Object: {
            const auto* object = value.AsObject();
            if (object->size() > kMaxSaveCollectionItems) {
                throw std::invalid_argument("variable map exceeds save limits");
            }
            Json json = Json::object();
            for (const auto& [name, item] : *object) {
                json[name] = RuntimeValueToJson(item, depth + 1);
            }
            return json;
        }
        default:
            throw std::invalid_argument("runtime variables cannot contain editor resource types");
    }
}

vn::Value RuntimeValueFromJson(const Json& json, const int depth) {
    if (depth > 64) throw std::invalid_argument("variable value nesting exceeds 64 levels");
    if (json.is_null()) return vn::Value{};
    if (json.is_boolean()) return vn::Value(json.get<bool>());
    if (json.is_number_unsigned()) {
        const auto value = json.get<std::uint64_t>();
        if (value > static_cast<std::uint64_t>((std::numeric_limits<std::int64_t>::max)())) {
            throw std::out_of_range("unsigned variable value exceeds int64");
        }
        return vn::Value(static_cast<std::int64_t>(value));
    }
    if (json.is_number_integer()) return vn::Value(json.get<std::int64_t>());
    if (json.is_number_float()) return vn::Value(json.get<double>());
    if (json.is_string()) return vn::Value(json.get<std::string>());
    if (json.is_array()) {
        if (json.size() > kMaxSaveCollectionItems) {
            throw std::invalid_argument("variable list exceeds save limits");
        }
        vn::ValueList array;
        array.reserve(json.size());
        for (const auto& item : json) array.push_back(RuntimeValueFromJson(item, depth + 1));
        return vn::Value(std::move(array));
    }
    if (json.is_object()) {
        if (json.size() > kMaxSaveCollectionItems) {
            throw std::invalid_argument("variable map exceeds save limits");
        }
        vn::ValueMap object;
        for (auto item = json.begin(); item != json.end(); ++item) {
            object.emplace(item.key(), RuntimeValueFromJson(item.value(), depth + 1));
        }
        return vn::Value(std::move(object));
    }
    throw std::invalid_argument("unsupported runtime variable JSON value");
}

Json TimelinesToJson(const std::vector<animation::PlaybackState>& timelines) {
    Json values = Json::array();
    for (const auto& state : timelines) {
        const char* status = "playing";
        if (state.status == animation::PlaybackStatus::Paused) status = "paused";
        else if (state.status == animation::PlaybackStatus::Completed) status = "completed";
        else if (state.status == animation::PlaybackStatus::Cancelled) status = "cancelled";
        else if (state.status == animation::PlaybackStatus::Failed) status = "failed";
        Json errors = Json::array();
        for (const auto& error : state.errors) {
            errors.push_back({{"severity", static_cast<int>(error.severity)},
                              {"code", error.code},
                              {"category", error.category},
                              {"message", error.message},
                              {"details", error.details},
                              {"sourcePath", error.source.path},
                              {"sourceLine", error.source.line}});
        }
        values.push_back({{"handle", state.handle},
                          {"clip", state.clip.ToString()},
                          {"position", state.position},
                          {"speed", state.speed},
                          {"loopIteration", state.loopIteration},
                          {"playing", state.playing},
                          {"awaiting", state.awaiting},
                          {"status", status},
                          {"errors", std::move(errors)}});
    }
    return values;
}

std::vector<animation::PlaybackState> TimelinesFromJson(const Json& json) {
    if (!json.is_array() || json.size() > kMaxSaveCollectionItems) {
        throw std::invalid_argument("timelines must be a bounded array");
    }
    std::vector<animation::PlaybackState> timelines;
    timelines.reserve(json.size());
    for (const auto& value : json) {
        if (!value.is_object()) throw std::invalid_argument("timeline state must be an object");
        const auto clip = Uuid::Parse(value.value("clip", std::string{}));
        if (!clip) throw std::invalid_argument("timeline clip id is invalid");
        animation::PlaybackState state;
        state.handle = value.value("handle", animation::PlaybackHandle{0});
        state.clip = *clip;
        state.position = value.value("position", 0.0f);
        state.speed = value.value("speed", 1.0f);
        state.loopIteration = value.value("loopIteration", std::uint64_t{0});
        state.playing = value.value("playing", false);
        state.awaiting = value.value("awaiting", false);
        const std::string status = value.value(
            "status", state.playing ? std::string("playing")
                                      : std::string("completed"));
        if (status == "playing") state.status = animation::PlaybackStatus::Playing;
        else if (status == "paused") state.status = animation::PlaybackStatus::Paused;
        else if (status == "completed") state.status = animation::PlaybackStatus::Completed;
        else if (status == "cancelled") state.status = animation::PlaybackStatus::Cancelled;
        else if (status == "failed") state.status = animation::PlaybackStatus::Failed;
        else throw std::invalid_argument("timeline status is invalid");
        if (value.contains("errors")) {
            const auto& errors = value.at("errors");
            if (!errors.is_array() || errors.size() > 64)
                throw std::invalid_argument("timeline errors must be a bounded array");
            for (const auto& encoded : errors) {
                if (!encoded.is_object())
                    throw std::invalid_argument("timeline error must be an object");
                const int severity = encoded.value("severity", 2);
                if (severity < 0 || severity > 3)
                    throw std::invalid_argument("timeline error severity is invalid");
                diag::Diagnostic error;
                error.severity = static_cast<diag::Severity>(severity);
                error.code = encoded.value("code", std::string{});
                error.category = encoded.value("category", std::string{});
                error.message = encoded.value("message", std::string{});
                error.details = encoded.value("details", std::string{});
                error.source.path = encoded.value("sourcePath", std::string{});
                error.source.line = encoded.value("sourceLine", 0);
                state.errors.push_back(std::move(error));
            }
        }
        timelines.push_back(state);
    }
    return timelines;
}

Json AnimationClipsToJson(const std::vector<animation::AnimationClip>& clips) {
    if (clips.size() > kMaxSaveCollectionItems)
        throw std::invalid_argument("animation clip collection exceeds save limits");
    Json values = Json::array();
    for (const auto& clip : clips) values.push_back(animation::WriteAnimationClip(clip));
    return values;
}

std::vector<animation::AnimationClip> AnimationClipsFromJson(const Json& json) {
    if (!json.is_array() || json.size() > kMaxSaveCollectionItems)
        throw std::invalid_argument("animationClips must be a bounded array");
    std::vector<animation::AnimationClip> clips;
    clips.reserve(json.size());
    for (const auto& encoded : json) {
        if (!encoded.is_string()) throw std::invalid_argument("saved animation clip must be text");
        auto parsed = animation::ParseAnimationClip(encoded.get<std::string>(), "save.animationClip");
        if (!parsed) throw std::invalid_argument("saved animation clip is invalid");
        clips.push_back(parsed.TakeValue());
    }
    return clips;
}

Json VariantToSaveJson(const Variant& value, int depth);
Variant VariantFromSaveJson(const Json& json, int depth);

Json ScriptJournalToJson(const script::EngineOperationJournal& journal) {
    Json values = Json::array();
    for (const auto& entry : journal) {
        values.push_back({
            {"operation", entry.operation},
            {"arguments", VariantToSaveJson(Variant(entry.arguments), 0)},
            {"result", VariantToSaveJson(entry.result, 0)},
            {"resultUndefined", entry.resultUndefined}});
    }
    return values;
}

script::EngineOperationJournal ScriptJournalFromJson(const Json& json) {
    if (!json.is_array() || json.size() > kMaxSaveCollectionItems)
        throw std::invalid_argument(
            "Script operation journal must be a bounded array");
    script::EngineOperationJournal journal;
    journal.reserve(json.size());
    for (const auto& encoded : json) {
        if (!encoded.is_object())
            throw std::invalid_argument(
                "Script operation journal entry must be an object");
        script::EngineOperationJournalEntry entry;
        entry.operation = encoded.at("operation").get<std::string>();
        Variant arguments = VariantFromSaveJson(encoded.at("arguments"), 0);
        if (!arguments.AsArray())
            throw std::invalid_argument(
                "Script journal arguments must be an array");
        entry.arguments = *arguments.AsArray();
        entry.result = VariantFromSaveJson(encoded.at("result"), 0);
        entry.resultUndefined = encoded.at("resultUndefined").get<bool>();
        journal.push_back(std::move(entry));
    }
    return journal;
}

Json ScriptPendingToJson(const script::PendingCommandsState& state) {
    Json values = Json::array();
    for (const auto& pending : state) {
        Json arguments = Json::array();
        for (const auto& argument : pending.command.args)
            arguments.push_back({{"key", argument.key}, {"value", argument.value}});
        values.push_back({{"sourceId", pending.sourceId},
                          {"command", pending.command.type}, {"arguments", std::move(arguments)},
                          {"typedArguments", VariantToSaveJson(
                              Variant(pending.command.typedArgs.Object()), 0)},
                          {"line", pending.command.line}, {"yieldIndex", pending.yieldIndex},
                          {"waitKind", pending.waitKind}, {"handle", pending.handle},
                          {"remainingSeconds", pending.remainingSeconds},
                          {"journal", ScriptJournalToJson(pending.journal)}});
    }
    return values;
}

script::PendingCommandsState ScriptPendingFromJson(const Json& json) {
    if (!json.is_array() || json.size() > kMaxSaveCollectionItems)
        throw std::invalid_argument("scriptPending must be a bounded array");
    script::PendingCommandsState state;
    for (const auto& value : json) {
        if (!value.is_object()) throw std::invalid_argument("Script checkpoint must be an object");
        script::PendingCommandState pending;
        pending.sourceId = value.at("sourceId").get<std::string>();
        pending.command.type = value.at("command").get<std::string>();
        pending.command.line = value.value("line", 0);
        const auto& arguments = value.at("arguments");
        if (!arguments.is_array() || arguments.size() > kMaxSaveCollectionItems)
            throw std::invalid_argument("Script checkpoint arguments must be a bounded array");
        for (const auto& argument : arguments) {
            if (!argument.is_object()) throw std::invalid_argument("Script argument must be an object");
            pending.command.args.push_back({argument.at("key").get<std::string>(),
                                             argument.at("value").get<std::string>()});
        }
        Variant typedArguments =
            VariantFromSaveJson(value.at("typedArguments"), 0);
        if (!typedArguments.AsObject())
            throw std::invalid_argument(
                "Script checkpoint typedArguments must be an object");
        pending.command.typedArgs = *typedArguments.AsObject();
        pending.yieldIndex = value.at("yieldIndex").get<std::uint32_t>();
        pending.waitKind = value.at("waitKind").get<std::string>();
        pending.handle = value.value("handle", std::uint64_t{0});
        pending.remainingSeconds = value.value("remainingSeconds", 0.0f);
        pending.journal = ScriptJournalFromJson(value.at("journal"));
        state.push_back(std::move(pending));
    }
    return state;
}

Json VariantToSaveJson(const Variant& value, const int depth = 0) {
    if (depth > 64) throw std::invalid_argument("Variant checkpoint nesting exceeds limits");
    switch (value.Type()) {
        case VariantType::Null: return Json{{"type", "null"}};
        case VariantType::Bool: return Json{{"type", "bool"}, {"value", *value.TryGet<bool>()}};
        case VariantType::Integer: return Json{{"type", "integer"}, {"value", *value.TryGet<std::int64_t>()}};
        case VariantType::Number: return Json{{"type", "number"}, {"value", *value.TryGet<double>()}};
        case VariantType::String: return Json{{"type", "string"}, {"value", *value.TryGet<std::string>()}};
        case VariantType::Vec2: { const auto v=*value.TryGet<Vec2>(); return Json{{"type","vec2"},{"value",Json::array({v.x,v.y})}}; }
        case VariantType::Rect: { const auto v=*value.TryGet<Rect>(); return Json{{"type","rect"},{"value",Json::array({v.x,v.y,v.w,v.h})}}; }
        case VariantType::Color: return Json{{"type","color"},{"value",ColorToJson(*value.TryGet<Color>())}};
        case VariantType::Uuid: return Json{{"type","uuid"},{"value",value.TryGet<Uuid>()->ToString()}};
        case VariantType::ResourceRef: {
            const auto& ref = *value.TryGet<ResourceRefValue>();
            return Json{{"type", "resource"}, {"id", ref.id.ToString()}, {"path", ref.lastKnownPath}};
        }
        case VariantType::TokenRef: return Json{{"type","token"},{"value",value.TryGet<TokenRefValue>()->name}};
        case VariantType::Array: {
            const auto* array=value.AsArray();if(!array||array->size()>kMaxSaveCollectionItems)throw std::invalid_argument("Variant array exceeds save limits");
            Json encoded=Json::array();for(const auto& item:*array)encoded.push_back(VariantToSaveJson(item,depth+1));
            return Json{{"type","array"},{"value",std::move(encoded)}};
        }
        case VariantType::Object: {
            const auto* object = value.AsObject();
            if (!object || object->size() > kMaxSaveCollectionItems)
                throw std::invalid_argument("Variant object exceeds save limits");
            Json encoded=Json::object();for(const auto& [name,item]:*object)encoded[name]=VariantToSaveJson(item,depth+1);
            return Json{{"type","object"},{"value",std::move(encoded)}};
        }
    }
    throw std::invalid_argument("Unknown Variant type in checkpoint");
}

Uuid RequiredUuid(const Json& value, const char* field) {
    if(!value.is_string())throw std::invalid_argument(std::string(field)+" must be a UUID string");
    const auto parsed=Uuid::Parse(value.get<std::string>());if(!parsed)throw std::invalid_argument(std::string(field)+" is not a UUID");return *parsed;
}

Variant VariantFromSaveJson(const Json& json, const int depth = 0) {
    if(depth>64||!json.is_object()||!json.contains("type")||!json["type"].is_string())throw std::invalid_argument("Variant checkpoint is malformed");
    const std::string type=json["type"].get<std::string>();
    if(type=="null")return Variant{};
    if(type=="bool")return Variant(json.at("value").get<bool>());
    if(type=="integer")return Variant(json.at("value").get<std::int64_t>());
    if(type=="number")return Variant(json.at("value").get<double>());
    if(type=="string")return Variant(json.at("value").get<std::string>());
    if (type == "vec2") {
        const auto& v = json.at("value");
        if (!v.is_array() || v.size() != 2) throw std::invalid_argument("Vec2 checkpoint is malformed");
        return Variant(Vec2{v[0].get<float>(), v[1].get<float>()});
    }
    if (type == "rect") {
        const auto& v = json.at("value");
        if (!v.is_array() || v.size() != 4) throw std::invalid_argument("Rect checkpoint is malformed");
        return Variant(Rect{v[0].get<float>(), v[1].get<float>(), v[2].get<float>(), v[3].get<float>()});
    }
    if(type=="color")return Variant(ColorFromJson(json.at("value"),Color{}));
    if(type=="uuid")return Variant(RequiredUuid(json.at("value"),"Variant UUID"));
    if(type=="resource")return Variant(ResourceRefValue{RequiredUuid(json.at("id"),"Resource id"),json.at("path").get<std::string>()});
    if(type=="token")return Variant(TokenRefValue{json.at("value").get<std::string>()});
    if(type=="array"){
        const auto& encoded = json.at("value");
        if (!encoded.is_array() || encoded.size() > kMaxSaveCollectionItems)
            throw std::invalid_argument("Variant array checkpoint is malformed");
        VariantArray result;
        result.reserve(encoded.size());
        for (const auto& item : encoded) result.push_back(VariantFromSaveJson(item, depth + 1));
        return Variant(std::move(result));
    }
    if(type=="object"){
        const auto& encoded = json.at("value");
        if (!encoded.is_object() || encoded.size() > kMaxSaveCollectionItems)
            throw std::invalid_argument("Variant object checkpoint is malformed");
        VariantObject result;
        for (auto item = encoded.begin(); item != encoded.end(); ++item)
            result.emplace(item.key(), VariantFromSaveJson(item.value(), depth + 1));
        return Variant(std::move(result));
    }
    throw std::invalid_argument("Unknown Variant checkpoint type: "+type);
}

Json VariantObjectToSaveJson(const VariantObject& object) {
    return VariantToSaveJson(Variant(object));
}

VariantObject VariantObjectFromSaveJson(const Json& json) {
    Variant value=VariantFromSaveJson(json);const auto* object=value.AsObject();
    if(!object)throw std::invalid_argument("Expected a Variant object checkpoint");return *object;
}

Json ActionContextToJson(const ui::ActionContext& context) {
    return {{"sourceScene",context.sourceScene},{"sourceNode",context.sourceNode.ToString()},
            {"signal",context.signal},{"currentRoute",context.currentRoute},{"preview",context.preview}};
}

ui::ActionContext ActionContextFromJson(const Json& json) {
    if(!json.is_object())throw std::invalid_argument("Action context must be an object");
    ui::ActionContext context;context.sourceScene=json.at("sourceScene").get<std::string>();
    context.sourceNode=RequiredUuid(json.at("sourceNode"),"Action source node");
    context.signal=json.at("signal").get<std::string>();context.currentRoute=json.at("currentRoute").get<std::string>();
    context.preview=json.at("preview").get<bool>();return context;
}

Json ScriptActionsToJson(const script::PendingActionsState& state) {
    Json values = Json::array();
    for (const auto& pending : state) {
        values.push_back({
            {"sourceId", pending.sourceId},
            {"id", pending.id},
            {"action", pending.invocation.action},
            {"arguments", VariantObjectToSaveJson(pending.invocation.arguments)},
            {"context", ActionContextToJson(pending.invocation.context)},
            {"yieldIndex", pending.yieldIndex},
            {"waitKind", pending.waitKind},
            {"handle", pending.handle},
            {"remainingSeconds", pending.remainingSeconds},
            {"journal", ScriptJournalToJson(pending.journal)}});
    }
    return values;
}

script::PendingActionsState ScriptActionsFromJson(const Json& json) {
    if(!json.is_array()||json.size()>kMaxSaveCollectionItems)throw std::invalid_argument("scriptActions must be a bounded array");
    script::PendingActionsState state;
    state.reserve(json.size());
    for (const auto& value : json) {
        if (!value.is_object()) throw std::invalid_argument("Script Action checkpoint must be an object");
        script::PendingActionState pending;
        pending.sourceId = value.at("sourceId").get<std::string>();
        pending.id = value.at("id").get<std::uint64_t>();
        pending.invocation.action = value.at("action").get<std::string>();
        pending.invocation.arguments=VariantObjectFromSaveJson(value.at("arguments"));pending.invocation.context=ActionContextFromJson(value.at("context"));
        pending.yieldIndex=value.at("yieldIndex").get<std::uint32_t>();pending.waitKind=value.at("waitKind").get<std::string>();
        pending.handle = value.at("handle").get<std::uint64_t>();
        pending.remainingSeconds = value.at("remainingSeconds").get<float>();
        pending.journal = ScriptJournalFromJson(value.at("journal"));
        state.push_back(std::move(pending));
    }
    return state;
}

Json ExtensionStateToJson(const script::ExtensionStates& state) {
    if (state.size() > kMaxSaveCollectionItems)
        throw std::invalid_argument(
            "Extension state provider collection exceeds save limits");
    Json values = Json::array();
    for (const auto& provider : state) {
        if (provider.providerId.empty() || provider.providerId.size() > 128 ||
            provider.sourceId.size() > 128 || provider.version == 0)
            throw std::invalid_argument(
                "Extension state provider identity is invalid");
        values.push_back({{"sourceId", provider.sourceId},
                          {"providerId", provider.providerId},
                          {"version", provider.version},
                          {"state", RuntimeValueToJson(provider.state, 0)}});
    }
    return values;
}

script::ExtensionStates ExtensionStateFromJson(const Json& json) {
    if (!json.is_array() || json.size() > kMaxSaveCollectionItems)
        throw std::invalid_argument(
            "extensionState must be a bounded array");
    script::ExtensionStates state;
    state.reserve(json.size());
    std::set<std::pair<std::string, std::string>> identities;
    for (const auto& value : json) {
        if (!value.is_object())
            throw std::invalid_argument(
                "Extension state provider must be an object");
        script::ExtensionStateSnapshot provider;
        provider.sourceId = value.at("sourceId").get<std::string>();
        provider.providerId = value.at("providerId").get<std::string>();
        provider.version = value.at("version").get<std::uint32_t>();
        provider.state = RuntimeValueFromJson(value.at("state"), 0);
        if (provider.sourceId.size() > 128 || provider.providerId.empty() ||
            provider.providerId.size() > 128 || provider.version == 0 ||
            !identities.emplace(provider.sourceId, provider.providerId).second)
            throw std::invalid_argument(
                "Extension state provider identity is invalid or duplicated");
        state.push_back(std::move(provider));
    }
    return state;
}

Json BehaviorStateToJson(const ui::BehaviorRuntimeState& state) {
    Json fibers = Json::array();
    for (const auto& fiber : state.fibers) {
        Json continuation = Json::array();
        for (const auto& node : fiber.continuation) continuation.push_back(node.ToString());
        fibers.push_back({{"id", fiber.id},
                          {"entry", fiber.entry.ToString()},
                          {"current", fiber.current.ToString()},
                          {"continuation", std::move(continuation)},
                          {"delayRemaining", fiber.delayRemaining},
                          {"actionExecution", fiber.actionExecution},
                          {"animationHandle", fiber.animationHandle},
                          {"signalArguments", VariantObjectToSaveJson(fiber.signalArguments)}});
    }
    Json actions=Json::array();for(const auto& action:state.actions)actions.push_back({
        {"execution",action.execution},{"action",action.invocation.action},
        {"arguments",VariantObjectToSaveJson(action.invocation.arguments)},
        {"context",ActionContextToJson(action.invocation.context)},
        {"provider",action.providerId},{"providerHandle",action.providerHandle},{"autoForget",action.autoForget}});
    return {{"fibers",std::move(fibers)},{"actions",std::move(actions)}};
}

ui::BehaviorRuntimeState BehaviorStateFromJson(const Json& json) {
    if(!json.is_object())throw std::invalid_argument("behavior must be an object");const auto& fibers=json.at("fibers");const auto& actions=json.at("actions");
    if (!fibers.is_array() || !actions.is_array() || fibers.size() > kMaxSaveCollectionItems ||
        actions.size() > kMaxSaveCollectionItems)
        throw std::invalid_argument("behavior collections exceed save limits");
    ui::BehaviorRuntimeState state;
    for (const auto& value : fibers) {
        if (!value.is_object()) throw std::invalid_argument("Behavior fiber must be an object");
        ui::BehaviorFiberState fiber;
        fiber.id = value.at("id").get<ui::BehaviorFiberId>();
        fiber.entry = RequiredUuid(value.at("entry"), "Behavior entry");
        fiber.current = RequiredUuid(value.at("current"), "Behavior current node");
        const auto& continuation = value.at("continuation");
        if (!continuation.is_array() || continuation.size() > kMaxSaveCollectionItems)
            throw std::invalid_argument("Behavior continuation exceeds save limits");
        for (const auto& node : continuation)
            fiber.continuation.push_back(RequiredUuid(node, "Behavior continuation node"));
        fiber.delayRemaining = value.at("delayRemaining").get<float>();
        fiber.actionExecution = value.at("actionExecution").get<ui::ActionExecutionId>();
        fiber.animationHandle = value.at("animationHandle").get<std::uint64_t>();
        fiber.signalArguments = VariantObjectFromSaveJson(value.at("signalArguments"));
        state.fibers.push_back(std::move(fiber));
    }
    for (const auto& value : actions) {
        if (!value.is_object()) throw std::invalid_argument("Behavior Action checkpoint must be an object");
        ui::ActionExecutionCheckpoint action;
        action.execution = value.at("execution").get<ui::ActionExecutionId>();
        action.invocation.action = value.at("action").get<std::string>();
        action.invocation.arguments = VariantObjectFromSaveJson(value.at("arguments"));
        action.invocation.context = ActionContextFromJson(value.at("context"));
        action.providerId = value.at("provider").get<std::string>();
        action.providerHandle = value.at("providerHandle").get<std::uint64_t>();
        action.autoForget = value.at("autoForget").get<bool>();
        state.actions.push_back(std::move(action));
    }
    return state;
}

const char* VisualEaseName(const ui::VisualStateEase ease) {
    switch (ease) {
        case ui::VisualStateEase::Step: return "step";
        case ui::VisualStateEase::Linear: return "linear";
        case ui::VisualStateEase::EaseIn: return "easeIn";
        case ui::VisualStateEase::EaseOut: return "easeOut";
        case ui::VisualStateEase::EaseInOut: return "easeInOut";
        case ui::VisualStateEase::BackOut: return "backOut";
    }
    return "linear";
}

ui::VisualStateEase VisualEaseFromName(const std::string_view name) {
    if(name=="step")return ui::VisualStateEase::Step;
    if(name=="linear")return ui::VisualStateEase::Linear;
    if(name=="easeIn")return ui::VisualStateEase::EaseIn;
    if(name=="easeOut")return ui::VisualStateEase::EaseOut;
    if(name=="easeInOut")return ui::VisualStateEase::EaseInOut;
    if(name=="backOut")return ui::VisualStateEase::BackOut;
    throw std::invalid_argument("Visual State easing is invalid");
}

Json UIAnimationStateToJson(const ui::UIAnimationRuntimeState& state) {
    Json parameters=Json::object();
    for(const auto& [name,value]:state.parameters)
        parameters[name]=VariantToSaveJson(value);
    return {{"state",state.state.ToString()},
            {"transition",state.transition.ToString()},
            {"position",state.position},
            {"transitionProgress",state.transitionProgress},
            {"paused",state.paused},
            {"parameters",std::move(parameters)}};
}

ui::UIAnimationRuntimeState UIAnimationStateFromJson(const Json& json) {
    if(!json.is_object())throw std::invalid_argument("UI animation state must be an object");
    ui::UIAnimationRuntimeState state;
    state.state=RequiredUuid(json.at("state"),"UI animation state");
    state.transition=RequiredUuid(json.at("transition"),"UI animation transition");
    state.position=json.at("position").get<float>();
    state.transitionProgress=json.at("transitionProgress").get<float>();
    state.paused=json.at("paused").get<bool>();
    const auto& parameters=json.at("parameters");
    if(!parameters.is_object()||parameters.size()>kMaxSaveCollectionItems)
        throw std::invalid_argument("UI animation parameters exceed save limits");
    for(auto item=parameters.begin();item!=parameters.end();++item)
        state.parameters.emplace(item.key(),VariantFromSaveJson(item.value()));
    return state;
}

Json VisualStateToJson(const ui::VisualStateRuntimeState& state) {
    Json groups=Json::array();
    for(const auto& group:state.groups){
        Json transitionFrom=Json::array();
        for(const auto& value:group.transitionFrom)
            transitionFrom.push_back({{"node",value.node.ToString()},
                                      {"property",value.property},
                                      {"value",VariantToSaveJson(value.value)}});
        groups.push_back({{"group",group.group},{"state",group.state},
                          {"from",group.from},{"elapsed",group.elapsed},
                          {"duration",group.duration},
                          {"easing",VisualEaseName(group.easing)},
                          {"transitionFrom",std::move(transitionFrom)},
                          {"animationClip",group.animationClip
                              ? Json(group.animationClip->ToString()):Json(nullptr)},
                          {"animationPosition",group.animationPosition}});
    }
    return {{"groups",std::move(groups)}};
}

ui::VisualStateRuntimeState VisualStateFromJson(const Json& json) {
    if(!json.is_object()||!json.contains("groups")||!json["groups"].is_array()||
       json["groups"].size()>kMaxSaveCollectionItems)
        throw std::invalid_argument("Visual State checkpoint is malformed");
    ui::VisualStateRuntimeState state;
    for(const auto& encoded:json["groups"]){
        if(!encoded.is_object())throw std::invalid_argument("Visual State group checkpoint must be an object");
        ui::VisualStateGroupRuntimeState group;
        group.group=encoded.at("group").get<std::string>();
        group.state=encoded.at("state").get<std::string>();
        group.from=encoded.at("from").get<std::string>();
        group.elapsed=encoded.at("elapsed").get<float>();
        group.duration=encoded.at("duration").get<float>();
        group.easing=VisualEaseFromName(encoded.at("easing").get<std::string>());
        const auto& transitionFrom=encoded.at("transitionFrom");
        if(!transitionFrom.is_array()||transitionFrom.size()>kMaxSaveCollectionItems)
            throw std::invalid_argument("Visual State transition checkpoint exceeds save limits");
        for(const auto& value:transitionFrom)
            group.transitionFrom.push_back({
                RequiredUuid(value.at("node"),"Visual State node"),
                value.at("property").get<std::string>(),
                VariantFromSaveJson(value.at("value"))});
        const auto& animationClip=encoded.at("animationClip");
        if(!animationClip.is_null())
            group.animationClip=RequiredUuid(animationClip,"Visual State animation clip");
        group.animationPosition=encoded.at("animationPosition").get<float>();
        state.groups.push_back(std::move(group));
    }
    return state;
}

Json UIRuntimeStateToJson(const ui::UIRuntimeState& state) {
    return {{"surfaceId",state.surfaceId},
            {"behavior",BehaviorStateToJson(state.behavior)},
            {"animation",state.animation
                ? UIAnimationStateToJson(*state.animation):Json(nullptr)},
            {"visualState",state.visualState
                ? VisualStateToJson(*state.visualState):Json(nullptr)}};
}

ui::UIRuntimeState UIRuntimeStateFromJson(const Json& json) {
    if(!json.is_object())throw std::invalid_argument("UI runtime state must be an object");
    ui::UIRuntimeState state;
    state.surfaceId=json.at("surfaceId").get<std::string>();
    if(state.surfaceId.empty()||state.surfaceId.size()>128)
        throw std::invalid_argument("UI surface identity is invalid");
    state.behavior=BehaviorStateFromJson(json.at("behavior"));
    if(!json.at("animation").is_null())
        state.animation=UIAnimationStateFromJson(json.at("animation"));
    if(!json.at("visualState").is_null())
        state.visualState=VisualStateFromJson(json.at("visualState"));
    return state;
}

vn::DialogueSnapshot DialogueFromJson(const Json& json) {
    if (!json.is_object()) throw std::invalid_argument("dialogue must be an object");
    vn::DialogueSnapshot snapshot;
    auto& state = snapshot.state;
    state.speaker = json.value("speaker", std::string{});
    state.fullText = json.value("fullText", std::string{});
    state.displayText = json.value("displayText", std::string{});
    state.voice = json.value("voice", std::string{});
    state.currentChar = json.value("currentChar", 0);
    state.totalChars = json.value("totalChars", 0);
    state.finished = json.value("finished", false);
    state.textColor = ColorFromJson(json.value("textColor", Json::array()), state.textColor);
    state.outlineColor =
        ColorFromJson(json.value("outlineColor", Json::array()), state.outlineColor);
    state.effect = json.value("effect", std::string{});
    state.effectProgress = json.value("effectProgress", 0.0f);
    state.faceCharacter = json.value("faceCharacter", std::string{});
    state.faceExpression = json.value("faceExpression", std::string{});
    snapshot.speedMs = json.value("speedMs", 30);
    if (const auto stops = json.find("clickStops"); stops != json.end()) {
        if (!stops->is_array() || stops->size() > kMaxSaveCollectionItems)
            throw std::invalid_argument("dialogue clickStops must be a bounded array");
        for (const auto& stop : *stops) {
            if (!stop.is_number_integer() || stop.get<int>() < 0 || stop.get<int>() > state.totalChars)
                throw std::invalid_argument("dialogue clickStops are out of range");
            state.clickStops.push_back(stop.get<int>());
        }
        state.stopsPassed = json.value("stopsPassed", 0);
        state.held = json.value("held", false);
        if (state.stopsPassed < 0 || state.stopsPassed > static_cast<int>(state.clickStops.size()))
            throw std::invalid_argument("dialogue stopsPassed is out of range");
    }
    state.advanceAtEnd = json.value("advanceAtEnd", false);
    state.extendedFrom = json.value("extendedFrom", 0);
    if (state.currentChar < 0 || state.totalChars < 0 || state.currentChar > state.totalChars ||
        state.extendedFrom < 0 || state.extendedFrom > state.totalChars || snapshot.speedMs < 0) {
        throw std::invalid_argument("dialogue progress is invalid");
    }
    return snapshot;
}

Json AudioTrackToJson(const audio::AudioEngine::TrackState& state) {
    Json json = {{"path", state.path}, {"loop", state.loop}, {"playing", state.playing},
                 {"playbackFrame", state.playbackFrame}, {"paused", state.paused},
                 {"handle", state.handle}};
    // Older saves never carry a cue level; leave the common case unchanged.
    if (state.gain != 1.0f) json["gain"] = state.gain;
    return json;
}

audio::AudioEngine::TrackState AudioTrackFromJson(const Json& json) {
    if (!json.is_object()) throw std::invalid_argument("audio track must be an object");
    return {.path = json.at("path").get<std::string>(),
            .loop = json.at("loop").get<bool>(),
            .playing = json.at("playing").get<bool>(),
            .playbackFrame = json.at("playbackFrame").get<std::int64_t>(),
            .paused = json.value("paused", false),
            .handle = json.value("handle", std::uint64_t{0}),
            .gain = json.value("gain", 1.0f)};
}

Json AudioToJson(const audio::AudioEngine::RuntimeState& state) {
    Json json = {{"music", AudioTrackToJson(state.music)}, {"voice", AudioTrackToJson(state.voice)},
            {"ambience", AudioTrackToJson(state.ambience)},
            {"pendingMusicLoop", state.pendingMusicLoop}, {"mainVolume", state.mainVolume},
            {"musicVolume", state.musicVolume}, {"voiceVolume", state.voiceVolume},
            {"sfxVolume", state.sfxVolume}, {"ambienceVolume", state.ambienceVolume}};
    // Looping sound effect channels; absent in saves without any.
    if (!state.seChannels.empty()) {
        Json channels = Json::array();
        for (const auto& channel : state.seChannels)
            channels.push_back({{"channel", channel.channel},
                                {"track", AudioTrackToJson(channel.track)}});
        json["seChannels"] = std::move(channels);
    }
    return json;
}

audio::AudioEngine::RuntimeState AudioFromJson(const Json& json) {
    if (!json.is_object()) throw std::invalid_argument("audio must be an object");
    audio::AudioEngine::RuntimeState state;
    state.music = AudioTrackFromJson(json.at("music"));
    state.voice = AudioTrackFromJson(json.at("voice"));
    state.ambience = AudioTrackFromJson(json.at("ambience"));
    state.pendingMusicLoop = json.at("pendingMusicLoop").get<std::string>();
    state.mainVolume = json.at("mainVolume").get<int>();
    state.musicVolume = json.at("musicVolume").get<int>();
    state.voiceVolume = json.at("voiceVolume").get<int>();
    state.sfxVolume = json.at("sfxVolume").get<int>();
    state.ambienceVolume = json.at("ambienceVolume").get<int>();
    if (const auto channels = json.find("seChannels"); channels != json.end()) {
        if (!channels->is_array()) throw std::invalid_argument("seChannels must be an array");
        for (const auto& channel : *channels) {
            if (!channel.is_object()) throw std::invalid_argument("seChannels entry must be an object");
            state.seChannels.push_back({channel.at("channel").get<int>(),
                                        AudioTrackFromJson(channel.at("track"))});
        }
    }
    return state;
}

Json BacklogToJson(const std::vector<vn::BacklogEntry>& log) {
    Json arr = Json::array();
    for (const auto& e : log) {
        arr.push_back({ { "speaker", e.speaker },
                        { "text", e.text },
                        { "voice", e.voice },
                        { "choice", e.isChoice },
                        { "sourceId", e.sourceId },
                        { "operationId", e.operationId },
                        { "sequence", e.sequence } });
        // Only an [extend] line writes it, so other saves keep their bytes.
        if (e.continues) arr.back()["continues"] = true;
    }
    return arr;
}

std::vector<vn::BacklogEntry> BacklogFromJson(const Json& arr) {
    std::vector<vn::BacklogEntry> out;
    if (!arr.is_array()) return out;
    for (const auto& j : arr) {
        out.push_back(vn::BacklogEntry{ j.value("speaker", std::string{}),
                                        j.value("text", std::string{}),
                                        j.value("voice", std::string{}),
                                        j.value("choice", false),
                                        j.value("sourceId", std::string{}),
                                        j.value("operationId", std::string{}),
                                        j.value("sequence", std::uint64_t{0}),
                                        j.value("continues", false) });
    }
    return out;
}
}

void SaveSystem::Configure(const std::string& directory, const crypto::Key* key,
                           const std::span<const crypto::Key> fallbackKeys) {
    m_dir = directory;
    m_encrypt = key != nullptr;
    m_fallbackKeys.assign(fallbackKeys.begin(), fallbackKeys.end());
    if (key) {
        m_key = *key;
    }
}

std::string SaveSystem::SlotPath(int slot) const {
    // Negative slots are reserved for the automatic save.
    const std::string file = slot < 0 ? "autosave.pxsav"
                                      : "save_" + std::to_string(slot) + ".pxsav";
    return PathToUtf8(PathFromUtf8(m_dir) / file);
}

bool SaveSystem::Save(int slot, const SaveSnapshot& s) {
    const std::string path = SlotPath(slot);
    ReplacedFile replaced = ReplacedFile::Check;
    if (std::filesystem::exists(PathFromUtf8(path))) {
        auto existing = LoadJsonWithFallback(
            path, m_encrypt ? &m_key : nullptr, m_fallbackKeys);
        if (!existing.Loaded() ||
            !ParseSaveEnvelope(existing.value->dump(), path)) {
            SaveLoadError(
                path,
                "Existing save is unreadable; refusing to overwrite its only copy");
            return false;
        }
        // A damaged file whose previous generation read is backed up by the
        // write itself.
        if (existing.previousGeneration) replaced = ReplacedFile::Unreadable;
        else if (existing.UsedFallback() && !BackupPersistenceFile(path)) return false;
        else replaced = ReplacedFile::Readable;
    }
    const auto text = SerializeSaveEnvelope(s, path);
    return text && SaveJsonText(path, *text, m_encrypt ? &m_key : nullptr, replaced);
}

std::optional<std::string> SerializeSaveEnvelope(const SaveSnapshot& s,
                                                 const std::string_view diagnosticPath) {
    Json j;
    try {
    if (s.engineVersion.empty() || s.gameId.empty() ||
        s.packageFingerprint.empty() || s.contentVersion.empty() ||
        s.anchor.runtimeDocumentId.empty() || s.anchor.sourceId.empty() ||
        s.anchor.operationId.empty()) {
        SaveLoadError(std::string(diagnosticPath),
                      "Save identity or stable execution anchor is missing");
        return std::nullopt;
    }
    j["format"] = kSaveFormat;
    j["schemaRevision"] = kSaveSchemaRevision;
    j["engineVersion"] = s.engineVersion;
    j["gameId"] = s.gameId;
    j["packageFingerprint"] = s.packageFingerprint;
    j["contentVersion"] = s.contentVersion;
    j["saveVersion"] = s.saveVersion;
    j["anchor"] = {{"runtimeDocumentId", s.anchor.runtimeDocumentId},
                   {"sourceId", s.anchor.sourceId},
                   {"operationId", s.anchor.operationId}};
    Json state;
    state["scriptPath"] = s.scriptPath;
    state["pc"] = s.pc;
    state["chapter"] = s.chapter;
    state["bgmPath"] = s.bgmPath;
    state["stage"] = StageToJson(s.stage);
    state["audio"] = AudioToJson(s.audio);
    state["variables"] = s.variables;
    Json typedVariables = Json::object();
    for (const auto& [name, value] : s.typedVariables)
        typedVariables[name] = RuntimeValueToJson(value, 0);
    state["values"] = std::move(typedVariables);
    state["vm"] = VMStateToJson(s.vm);
    state["dialogue"] = DialogueWithRevealToJson(s.dialogue);
    state["routes"] = RouteStateToJson(s.routes);
    state["timelines"] = TimelinesToJson(s.timelines);
    state["animationClips"] = AnimationClipsToJson(s.animationClips);
    state["scriptPending"] = ScriptPendingToJson(s.scriptPending);
    state["scriptActions"] = ScriptActionsToJson(s.scriptActions);
    state["extensionState"] = ExtensionStateToJson(s.extensionState);
    state["ui"] = UIRuntimeStateToJson(s.ui);
    state["backlog"] = BacklogToJson(s.backlog);
    state["nvlMode"] = s.nvlMode;
    if (s.storyAuto)
        state["storyAuto"] = {{"speedMs", s.storyAutoSpeedMs}, {"waitMs", s.storyAutoWaitMs},
                              {"locked", s.storyAutoLocked}};
    if (s.skipDisabled) state["skipDisabled"] = true;
    state["nvlLines"] = BacklogToJson(s.nvlLines);
    state["timestamp"] = s.timestamp;
    state["playtimeMs"] = s.playtimeMs;
    if (!s.thumbnailPng.empty()) {
        state["thumb"] = Base64Encode(s.thumbnailPng);
    }
    if (!s.comment.empty()) state["comment"] = s.comment;
    j["state"] = std::move(state);
    j["integrityHash"] = crypto::Sha256Hex(j.dump());
    return j.dump();
    } catch (const std::exception& error) {
        SaveLoadError(std::string(diagnosticPath), "Save contains unsupported runtime state",
                      error.what());
        return std::nullopt;
    }
}

std::optional<SaveSnapshot> ParseSaveEnvelope(
    const std::string_view text, const std::string_view sourcePath) {
    constexpr std::size_t kMaxSaveEnvelopeBytes = 64u * 1024u * 1024u;
    const std::string path(sourcePath);
    if (text.empty() || text.size() > kMaxSaveEnvelopeBytes) {
        SaveLoadError(path, "Save envelope has an invalid or excessive size");
        return std::nullopt;
    }
    const auto parsed = ParsePersistenceJson(text);
    if (!parsed) {
        SaveLoadError(path, "Save envelope is not valid JSON");
        return std::nullopt;
    }
    try {
        const Json& j = *parsed;
        if(!HasSupportedHeader(j)){SaveLoadError(path,"Unsupported or corrupt save schema");return std::nullopt;}
        if (!j.contains("integrityHash") || !j["integrityHash"].is_string() ||
            !j.contains("state") || !j["state"].is_object() ||
            !j.contains("anchor") || !j["anchor"].is_object()) {
            SaveLoadError(path, "Save envelope is incomplete");
            return std::nullopt;
        }
        Json authenticated = j;
        const std::string expectedHash = authenticated["integrityHash"].get<std::string>();
        authenticated.erase("integrityHash");
        if (expectedHash.empty() ||
            crypto::Sha256Hex(authenticated.dump()) != expectedHash) {
            SaveLoadError(path, "Save integrity verification failed");
            return std::nullopt;
        }
        const Json& payload = j["state"];
        const Json& anchor = j["anchor"];
        SaveSnapshot s;
        s.engineVersion = j.value("engineVersion", std::string{});
        s.gameId = j.value("gameId", std::string{});
        s.packageFingerprint = j.value("packageFingerprint", std::string{});
        s.contentVersion = j.value("contentVersion", std::string{});
        s.saveVersion = IntegerField<std::uint32_t>(j, "saveVersion");
        s.anchor.runtimeDocumentId = anchor.value("runtimeDocumentId", std::string{});
        s.anchor.sourceId = anchor.value("sourceId", std::string{});
        s.anchor.operationId = anchor.value("operationId", std::string{});
        if (s.engineVersion.empty() || s.gameId.empty() ||
            s.packageFingerprint.empty() || s.contentVersion.empty() ||
            s.saveVersion == 0 || s.anchor.runtimeDocumentId.empty() ||
            s.anchor.sourceId.empty() || s.anchor.operationId.empty()) {
            SaveLoadError(path, "Save identity or stable execution anchor is invalid");
            return std::nullopt;
        }
        s.scriptPath = payload.value("scriptPath", std::string{});
        s.pc = IntegerField<int>(payload, "pc");
        s.chapter = payload.value("chapter", std::string{});
        s.bgmPath = payload.value("bgmPath", std::string{});
        s.nvlMode = payload.value("nvlMode", false);
        if (const auto story = payload.find("storyAuto");
            story != payload.end() && story->is_object()) {
            s.storyAuto = true;
            s.storyAutoSpeedMs = std::clamp(story->value("speedMs", -1), -1, 1000);
            s.storyAutoWaitMs = std::clamp(story->value("waitMs", -1), -1, 60'000);
            s.storyAutoLocked = story->value("locked", false);
        }
        s.skipDisabled = payload.value("skipDisabled", false);
        s.nvlLines = BacklogFromJson(payload.value("nvlLines", Json::array()));
        if (payload.contains("variables")) {
            if(!payload["variables"].is_object()){SaveLoadError(path,"Save variables field must be an object");return std::nullopt;}
            for (auto it = payload["variables"].begin(); it != payload["variables"].end(); ++it) {
                if(!it.value().is_number_integer()){SaveLoadError(path,"Save variable values must be integers",it.key());return std::nullopt;}
                s.variables[it.key()] = IntegerField<int>(payload["variables"], it.key().c_str());
            }
        }
        if (!payload.contains("values") || !payload["values"].is_object() ||
            payload["values"].size() > kMaxSaveCollectionItems) {
            SaveLoadError(path, "Save values field must be a bounded object");
            return std::nullopt;
        }
        for (auto value = payload["values"].begin(); value != payload["values"].end(); ++value)
            s.typedVariables.emplace(value.key(), RuntimeValueFromJson(value.value(), 0));
        if (!payload.contains("vm") || !payload.contains("dialogue") || !payload.contains("routes") ||
            !payload.contains("timelines") || !payload.contains("animationClips") || !payload.contains("stage") || !payload.contains("audio") ||
            !payload.contains("scriptPending") || !payload.contains("scriptActions") ||
            (!payload.contains("ui") && !payload.contains("behavior"))) {
            SaveLoadError(path, "Save is missing exact runtime state");
            return std::nullopt;
        }
        s.vm = VMStateFromJson(payload["vm"]);
        s.stage = StageFromJson(payload["stage"]);
        s.audio = AudioFromJson(payload["audio"]);
        s.dialogue = DialogueFromJson(payload["dialogue"]);
        s.routes = RouteStateFromJson(payload["routes"]);
        s.timelines = TimelinesFromJson(payload["timelines"]);
        s.animationClips = AnimationClipsFromJson(payload["animationClips"]);
        s.scriptPending = ScriptPendingFromJson(payload["scriptPending"]);
        s.scriptActions = ScriptActionsFromJson(payload["scriptActions"]);
        s.extensionState = ExtensionStateFromJson(
            payload.value("extensionState", Json::array()));
        if(payload.contains("ui"))s.ui=UIRuntimeStateFromJson(payload["ui"]);
        else s.ui.behavior=BehaviorStateFromJson(payload["behavior"]);
        s.backlog = BacklogFromJson(payload.value("backlog", Json::array()));
        s.timestamp = IntegerField<std::uint64_t>(payload, "timestamp");
        s.playtimeMs = IntegerField<std::uint64_t>(payload, "playtimeMs");
        if (payload.contains("thumb")) {
            if(!payload["thumb"].is_string()){SaveLoadError(path,"Save thumbnail must be a string");return std::nullopt;}
            s.thumbnailPng = Base64Decode(payload["thumb"].get<std::string>());
        }
        s.comment = payload.value("comment", std::string{});
        return s;
    } catch(const Json::exception& error) {
        SaveLoadError(path,"Save payload has invalid field types",error.what());
        return std::nullopt;
    } catch(const std::exception& error) {
        SaveLoadError(path,"Save payload is invalid",error.what());
        return std::nullopt;
    }
}

std::optional<SaveSnapshot> SaveSystem::Load(int slot) const {
    auto loaded = LoadJsonWithFallback(
        SlotPath(slot), m_encrypt ? &m_key : nullptr, m_fallbackKeys);
    if (!loaded.Loaded()) return std::nullopt;
    auto snapshot = ParseSaveEnvelope(loaded.value->dump(), SlotPath(slot));
    if (snapshot) snapshot->fromPreviousGeneration = loaded.previousGeneration;
    return snapshot;
}

SlotInfo SaveSystem::Peek(int slot) const {
    SlotInfo info;
    auto loaded = LoadJsonWithFallback(
        SlotPath(slot), m_encrypt ? &m_key : nullptr, m_fallbackKeys);
    if (!loaded.Loaded()) {
        return info;
    }
    const Json& j = *loaded.value;
    const std::string path=SlotPath(slot);
    try {
        if(!HasSupportedHeader(j)){SaveLoadError(path,"Unsupported or corrupt save schema");return info;}
        if (!j.contains("integrityHash") || !j["integrityHash"].is_string() ||
            !j.contains("state") || !j["state"].is_object()) {
            SaveLoadError(path, "Save envelope is incomplete");
            return info;
        }
        Json authenticated = j;
        const std::string expectedHash = authenticated["integrityHash"].get<std::string>();
        authenticated.erase("integrityHash");
        if (crypto::Sha256Hex(authenticated.dump()) != expectedHash) {
            SaveLoadError(path, "Save integrity verification failed");
            return info;
        }
        const Json& payload = j["state"];
        info.chapter = payload.value("chapter", std::string{});
        info.timestamp = IntegerField<std::uint64_t>(payload, "timestamp");
        if (payload.contains("thumb")) {
            if(!payload["thumb"].is_string()){SaveLoadError(path,"Save thumbnail must be a string");return info;}
            info.thumbnailPng = Base64Decode(payload["thumb"].get<std::string>());
        }
        info.comment = payload.value("comment", std::string{});
        info.previousGeneration = loaded.previousGeneration;
        info.exists = true;
    } catch(const std::exception& error) {
        SaveLoadError(path,"Save metadata has invalid field types",error.what());
    }
    return info;
}

std::vector<SlotInfo> SaveSystem::List(int count) const {
    std::vector<SlotInfo> out;
    out.reserve(count);
    for (int i = 0; i < count; ++i) {
        out.push_back(Peek(i));
    }
    return out;
}

bool SaveSystem::Delete(int slot) {
    const auto path = PathFromUtf8(SlotPath(slot));
    std::error_code ec;
    const bool removed = std::filesystem::remove(path, ec);
    if (!removed) return false;
    // A previous generation left behind by a failed removal is never loaded
    // without its file, and the next write to the slot clears it.
    std::filesystem::remove(PreviousGenerationPath(path), ec);
    (void)io::AtomicFile::SyncDirectory(path.parent_path());
    return true;
}

// A copy goes through the ordinary write, so the target keeps what it held
// before as its previous generation and the source may have loaded from its
// own previous generation.
bool SaveSystem::Copy(const int from, const int to) {
    if (from == to) return false;
    const std::string source = SlotPath(from);
    auto loaded = LoadJsonWithFallback(source, m_encrypt ? &m_key : nullptr, m_fallbackKeys);
    if (!loaded.Loaded() || !ParseSaveEnvelope(loaded.value->dump(), source)) return false;
    if (!SaveJson(SlotPath(to), *loaded.value, m_encrypt ? &m_key : nullptr)) {
        SaveLoadError(SlotPath(to), "Could not copy the save");
        return false;
    }
    return true;
}

namespace {
// Exchanges two existing files through a temporary name; on failure the undo
// puts both back.
std::error_code SwapFiles(const std::filesystem::path& first,
                          const std::filesystem::path& second) {
    std::error_code ec;
    auto parked = second;
    parked += ".swap";
    std::filesystem::rename(second, parked, ec);
    if (ec) return ec;
    std::filesystem::rename(first, second, ec);
    if (ec) {
        std::error_code undo;
        std::filesystem::rename(parked, second, undo);
        return ec;
    }
    std::filesystem::rename(parked, first, ec);
    if (ec) {
        std::error_code undo;
        std::filesystem::rename(second, first, undo);
        std::filesystem::rename(parked, second, undo);
    }
    return ec;
}
}  // namespace

// Saves do not record their slot, so a move is a file operation and the
// bytes stay exactly as written. A move into an empty slot takes the save's
// previous generation along; an occupied `to` swaps places with `from`, and
// the two previous generations are dropped first, so no step of the swap can
// leave a save beside the other one's previous generation.
bool SaveSystem::Move(const int from, const int to) {
    const SlotInfo moved = Peek(from);
    if (from == to || !moved.exists) return false;
    const auto source = PathFromUtf8(SlotPath(from));
    const auto target = PathFromUtf8(SlotPath(to));
    std::error_code ec;
    const bool occupied = std::filesystem::exists(target, ec);
    if (ec) {
        SaveLoadError(SlotPath(to), "Could not move the save", ec.message());
        return false;
    }
    if (occupied && (moved.previousGeneration || Peek(to).previousGeneration)) {
        // Its previous generation is all that reads of a damaged save.
        SaveLoadError(SlotPath(to), "A damaged save cannot swap places; save over it first");
        return false;
    }
    std::filesystem::remove(PreviousGenerationPath(target), ec);
    if (occupied) {
        std::filesystem::remove(PreviousGenerationPath(source), ec);
        if (const auto error = SwapFiles(source, target)) {
            SaveLoadError(SlotPath(to), "Could not swap the saves", error.message());
            return false;
        }
    } else {
        std::filesystem::rename(source, target, ec);
        if (ec) {
            SaveLoadError(SlotPath(to), "Could not move the save", ec.message());
            return false;
        }
        // Moved after the save: a previous generation left behind without its
        // file is never loaded.
        if (std::filesystem::exists(PreviousGenerationPath(source), ec))
            std::filesystem::rename(PreviousGenerationPath(source), PreviousGenerationPath(target), ec);
    }
    (void)io::AtomicFile::SyncDirectory(target.parent_path());
    return true;
}

// Edits the envelope itself, so no other field passes through a reload.
bool SaveSystem::SetComment(const int slot, const std::string& comment) {
    const std::string path = SlotPath(slot);
    auto loaded = LoadJsonWithFallback(path, m_encrypt ? &m_key : nullptr, m_fallbackKeys);
    if (!loaded.Loaded() || !ParseSaveEnvelope(loaded.value->dump(), path)) return false;
    const ReplacedFile replaced =
        loaded.previousGeneration ? ReplacedFile::Unreadable : ReplacedFile::Readable;
    if (!loaded.previousGeneration && loaded.UsedFallback() && !BackupPersistenceFile(path))
        return false;
    Json j = std::move(*loaded.value);
    if (comment.empty()) j["state"].erase("comment");
    else j["state"]["comment"] = comment;
    j.erase("integrityHash");
    j["integrityHash"] = crypto::Sha256Hex(j.dump());
    return SaveJson(path, j, m_encrypt ? &m_key : nullptr, replaced);
}

}
