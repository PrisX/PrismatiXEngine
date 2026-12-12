#include "Engine/Session/StoryDebugger.h"

#include "Engine/Session/RuntimeSession.h"
#include "Engine/VN/Expression/Expression.h"
#include "Engine/VN/Runtime/Program.h"
#include "Engine/VN/Runtime/VM.h"
#include "Engine/VN/Runtime/VariableStore.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <utility>

namespace px::debug {
namespace {

using Json = nlohmann::json;

Json Failure(const std::string& command, std::string code, std::string message, std::string fix) {
    return {{"ok", false},
            {"command", command},
            {"error", {{"code", std::move(code)}, {"message", std::move(message)}, {"fix", std::move(fix)}}}};
}

Json Success(const std::string& command, Json fields = Json::object()) {
    fields["ok"] = true;
    fields["command"] = command;
    return fields;
}

std::string_view StateName(const vn::VMState state) {
    switch (state) {
        case vn::VMState::Idle: return "idle";
        case vn::VMState::Running: return "running";
        case vn::VMState::WaitingClick: return "waitingClick";
        case vn::VMState::WaitingChoice: return "waitingChoice";
        case vn::VMState::WaitingTimer: return "waitingTimer";
        case vn::VMState::WaitingVideo: return "waitingVideo";
        case vn::VMState::WaitingExternal: return "waitingExternal";
        case vn::VMState::Paused: return "paused";
        case vn::VMState::Finished: return "finished";
    }
    return "unknown";
}

// What an author calls a value's type.
std::string_view TypeName(const Variant& value) {
    switch (value.Type()) {
        case VariantType::Null: return "null";
        case VariantType::Bool: return "boolean";
        case VariantType::Integer: return "integer";
        case VariantType::Number: return "number";
        case VariantType::String: return "text";
        case VariantType::Array: return "list";
        case VariantType::Object: return "table";
        default: return "value";
    }
}

Json ValueJson(const Variant& value, const int depth = 0) {
    if (depth > 32) return nullptr;
    switch (value.Type()) {
        case VariantType::Null: return nullptr;
        case VariantType::Bool: return *value.TryGet<bool>();
        case VariantType::Integer: return *value.TryGet<std::int64_t>();
        case VariantType::Number: {
            const double number = *value.TryGet<double>();
            return std::isfinite(number) ? Json(number) : Json(nullptr);
        }
        case VariantType::String: return *value.TryGet<std::string>();
        case VariantType::ResourceRef: return value.TryGet<ResourceRefValue>()->lastKnownPath;
        case VariantType::Array: {
            Json items = Json::array();
            for (const auto& item : *value.AsArray()) items.push_back(ValueJson(item, depth + 1));
            return items;
        }
        case VariantType::Object: {
            Json fields = Json::object();
            for (const auto& [name, item] : *value.AsObject()) fields[name] = ValueJson(item, depth + 1);
            return fields;
        }
        default: return nullptr;
    }
}

std::optional<Variant> JsonValue(const Json& json, const int depth = 0) {
    if (depth > 32) return std::nullopt;
    if (json.is_null()) return Variant();
    if (json.is_boolean()) return Variant(json.get<bool>());
    if (json.is_number_integer()) return Variant(json.get<std::int64_t>());
    if (json.is_number()) {
        const double number = json.get<double>();
        return std::isfinite(number) ? std::optional<Variant>(Variant(number)) : std::nullopt;
    }
    if (json.is_string()) return Variant(json.get<std::string>());
    if (json.is_array()) {
        VariantArray items;
        for (const auto& item : json) {
            auto converted = JsonValue(item, depth + 1);
            if (!converted) return std::nullopt;
            items.push_back(std::move(*converted));
        }
        return Variant(std::move(items));
    }
    if (json.is_object()) {
        VariantObject fields;
        for (auto item = json.begin(); item != json.end(); ++item) {
            auto converted = JsonValue(item.value(), depth + 1);
            if (!converted) return std::nullopt;
            fields.emplace(item.key(), std::move(*converted));
        }
        return Variant(std::move(fields));
    }
    return std::nullopt;
}

// A value's type in a sentence: "gold holds a whole number, not text".
std::string_view Described(const Variant& value) {
    switch (value.Type()) {
        case VariantType::Null: return "nothing";
        case VariantType::Bool: return "true or false";
        case VariantType::Integer: return "a whole number";
        case VariantType::Number: return "a number";
        case VariantType::String: return "text";
        case VariantType::Array: return "a list";
        case VariantType::Object: return "a table";
        default: return "a value";
    }
}

bool IsName(const std::string_view text) {
    if (text.empty() || text.size() > 256) return false;
    return std::ranges::none_of(text, [](const unsigned char c) {
        return c <= ' ' || c == '"' || c == '\'' || c == '(' || c == ')' || c == '+' || c == '-' || c == '*' ||
               c == '/' || c == '%' || c == '<' || c == '>' || c == '=' || c == '!' || c == '&' || c == '|' ||
               c == ',' || c == '[' || c == ']' || c == '{' || c == '}';
    });
}

// An expression from a request: {"expression": "gold > 3", "encoded": <the
// Authoring SDK's compiled form>} (storyDebugExpression), or a variable's
// bare name. Empty pointer and a reason when it is neither.
std::shared_ptr<const vn::Expression> Compile(const Json& request, const char* textKey, const char* encodedKey,
                                              std::string& error) {
    const auto encoded = request.find(encodedKey);
    if (encoded != request.end() && !encoded->is_null()) {
        const Json document = encoded->is_string() ? Json::parse(encoded->get<std::string>(), nullptr, false) : *encoded;
        const auto value = document.is_object() ? JsonValue(document) : std::nullopt;
        auto expression = value ? vn::ExpressionFromValue(*value)
                                : Result<vn::Expression>::Failure(std::vector<diag::Diagnostic>{});
        if (!expression) {
            error = "The compiled expression is not one the engine reads";
            return {};
        }
        return std::make_shared<const vn::Expression>(expression.TakeValue());
    }
    const auto text = request.find(textKey);
    if (text == request.end() || !text->is_string()) {
        error = "No expression";
        return {};
    }
    std::string name = text->get<std::string>();
    while (!name.empty() && name.front() == ' ') name.erase(name.begin());
    while (!name.empty() && name.back() == ' ') name.pop_back();
    if (!IsName(name)) {
        error = "Only a variable's name can be sent as text; send a calculation compiled (storyDebugExpression)";
        return {};
    }
    return std::make_shared<const vn::Expression>(vn::Expression::Variable(std::move(name)));
}

std::string ScopeName(const vn::VariableScope scope) {
    switch (scope) {
        case vn::VariableScope::Profile: return "profile";
        case vn::VariableScope::Session: return "game";
        case vn::VariableScope::Temporary: return "temporary";
        case vn::VariableScope::Local: return "local";
    }
    return "game";
}

// Variables the engine keeps for itself ([for] loops).
bool Internal(const std::string& name) { return name.starts_with("pxfor."); }

// The identity of the macro call that frame `index` of `count` stands for:
// a command's operations take the call's identity plus /m<line> per level.
std::string MacroCall(const std::string& sourceId, const std::size_t index, const std::size_t count) {
    std::vector<std::size_t> segments;
    for (std::size_t at = sourceId.find("/m"); at != std::string::npos; at = sourceId.find("/m", at + 2)) {
        std::size_t end = at + 2;
        while (end < sourceId.size() && sourceId[end] >= '0' && sourceId[end] <= '9') ++end;
        if (end > at + 2 && (end == sourceId.size() || sourceId[end] == '/')) segments.push_back(at);
    }
    if (segments.size() < count) return sourceId + "#" + std::to_string(index);
    return sourceId.substr(0, segments[segments.size() - count + index]);
}

bool SamePlace(const StoryDebugger::Frame& left, const StoryDebugger::Frame& right) {
    return left.identity == right.identity && left.line == right.line && left.file == right.file;
}

}  // namespace

StoryDebugger::StoryDebugger() = default;

StoryDebugger::StoryDebugger(RuntimeSession& session) { Attach(&session); }

StoryDebugger::~StoryDebugger() {
    if (!m_session) return;
    Session().VM().SetDebugStopHook({});
    if (m_stop && Session().VM().State() == vn::VMState::Paused) Session().VM().DebugContinue();
}

void StoryDebugger::ResetSessionState() {
    m_stop.reset();
    m_step = StepMode::None;
    m_stepFrom.clear();
    m_pauseRequested = false;
    m_lastHits.clear();
    m_ended = false;
    m_mapProgram.reset();
    m_mapFromFile = false;
    m_indexed.reset();
    m_operationIndex.clear();
    m_linesIndexed.reset();
    m_codeLines.clear();
    m_bound.reset();
}

void StoryDebugger::SessionGone() {
    m_session = nullptr;
    ResetSessionState();
    for (auto& breakpoint : m_breakpoints) Bind(breakpoint);
}

void StoryDebugger::Attach(RuntimeSession* session) {
    if (m_session) m_session->VM().SetDebugStopHook({});
    m_session = session;
    ResetSessionState();
    if (!m_session) {
        for (auto& breakpoint : m_breakpoints) Bind(breakpoint);
        return;
    }
    m_session->VM().SetDebugStopHook([this](const int pc) { return OnCommand(pc); }, [this] { SessionGone(); });
    BindIfProgramChanged();
}

bool StoryDebugger::Paused() const {
    return m_session && m_stop.has_value() && Session().VM().State() == vn::VMState::Paused;
}

void StoryDebugger::SetSourceMapFile(std::string path) { m_sourceMapFile = std::move(path); }

void StoryDebugger::EnsureSourceMap() {
    if (!m_session) return;
    // A map from a file follows the program: a new apply brings a new map.
    const auto& program = Session().VM().SharedProgram();
    if (m_sourceMapFile.empty() || (Session().HasSourceMap() && m_mapProgram == program)) return;
    if (Session().HasSourceMap() && !m_mapFromFile) return;
    if (!Session().Files().Exists(m_sourceMapFile)) return;
    if (Session().LoadSourceMap(m_sourceMapFile)) {
        m_mapProgram = program;
        m_mapFromFile = true;
    }
}

std::vector<nlohmann::json> StoryDebugger::TakeEvents() { return std::exchange(m_events, {}); }

void StoryDebugger::Poll() {
    if (!m_session) return;
    BindIfProgramChanged();
    const auto state = Session().VM().State();
    if (state == vn::VMState::Finished && !m_ended) {
        m_ended = true;
        m_stop.reset();
        m_step = StepMode::None;
        m_events.push_back({{"event", "ended"}});
    } else if (state != vn::VMState::Finished) {
        m_ended = false;
    }
    // Resumed by the host (a seek, a new apply): the stop is over.
    if (m_stop && state != vn::VMState::Paused) m_stop.reset();
}

int StoryDebugger::IndexOf(const std::string& operationId) {
    const auto& program = Session().VM().SharedProgram();
    if (m_indexed != program) {
        m_operationIndex.clear();
        for (std::size_t index = 0; index < program->code.size(); ++index)
            m_operationIndex.emplace(program->code[index].operationId, static_cast<int>(index));
        m_indexed = program;
    }
    const auto found = m_operationIndex.find(operationId);
    return found == m_operationIndex.end() ? -1 : found->second;
}

// Outermost first: for each subroutine level the scene or subroutine and the
// command bodies the operation it stands at runs in.
std::vector<StoryDebugger::Frame> StoryDebugger::Stack(const int operationIndex) {
    EnsureSourceMap();
    auto& vm = Session().VM();
    const auto& program = vm.CurrentProgram();
    std::vector<Frame> frames;
    const std::size_t depth = vm.CallDepth();
    std::string identity = "story";
    for (std::size_t level = 0; level <= depth; ++level) {
        if (level > 0) identity += "/" + vm.CallOperationIdAt(level - 1);
        const int index = level < depth ? IndexOf(vm.CallOperationIdAt(level)) : operationIndex;
        const vn::Command* command = index >= 0 && index < static_cast<int>(program.code.size())
                                         ? &program.code[static_cast<std::size_t>(index)]
                                         : nullptr;
        const auto* mapping = command ? Session().SourceMapping(command->operationId) : nullptr;
        Frame frame;
        frame.kind = level == 0 ? "scene" : "subroutine";
        frame.file = mapping ? mapping->sourceUri : vm.CurrentScript();
        frame.line = mapping ? static_cast<int>(mapping->startLine) : command ? command->line : 0;
        frame.identity = identity;
        frame.operationIndex = index;
        frame.level = level;
        frames.push_back(frame);
        if (!mapping) continue;
        for (std::size_t at = 0; at < mapping->macroFrames.size(); ++at) {
            const auto& macro = mapping->macroFrames[at];
            Frame inner;
            inner.kind = "command";
            inner.name = macro.name;
            inner.file = macro.sourceUri;
            inner.line = static_cast<int>(macro.line);
            inner.identity = identity + "#" + MacroCall(command->sourceId, at, mapping->macroFrames.size());
            inner.operationIndex = index;
            inner.level = level;
            frames.push_back(std::move(inner));
        }
    }
    return frames;
}

namespace {

enum class LabelKind : std::uint8_t { Authored, SceneStart, Internal };

// What a label of the running program is to the author. A project build
// renames every label (pxscene.label.<hash>) and keeps the authored spelling
// as its "alias" ("*價格 個數=1" gives 價格, "*scene:label" gives label); the
// start of each scene is pxscene.entry.<hash>; branches, loops and choices
// have labels of the engine's own that no author wrote.
std::pair<LabelKind, std::string> DescribeLabel(const vn::Command& label) {
    const auto shortName = [](std::string name) {
        if (const auto space = name.find_first_of(" \t"); space != std::string::npos) name.erase(space);
        if (const auto colon = name.rfind(':'); colon != std::string::npos) name.erase(0, colon + 1);
        if (name.starts_with('@')) name.erase(0, 1);
        return name;
    };
    if (std::string alias = label.Get("alias"); !alias.empty()) return {LabelKind::Authored, shortName(alias)};
    std::string name = label.Get("name");
    if (name.starts_with('@')) name.erase(0, 1);
    if (name.starts_with("pxscene.entry.")) return {LabelKind::SceneStart, {}};
    for (const std::string_view prefix : {"pxscene.", "pxloop.", "pxchoice.", "pxfor.", "if-true-", "if-else-",
                                          "if-end-"})
        if (name.starts_with(prefix)) return {LabelKind::Internal, {}};
    if (name == "document-end") return {LabelKind::Internal, {}};
    return {LabelKind::Authored, shortName(name)};
}

// A scene's name when the story stands before its first label: its file's.
std::string SceneName(const std::string& file) {
    std::string name = file.substr(file.find_last_of("/\\") + 1);
    if (const auto dot = name.rfind('.'); dot != std::string::npos && dot > 0) name.erase(dot);
    return name;
}

}  // namespace

// Scene and subroutine names as the author wrote them: the label a
// subroutine was called by, else the nearest label above that the author
// wrote, else the scene's file.
void StoryDebugger::Name(std::vector<Frame>& frames) {
    auto& vm = Session().VM();
    const auto& program = vm.CurrentProgram();
    for (auto& frame : frames) {
        if (frame.kind == "command" || !frame.name.empty()) continue;
        if (frame.kind == "subroutine" && frame.level > 0 && frame.level <= vm.CallDepth()) {
            const int call = IndexOf(vm.CallOperationIdAt(frame.level - 1));
            if (call >= 0) {
                const auto& command = program.code[static_cast<std::size_t>(call)];
                const std::string target = command.Get("target", command.Get("name"));
                const int label = target.empty() ? -1 : program.LabelIndex(target);
                if (label >= 0) {
                    auto [kind, name] = DescribeLabel(program.code[static_cast<std::size_t>(label)]);
                    if (kind == LabelKind::Authored) {
                        frame.name = std::move(name);
                        continue;
                    }
                }
            }
        }
        for (int index = std::min(frame.operationIndex, static_cast<int>(program.code.size()) - 1); index >= 0;
             --index) {
            const auto& command = program.code[static_cast<std::size_t>(index)];
            if (command.type != "label") continue;
            auto [kind, name] = DescribeLabel(command);
            if (kind == LabelKind::Internal) continue;
            frame.name = kind == LabelKind::Authored ? std::move(name) : SceneName(frame.file);
            break;
        }
        if (frame.name.empty()) frame.name = SceneName(frame.file);
    }
}

void StoryDebugger::IndexLines() {
    EnsureSourceMap();
    const auto& program = Session().VM().SharedProgram();
    if (m_linesIndexed == program) return;
    m_codeLines.clear();
    for (const auto& command : program->code) {
        // A label is where lines start, not a line that runs: a breakpoint on
        // one stops on the line after it.
        if (command.type == "label") continue;
        const auto* mapping = Session().SourceMapping(command.operationId);
        if (!mapping) continue;
        m_codeLines[mapping->sourceUri].push_back(static_cast<int>(mapping->startLine));
        for (const auto& macro : mapping->macroFrames)
            m_codeLines[macro.sourceUri].push_back(static_cast<int>(macro.line));
    }
    for (auto& [file, lines] : m_codeLines) {
        std::ranges::sort(lines);
        lines.erase(std::unique(lines.begin(), lines.end()), lines.end());
    }
    m_linesIndexed = program;
}

std::optional<std::pair<int, std::size_t>> StoryDebugger::MatchBreakpoints(const vn::Command& command,
                                                                          const std::vector<Frame>& frames) {
    // Breakpoints: the innermost frame on a breakpoint's line, once per
    // arrival there (the rest of that line's operations, and of a command
    // called on it, go on).
    std::set<std::string> matched;
    std::optional<std::pair<int, std::size_t>> hit;
    for (std::size_t level = frames.size(); level-- > 0;) {
        for (const auto& breakpoint : m_breakpoints) {
            if (!breakpoint.verified) continue;
            const bool here = breakpoint.sourceId.empty()
                                  ? frames[level].file == breakpoint.file && frames[level].line == breakpoint.line
                                  : level + 1 == frames.size() &&
                                        (command.sourceId == breakpoint.sourceId ||
                                         command.sourceId.starts_with(breakpoint.sourceId + "/m"));
            if (!here) continue;
            if (breakpoint.condition) {
                const auto result = Session().Variables().Evaluate(*breakpoint.condition);
                const bool* yes = result ? result.Value().TryGet<bool>() : nullptr;
                if (!yes || !*yes) continue;
            }
            const std::string& identity = frames[level].identity;
            const std::string key = std::to_string(breakpoint.id) + "@" +
                                    (breakpoint.sourceId.empty()
                                         ? identity + ":" + std::to_string(frames[level].line)
                                         : identity.substr(0, identity.find('#')));
            matched.insert(key);
            if (!hit && !m_lastHits.contains(key)) hit = std::pair{breakpoint.id, level};
        }
    }
    m_lastHits = std::move(matched);
    return hit;
}

bool StoryDebugger::StopAtOpenedLine(const int openedAt) {
    if (!m_session || m_breakpoints.empty()) return false;
    BindIfProgramChanged();
    auto& vm = Session().VM();
    // Paused: the story stands before the operation at the program counter.
    // The line opened at did not wait ([bg], [show], [set]) and ran on the way
    // there, so it is asked about first, then the operation the story stands
    // before. Otherwise the line has run and waits for the player (a say, a
    // choice).
    const bool notRun = vm.State() == vn::VMState::Paused;
    const int here = notRun ? vm.ProgramCounter() : vm.CurrentOperationIndex();
    const auto& program = vm.CurrentProgram();
    // A [call] opened at has entered its subroutine: the call's line is the
    // outer frame of where the story stands, which the check below covers.
    const std::size_t depth = vm.CallDepth();
    const bool entered = depth > 0 && openedAt >= 0 && IndexOf(vm.CallOperationIdAt(depth - 1)) == openedAt;
    for (const int index : {entered ? -1 : openedAt, here == openedAt ? -1 : here}) {
        if (index < 0 || index >= static_cast<int>(program.code.size())) continue;
        const auto& command = program.code[static_cast<std::size_t>(index)];
        if (command.type == "label") continue;
        auto frames = Stack(index);
        if (frames.empty()) continue;
        m_lastHits.clear();
        const auto hit = MatchBreakpoints(command, frames);
        if (!hit) continue;
        if (!notRun && !vm.DebugPause()) return false;
        StopAt("breakpoint", index, std::move(frames), hit->second, hit->first);
        return true;
    }
    return false;
}

bool StoryDebugger::OnCommand(const int pc) {
    if (m_step == StepMode::None && m_breakpoints.empty() && !m_pauseRequested) return false;
    BindIfProgramChanged();
    const auto& program = Session().VM().CurrentProgram();
    if (pc < 0 || pc >= static_cast<int>(program.code.size())) return false;
    const auto& command = program.code[static_cast<std::size_t>(pc)];
    // Labels are not lines: a step into a [call] stops on the subroutine's
    // first line, not on its *label.
    if (command.type == "label") return false;
    auto frames = Stack(pc);
    if (frames.empty()) return false;

    const auto hit = MatchBreakpoints(command, frames);
    if (hit) {
        StopAt("breakpoint", pc, std::move(frames), hit->second, hit->first);
        return true;
    }
    if (m_pauseRequested) {
        const std::size_t focus = frames.size() - 1;
        StopAt("pause", pc, std::move(frames), focus);
        return true;
    }
    const auto& from = m_stepFrom;
    bool stop = false;
    std::size_t focus = frames.size() - 1;
    switch (m_step) {
        case StepMode::None: break;
        case StepMode::In:
            // The next line, at whatever depth: into a command or a call.
            stop = frames.size() != from.size() || !SamePlace(frames.back(), from.back()) || pc < m_stepIndex;
            break;
        case StepMode::Over: {
            // The next line of the frame the author is in, or wherever the
            // story goes when that frame ends.
            const std::size_t level = m_stepFocus;
            if (frames.size() <= level) stop = true;
            for (std::size_t at = 0; !stop && at < level; ++at) stop = !SamePlace(frames[at], from[at]);
            if (!stop)
                stop = !SamePlace(frames[level], from[level]) || (frames.size() == level + 1 && pc < m_stepIndex);
            focus = std::min(level, frames.size() - 1);
            break;
        }
        case StepMode::Out: {
            // Back in the frame that called this one, on its next line.
            const std::size_t level = m_stepFocus - 1;
            if (frames.size() <= m_stepFocus) stop = true;
            for (std::size_t at = 0; !stop && at <= level; ++at) stop = !SamePlace(frames[at], from[at]);
            focus = std::min(level, frames.size() - 1);
            break;
        }
    }
    if (!stop) return false;
    StopAt("step", pc, std::move(frames), focus);
    return true;
}

void StoryDebugger::StopAt(std::string reason, const int operationIndex, std::vector<Frame> frames,
                           const std::size_t focus, const int breakpoint) {
    Name(frames);
    m_stop = Stop{std::move(reason), operationIndex, std::move(frames), focus, breakpoint};
    m_step = StepMode::None;
    m_pauseRequested = false;
    m_events.push_back(StoppedEvent());
}

Json StoryDebugger::FramesJson() const {
    Json frames = Json::array();
    if (!m_stop) return frames;
    // Innermost first, from the frame the author is in.
    for (std::size_t at = m_stop->focus + 1; at-- > 0;) {
        const auto& frame = m_stop->frames[at];
        Json item{{"index", frames.size()}, {"kind", frame.kind}, {"name", frame.name}, {"file", frame.file},
                  {"line", frame.line}, {"level", frame.level}};
        frames.push_back(std::move(item));
    }
    return frames;
}

Json StoryDebugger::StoppedEvent() const {
    Json event{{"event", "stopped"},
               {"reason", m_stop->reason},
               {"frames", FramesJson()},
               {"watches", WatchesJson()},
               // Deeper frames the author can step into without running anything.
               {"hiddenFrames", m_stop->frames.size() - m_stop->focus - 1}};
    if (m_stop->breakpoint != 0) event["breakpoint"] = m_stop->breakpoint;
    return event;
}

Json StoryDebugger::VariablesJson() const {
    const auto& variables = Session().Variables();
    Json list = Json::array();
    std::vector<std::string> names;
    for (const auto& [name, entry] : variables.Values())
        if (!Internal(name)) names.push_back(name);
    std::ranges::sort(names);
    for (const auto& name : names) {
        const auto& entry = variables.Values().at(name);
        list.push_back({{"name", name}, {"scope", ScopeName(entry.scope)}, {"type", TypeName(entry.value)},
                        {"value", ValueJson(entry.value)}});
    }
    const auto& frames = variables.LocalFrames();
    for (std::size_t level = 0; level < frames.size(); ++level)
        for (const auto& [name, value] : frames[level]) {
            if (Internal(name)) continue;
            list.push_back({{"name", name}, {"scope", "local"}, {"level", level + 1}, {"type", TypeName(value)},
                            {"value", ValueJson(value)}});
        }
    return list;
}

Json StoryDebugger::WatchesJson() const {
    Json results = Json::array();
    for (const auto& watch : m_watches) {
        Json item{{"expression", watch.expression}};
        if (!watch.compiled) {
            item["error"] = watch.error;
        } else if (!m_session) {
            item["error"] = "Worked out once the story runs";
        } else {
            // No random(): a watch never changes what the story draws.
            const auto value = Session().Variables().Evaluate(*watch.compiled);
            if (value) {
                item["value"] = ValueJson(value.Value());
                item["type"] = TypeName(value.Value());
            } else {
                item["error"] = value.Diagnostics().empty() ? std::string("Cannot be worked out here")
                                                            : value.Diagnostics().front().message;
            }
        }
        results.push_back(std::move(item));
    }
    return results;
}

Json StoryDebugger::Resume(const StepMode mode, const std::string& command) {
    auto& vm = Session().VM();
    if (!Paused())
        return Failure(command, "PXDEBUG1101", "The story is not paused", "Pause it, or wait for a breakpoint");
    Stop stop = *m_stop;
    if (mode == StepMode::In && stop.focus + 1 < stop.frames.size()) {
        // Into the command on this line: nothing runs yet.
        m_stop->focus += 1;
        m_stop->reason = "step";
        m_stop->breakpoint = 0;
        m_events.push_back(StoppedEvent());
        return Success(command, {{"running", false}});
    }
    m_step = mode == StepMode::Out && stop.focus == 0 ? StepMode::None : mode;
    m_stepFrom = stop.frames;
    m_stepFocus = stop.focus;
    m_stepIndex = stop.operationIndex;
    m_stop.reset();
    // Stopped on a line that already ran (opened at a line that does not
    // wait): the operation the story stands before is asked about as it runs.
    vm.DebugContinue(stop.operationIndex == vm.ProgramCounter());
    return Success(command, {{"running", !Paused()}});
}

Json StoryDebugger::Pause() {
    auto& vm = Session().VM();
    if (Paused()) return Success("pause", {{"running", false}});
    const auto state = vm.State();
    if (state == vn::VMState::Finished || state == vn::VMState::Idle)
        return Failure("pause", "PXDEBUG1102", "The story is not running", "Start the story, then pause it");
    if (state == vn::VMState::Paused) {
        // Paused by the host (a seek's stop): debug it where it stands.
        auto frames = Stack(vm.ProgramCounter());
        const std::size_t focus = frames.empty() ? 0 : frames.size() - 1;
        StopAt("pause", vm.ProgramCounter(), std::move(frames), focus);
        return Success("pause", {{"running", false}});
    }
    // Waiting for a click, a choice, a timer: stop on the line on screen.
    const int index = vm.CurrentOperationIndex();
    if (!vm.DebugPause() || index < 0) {
        m_pauseRequested = true;
        return Success("pause", {{"running", true}});
    }
    auto frames = Stack(index);
    const std::size_t focus = frames.empty() ? 0 : frames.size() - 1;
    StopAt("pause", index, std::move(frames), focus);
    return Success("pause", {{"running", false}});
}

Json StoryDebugger::Initialize(const Json& request) {
    bool remap = false;
    if (const auto map = request.find("sourceMap"); map != request.end() && !map->is_null()) {
        if (!m_session)
            return Failure("initialize", "PXDEBUG1103", "The story is not loaded yet",
                           "Send the source map once the story is loaded, or give sourceMapPath");
        const std::string text = map->is_string() ? map->get<std::string>() : map->dump();
        if (!Session().SetSourceMapText(text, "debugger"))
            return Failure("initialize", "PXDEBUG1002", "The source map could not be read",
                           "Send the Runtime/main.pxmap the build wrote for this story");
        m_mapFromFile = false;
        m_indexed.reset();
        m_linesIndexed.reset();
        remap = true;
    }
    if (const auto path = request.find("sourceMapPath"); path != request.end() && path->is_string())
        m_sourceMapFile = path->get<std::string>();
    EnsureSourceMap();
    // Lines are known anew: the breakpoints bind to them.
    if (remap) {
        m_bound.reset();
        BindIfProgramChanged();
    }
    return Success("initialize",
                   {{"protocol", kStoryDebugProtocol},
                    {"sourceMap", m_session && Session().HasSourceMap()},
                    {"loaded", m_session && !Session().VM().CurrentProgram().code.empty()},
                    {"capabilities",
                     {{"breakpointsByLine", true},
                      {"breakpointsBySourceId", true},
                      {"pendingBreakpoints", true},
                      {"conditionalBreakpoints", true},
                      {"stepInto", {"command", "subroutine"}},
                      {"setVariable", true},
                      {"watches", true}}}});
}

void StoryDebugger::Bind(Breakpoint& breakpoint) {
    const Json& item = breakpoint.request;
    const bool conditionFailed = !breakpoint.condition && item.is_object() && item.contains("condition");
    breakpoint.verified = false;
    breakpoint.pending = false;
    breakpoint.message.clear();
    breakpoint.file.clear();
    breakpoint.line = 0;
    breakpoint.sourceId.clear();
    breakpoint.requestedLine = 0;
    if (!item.is_object()) {
        breakpoint.message = "A breakpoint is {file, line} or {sourceId}";
        return;
    }
    const auto sourceId = item.find("sourceId");
    const auto file = item.find("file");
    const auto line = item.find("line");
    const bool bySourceId = sourceId != item.end() && sourceId->is_string();
    if (bySourceId) {
        breakpoint.sourceId = sourceId->get<std::string>();
    } else if (file == item.end() || !file->is_string() || line == item.end() || !line->is_number_integer() ||
               line->get<std::int64_t>() < 1 || line->get<std::int64_t>() > 10'000'000) {
        breakpoint.message = "A breakpoint needs a file and a line number from 1";
        return;
    } else {
        breakpoint.file = file->get<std::string>();
        breakpoint.requestedLine = static_cast<int>(line->get<std::int64_t>());
    }
    if (conditionFailed) {
        // The condition's own reason, kept from when it was sent.
        breakpoint.message = breakpoint.conditionError;
        return;
    }
    // Nothing to bind to yet: kept, and bound when the story loads.
    if (!m_session || Session().VM().CurrentProgram().code.empty()) {
        breakpoint.pending = true;
        breakpoint.message = "Waits for the story to load";
        if (!breakpoint.file.empty()) breakpoint.line = breakpoint.requestedLine;
        return;
    }
    IndexLines();
    const auto& program = Session().VM().CurrentProgram();
    if (bySourceId) {
        const auto found = std::ranges::find_if(program.code, [&](const vn::Command& command) {
            return command.type != "label" && (command.sourceId == breakpoint.sourceId ||
                                               command.sourceId.starts_with(breakpoint.sourceId + "/m"));
        });
        if (found == program.code.end()) {
            breakpoint.message = "No line of the running story has this identity";
        } else {
            breakpoint.verified = true;
            if (const auto* mapping = Session().SourceMapping(found->operationId)) {
                breakpoint.file = mapping->sourceUri;
                breakpoint.line = static_cast<int>(mapping->startLine);
            }
        }
        return;
    }
    const auto lines = m_codeLines.find(breakpoint.file);
    if (lines == m_codeLines.end()) {
        breakpoint.message = Session().HasSourceMap() ? "This file has no line the running story uses"
                                                      : "The story has no source map, so its lines are unknown";
        return;
    }
    // On a line with no command (a comment, a blank line, a label), the next
    // line that has one.
    const auto next = std::ranges::lower_bound(lines->second, breakpoint.requestedLine);
    if (next == lines->second.end()) {
        breakpoint.message = "No line after " + std::to_string(breakpoint.requestedLine) + " in this file runs";
        return;
    }
    breakpoint.line = *next;
    breakpoint.verified = true;
}

Json StoryDebugger::BreakpointJson(const Breakpoint& breakpoint) const {
    Json result{{"id", breakpoint.id}, {"verified", breakpoint.verified}};
    if (breakpoint.pending) result["pending"] = true;
    if (!breakpoint.file.empty()) result["file"] = breakpoint.file;
    if (breakpoint.line > 0) result["line"] = breakpoint.line;
    if (breakpoint.requestedLine > 0 && breakpoint.requestedLine != breakpoint.line)
        result["requestedLine"] = breakpoint.requestedLine;
    if (!breakpoint.sourceId.empty()) result["sourceId"] = breakpoint.sourceId;
    if (!breakpoint.conditionText.empty()) result["condition"] = breakpoint.conditionText;
    if (!breakpoint.message.empty()) result["message"] = breakpoint.message;
    return result;
}

Json StoryDebugger::BreakpointsJson() const {
    Json results = Json::array();
    for (const auto& breakpoint : m_breakpoints) results.push_back(BreakpointJson(breakpoint));
    return results;
}

void StoryDebugger::BindIfProgramChanged() {
    if (!m_session) return;
    const auto& program = Session().VM().SharedProgram();
    // Also once a source map arrives after its program: its lines are known.
    const bool mapped = Session().HasSourceMap();
    if (program == m_bound && (m_boundWithMap || !mapped)) return;
    m_bound = program;
    m_boundWithMap = mapped;
    m_linesIndexed.reset();
    m_lastHits.clear();
    m_step = StepMode::None;
    if (m_breakpoints.empty()) return;
    for (auto& breakpoint : m_breakpoints) Bind(breakpoint);
    // No story yet (a new game before it loads): the editor hears when it does.
    if (Session().VM().CurrentProgram().code.empty()) return;
    Json now = BreakpointsJson();
    if (now == m_announced) return;
    m_announced = now;
    m_events.push_back({{"event", "breakpoints"}, {"breakpoints", std::move(now)}});
}

Json StoryDebugger::SetBreakpoints(const Json& request) {
    const auto list = request.find("breakpoints");
    if (list == request.end() || !list->is_array() || list->size() > 1000)
        return Failure("setBreakpoints", "PXDEBUG1002", "setBreakpoints needs a list of breakpoints",
                       R"(Send {"command": "setBreakpoints", "breakpoints": [{"file": "Story/main.pxstory", "line": 12}]})");
    if (m_session) {
        m_bound = Session().VM().SharedProgram();
        m_boundWithMap = Session().HasSourceMap();
    }
    std::vector<Breakpoint> breakpoints;
    for (const auto& item : *list) {
        Breakpoint breakpoint;
        breakpoint.id = m_nextBreakpointId++;
        breakpoint.request = item;
        if (item.is_object() && item.contains("condition")) {
            const Json& condition = item["condition"];
            breakpoint.conditionText = condition.is_object() ? condition.value("expression", std::string{})
                                       : condition.is_string() ? condition.get<std::string>()
                                                               : std::string{};
            std::string error;
            breakpoint.condition = condition.is_object() ? Compile(condition, "expression", "encoded", error)
                                                         : Compile(item, "condition", "conditionEncoded", error);
            if (!breakpoint.condition) breakpoint.conditionError = "Condition: " + error;
        }
        Bind(breakpoint);
        breakpoints.push_back(std::move(breakpoint));
    }
    m_breakpoints = std::move(breakpoints);
    m_lastHits.clear();
    m_announced = BreakpointsJson();
    return Success("setBreakpoints", {{"breakpoints", m_announced}});
}

Json StoryDebugger::SetVariable(const Json& request) {
    if (!Paused())
        return Failure("setVariable", "PXDEBUG1101", "A variable is set while the story is paused",
                       "Pause the story, then set it");
    const auto name = request.find("name");
    const auto value = request.find("value");
    if (name == request.end() || !name->is_string() || value == request.end())
        return Failure("setVariable", "PXDEBUG1002", "setVariable needs a name and a value",
                       R"(Send {"command": "setVariable", "name": "gold", "value": 10})");
    const std::string variable = name->get<std::string>();
    auto converted = JsonValue(*value);
    if (!converted)
        return Failure("setVariable", "PXDEBUG1002", "The value is not one a Story variable holds",
                       "Send a number, text, true or false, a list or a table");
    auto& variables = Session().Variables();
    const std::string scope = request.value("scope", std::string{});
    // Locals of a running call: level 1 is the outermost call.
    std::size_t level = 0;
    if (const auto given = request.find("level"); given != request.end() && given->is_number_unsigned())
        level = given->get<std::size_t>();
    const bool local = scope == "local" || level > 0;
    auto frames = variables.LocalFrames();
    if (local && level == 0) level = frames.size();
    if (local && (level == 0 || level > frames.size()))
        return Failure("setVariable", "PXDEBUG1203", "No subroutine call is running at that level",
                       "Use a level from the stack trace (1 is the outermost call)");
    const Variant* current = nullptr;
    if (local) {
        const auto found = frames[level - 1].find(variable);
        if (found != frames[level - 1].end()) current = &found->second;
    } else if (const auto found = variables.Values().find(variable); found != variables.Values().end()) {
        current = &found->second.value;
    }
    if (!current) {
        return Failure("setVariable", "PXDEBUG1202", "There is no variable " + variable,
                       local ? "Pick one of the call's parameters or [local]s"
                             : "Pick a variable the story declares with [var]");
    }
    // A variable keeps its type, as [set] does; a whole number may go into a number.
    const auto have = current->Type();
    const auto given = converted->Type();
    if (have == VariantType::Number && given == VariantType::Integer)
        converted = Variant(static_cast<double>(*converted->TryGet<std::int64_t>()));
    else if (have == VariantType::Integer && given == VariantType::Number) {
        const double number = *converted->TryGet<double>();
        if (number != std::floor(number))
            return Failure("setVariable", "PXDEBUG1201", variable + " holds a whole number, not " + value->dump(),
                           "Send a whole number, such as " + std::to_string(static_cast<std::int64_t>(number)));
        converted = Variant(static_cast<std::int64_t>(number));
    } else if (have != given && have != VariantType::Null) {
        return Failure("setVariable", "PXDEBUG1201",
                       variable + " holds " + std::string(Described(*current)) + ", not " +
                           std::string(Described(*converted)),
                       "Send " + std::string(Described(*current)) + ", like its value now: " + ValueJson(*current).dump());
    }
    if (local) {
        frames[level - 1].insert_or_assign(variable, converted->Clone());
        variables.SetLocalFrames(std::move(frames));
    } else {
        variables.SetValue(variable, converted->Clone(), variables.Values().at(variable).scope);
    }
    // The watches see the new value at once.
    if (m_stop) m_events.push_back(StoppedEvent());
    return Success("setVariable", {{"name", variable},
                                   {"value", ValueJson(*converted)},
                                   {"type", TypeName(*converted)},
                                   {"scope", local ? std::string("local") : ScopeName(variables.Values().at(variable).scope)}});
}

Json StoryDebugger::SetWatches(const Json& request) {
    const auto list = request.find("watches");
    if (list == request.end() || !list->is_array() || list->size() > 100)
        return Failure("setWatches", "PXDEBUG1002", "setWatches needs a list of up to 100 expressions",
                       R"(Send {"command": "setWatches", "watches": [{"expression": "gold"}]})");
    std::vector<Watch> watches;
    for (const auto& item : *list) {
        Watch watch;
        if (item.is_string()) {
            watch.expression = item.get<std::string>();
            watch.compiled = Compile(Json{{"expression", watch.expression}}, "expression", "encoded", watch.error);
        } else if (item.is_object()) {
            watch.expression = item.value("expression", std::string{});
            watch.compiled = Compile(item, "expression", "encoded", watch.error);
        } else {
            watch.error = "A watch is an expression";
        }
        watches.push_back(std::move(watch));
    }
    m_watches = std::move(watches);
    return Success("setWatches", {{"watches", WatchesJson()}});
}

Json StoryDebugger::Evaluate(const Json& request) {
    std::string error;
    const auto compiled = Compile(request, "expression", "encoded", error);
    if (!compiled)
        return Failure("evaluate", "PXDEBUG1301", error,
                       "Compile the expression with storyDebugExpression from the Authoring SDK");
    const auto value = Session().Variables().Evaluate(*compiled);
    if (!value)
        return Failure("evaluate", "PXDEBUG1302",
                       value.Diagnostics().empty() ? std::string("The expression cannot be worked out here")
                                                   : value.Diagnostics().front().message,
                       "Check the variable names: the story's [var]s and the running call's parameters");
    return Success("evaluate", {{"value", ValueJson(value.Value())}, {"type", TypeName(value.Value())}});
}

Json StoryDebugger::Handle(const Json& request) {
    if (!request.is_object() || !request.contains("command") || !request["command"].is_string())
        return Failure("", "PXDEBUG1002", "A request is an object with a command",
                       R"(Send {"command": "initialize"})");
    const std::string command = request["command"].get<std::string>();
    if (const auto protocol = request.find("protocol");
        protocol != request.end() && (!protocol->is_number_integer() || protocol->get<int>() != kStoryDebugProtocol))
        return Failure(command, "PXDEBUG1003",
                       "This engine speaks Story debug protocol " + std::to_string(kStoryDebugProtocol),
                       "Use an editor and an engine of the same release");
    try {
        if (m_session) BindIfProgramChanged();
        if (command == "initialize") return Initialize(request);
        if (command == "setBreakpoints") return SetBreakpoints(request);
        if (command == "setWatches") return SetWatches(request);
        // Every breakpoint as it is bound now, so an editor that connects
        // late draws them without waiting for a "breakpoints" event.
        if (command == "state" && !m_session)
            return Success(command, {{"paused", false}, {"vmState", "notLoaded"},
                                     {"breakpoints", BreakpointsJson()}, {"watches", m_watches.size()}});
        if (!m_session)
            return Failure(command, "PXDEBUG1103", "The story is not loaded yet",
                           "Breakpoints and watches can be set now; the rest works once the story runs");
        if (command == "pause") return Pause();
        if (command == "continue") return Resume(StepMode::None, command);
        if (command == "next") return Resume(StepMode::Over, command);
        if (command == "stepIn") return Resume(StepMode::In, command);
        if (command == "stepOut") return Resume(StepMode::Out, command);
        if (command == "stackTrace") {
            if (!m_stop) {
                // Running: where the story stands now, every frame.
                auto& vm = Session().VM();
                auto frames = Stack(vm.CurrentOperationIndex());
                Name(frames);
                Json list = Json::array();
                for (std::size_t at = frames.size(); at-- > 0;)
                    list.push_back({{"index", list.size()}, {"kind", frames[at].kind}, {"name", frames[at].name},
                                    {"file", frames[at].file}, {"line", frames[at].line}, {"level", frames[at].level}});
                return Success(command, {{"frames", std::move(list)}, {"paused", false}});
            }
            return Success(command, {{"frames", FramesJson()}, {"paused", Paused()}});
        }
        if (command == "variables") return Success(command, {{"variables", VariablesJson()}});
        if (command == "setVariable") return SetVariable(request);
        if (command == "evaluate") return Evaluate(request);
        if (command == "state") {
            Json state{{"paused", Paused()}, {"vmState", StateName(Session().VM().State())},
                       {"breakpoints", BreakpointsJson()}, {"watches", m_watches.size()}};
            if (m_stop) state["stop"] = StoppedEvent();
            return Success(command, std::move(state));
        }
    } catch (const std::exception& error) {
        return Failure(command, "PXDEBUG1004", std::string("The request failed: ") + error.what(),
                       "Report this with the request that caused it");
    }
    return Failure(command, "PXDEBUG1001", "Unknown debug command " + command,
                   "Commands: initialize, setBreakpoints, pause, continue, next, stepIn, stepOut, stackTrace, "
                   "variables, setVariable, setWatches, evaluate, state");
}

}  // namespace px::debug
