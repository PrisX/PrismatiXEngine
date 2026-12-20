#include "Engine/VN/Commands/CommandRegistry.h"

#include "Engine/Core/NumberParsing.h"
#include "Engine/VN/Expression/Expression.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <unordered_set>

namespace px::vn {
namespace {

diag::Diagnostic SchemaError(std::string code, std::string message, const std::string& path,
                             int line = 0, std::string property = {}, const Uuid& nodeId = {}) {
    diag::Diagnostic diagnostic{.severity = diag::Severity::Error,
                                .code = std::move(code),
                                .category = "VN.CommandSchema",
                                .message = std::move(message)};
    diagnostic.source.path = path;
    diagnostic.source.line = line;
    diagnostic.source.property = std::move(property);
    if (!nodeId.Empty()) diagnostic.source.nodeId = nodeId.ToString();
    return diagnostic;
}

bool StringMatchesType(std::string_view value, const CommandParameterDescriptor& parameter) {
    if (value.empty()) {
        return !parameter.required &&
               (parameter.type == VariantType::String ||
                parameter.type == VariantType::ResourceRef ||
                parameter.type == VariantType::Null);
    }
    if (!parameter.options.empty()) {
        bool found = false;
        for (const auto& option : parameter.options)
            if (option == value) {
                found = true;
                break;
            }
        if(!found)return false;
    }
    if (parameter.type == VariantType::Integer) {
        std::int64_t parsed = 0;
        const auto result = std::from_chars(value.data(), value.data() + value.size(), parsed);
        if(result.ec!=std::errc{}||result.ptr!=value.data()+value.size())return false;
        const double numeric = static_cast<double>(parsed);
        return (!parameter.minimum||numeric>=*parameter.minimum)&&
               (!parameter.maximum||numeric<=*parameter.maximum);
    }
    if (parameter.type == VariantType::Number) {
        double parsed = 0;
        if (!ParseFiniteDouble(value, parsed)) return false;
        return (!parameter.minimum||parsed>=*parameter.minimum)&&
               (!parameter.maximum||parsed<=*parameter.maximum);
    }
    if (parameter.type == VariantType::Bool)
        return value=="true"||value=="false"||value=="1"||value=="0"||value=="yes"||value=="no";
    return true;
}

bool VariantMatchesType(const Variant& value, VariantType expected) {
    if (expected == VariantType::Null) return true;
    if (value.Type() == expected) return true;
    if (expected == VariantType::Number && value.Type() == VariantType::Integer) return true;
    return false;
}

std::optional<double> NumericValue(const Variant& value) {
    if (const auto* number = value.TryGet<double>()) return *number;
    if (const auto* integer = value.TryGet<std::int64_t>()) {
        return static_cast<double>(*integer);
    }
    return std::nullopt;
}

bool VariantMatchesConstraints(const Variant& value,
                               const CommandParameterDescriptor& parameter) {
    if (!parameter.options.empty()) {
        const auto* text = value.TryGet<std::string>();
        if (!text || std::ranges::find(parameter.options, *text) == parameter.options.end()) {
            return false;
        }
    }
    if (parameter.minimum || parameter.maximum) {
        const auto numeric = NumericValue(value);
        if (!numeric || (parameter.minimum && *numeric < *parameter.minimum) ||
            (parameter.maximum && *numeric > *parameter.maximum)) {
            return false;
        }
    }
    return true;
}

bool EditorWidgetMatchesType(const CommandEditorWidget widget,
                             const VariantType type,
                             const bool hasOptions) {
    switch (widget) {
        case CommandEditorWidget::Default:
        case CommandEditorWidget::Hidden:
            return true;
        case CommandEditorWidget::Multiline:
        case CommandEditorWidget::Route:
        case CommandEditorWidget::Character:
        case CommandEditorWidget::Target:
            return type == VariantType::String;
        case CommandEditorWidget::Enum:
            return type == VariantType::String && hasOptions;
        case CommandEditorWidget::Color:
            return type == VariantType::Color;
        case CommandEditorWidget::Resource:
            return type == VariantType::ResourceRef;
        case CommandEditorWidget::Node:
            return type == VariantType::Uuid;
        case CommandEditorWidget::Animation:
        case CommandEditorWidget::Preset:
            return type == VariantType::ResourceRef || type == VariantType::String;
        case CommandEditorWidget::Token:
            return type == VariantType::TokenRef;
        case CommandEditorWidget::Expression:
            return type == VariantType::Object;
    }
    return false;
}

CommandParameterDescriptor Param(std::string name, VariantType type, bool required = false,
                                 Variant fallback = {},
                                 CommandEditorWidget widget = CommandEditorWidget::Default,
                                 std::vector<std::string> options = {}) {
    CommandParameterDescriptor value;
    value.name = std::move(name);
    value.label = value.name;
    value.type = type;
    value.required = required;
    value.defaultValue = std::move(fallback);
    value.hasDefault = value.defaultValue.Type() != VariantType::Null;
    value.widget = widget;
    value.options = std::move(options);
    return value;
}

CommandDescriptor Descriptor(std::string id, CommandOpcode opcode, CommandHost host, std::string category,
                             std::vector<CommandParameterDescriptor> parameters = {},
                             CommandWaitPolicy wait = CommandWaitPolicy::Immediate,
                             RollbackPolicy rollback = RollbackPolicy::Reversible, bool additional = true) {
    CommandDescriptor value;
    value.id = std::move(id);
    value.displayName = value.id;
    value.category = std::move(category);
    value.parameters = std::move(parameters);
    value.waitPolicy = wait;
    value.rollbackPolicy = rollback;
    value.previewSafe = rollback != RollbackPolicy::Boundary;
    value.deterministic = true;
    value.seekSafe = rollback == RollbackPolicy::Reversible && wait != CommandWaitPolicy::Async;
    value.rollbackSafe = rollback == RollbackPolicy::Reversible;
    value.allowAdditionalParameters = additional;
    value.opcode = opcode;
    value.host = host;
    return value;
}

// One sample invocation: string arguments, then typed ones.
CommandSample Sample(std::initializer_list<std::pair<const char*, const char*>> args,
                     VariantObject typed = {}) {
    CommandSample sample;
    for (const auto& [key, value] : args) sample.args.push_back({key, value});
    sample.typedArgs = std::move(typed);
    return sample;
}

CommandDescriptor With(CommandDescriptor descriptor, std::vector<CommandSample> samples) {
    descriptor.samples = std::move(samples);
    return descriptor;
}

Variant Str(const char* value) {
    return Variant(std::string(value));
}

// The engine's built-in commands: schema, safety, the layer that runs each
// and the opcode the VM dispatches on. The editor schema, Program validation
// and execution all read this one table.
std::vector<CommandDescriptor> MakeBuiltins() {
    using enum CommandOpcode;
    using H = CommandHost;
    using W = CommandWaitPolicy;
    using R = RollbackPolicy;
    constexpr const char* kImage = "Content/Images/sample.png";
    constexpr const char* kAudio = "Content/Audio/sample.ogg";
    std::vector<CommandDescriptor> builtins;
    const auto add = [&](CommandDescriptor descriptor) { builtins.push_back(std::move(descriptor)); };
    const auto textParams = [] {
        return std::vector<CommandParameterDescriptor>{
            Param("textId", VariantType::String, true),
            Param("speaker", VariantType::String),
            Param("value", VariantType::String, false, {}, CommandEditorWidget::Multiline),
            Param("voice", VariantType::ResourceRef, false, {}, CommandEditorWidget::Resource),
            Param("speed", VariantType::Integer),
            Param("color", VariantType::String),
            Param("outline", VariantType::String),
            Param("effect", VariantType::String),
            // Story [extend]: the line goes on in the message on screen.
            Param("extend", VariantType::Bool),
            // `@name[direction=off]`: the line leaves automatic direction as it is.
            Param("direction", VariantType::String, false, {}, CommandEditorWidget::Default, {"off"})};
    };
    add(With(Descriptor("say", Say, H::Vm, "Dialogue", textParams(), W::Input),
             {Sample({{"speaker", "Aoi"},
                      {"char", "aoi"},
                      {"value", "Hello."},
                      {"textId", "t1"},
                      {"color", "255,200,180"},
                      {"speed", "40"}}),
              Sample({{"speaker", ""}, {"value", "Narration."}, {"textId", "t2"}})}));
    add(With(Descriptor("text", Text, H::Vm, "Dialogue", textParams(), W::Input),
             {Sample({{"textId", "t3"}, {"speaker", "Aoi"}, {"value", "Hi."}}),
              Sample({{"textId", "t4"},
                      {"speaker", "Aoi"},
                      {"color", "10,20,30"},
                      {"outline", "1,2,3,4"},
                      {"speed", "35"},
                      {"effect", "wave"}})}));
    add(With(Descriptor("name", Name, H::Vm, "Dialogue", {Param("speaker", VariantType::String)}),
             {Sample({{"speaker", "Aoi"}})}));
    add(With(Descriptor("speaker", Speaker, H::Vm, "Dialogue", {Param("name", VariantType::String)}),
             {Sample({{"name", "Rin"}})}));
    add(With(Descriptor("chapter", Chapter, H::Vm, "Flow", {Param("title", VariantType::String, true)},
                        W::Immediate, R::Reversible, false),
             {Sample({{"title", "Chapter Two"}})}));
    add(With(Descriptor("choice", Choice, H::Vm, "Flow",
                        {Param("textId", VariantType::String, true),
                         Param("text", VariantType::String, true, {}, CommandEditorWidget::Multiline),
                         Param("target", VariantType::String, false, {}, CommandEditorWidget::Target),
                         // Shown greyed out while `condition` is false.
                         Param("else", VariantType::String, false, {}, CommandEditorWidget::Default,
                               {"hide", "disabled"}),
                         Param("reason", VariantType::String),
                         // A timed choice: milliseconds, then what runs out takes.
                         Param("timeout", VariantType::Integer),
                         Param("timeoutTarget", VariantType::String, false, {}, CommandEditorWidget::Target),
                         Param("timeoutOption", VariantType::Integer)},
                        W::Input, R::Reversible, true),
             {Sample({{"textId", "c1"}, {"text", "Go"}, {"target", "@sample-end"}}),
              Sample({{"textId", "c2"}, {"text", "Wait"}, {"target", "@sample-end"},
                      {"timeout", "5000"}, {"timeoutTarget", "@sample-end"}, {"timeoutOption", "1"}})}));
    add(With(Descriptor("label", Label, H::Vm, "Flow",
                        {Param("name", VariantType::String, true, {}, CommandEditorWidget::Target),
                         Param("alias", VariantType::String),
                         // A subroutine's parameters with their defaults.
                         Param("params", VariantType::Array)},
                        W::Immediate, R::Reversible, false),
             {Sample({{"name", "@sample-label"}, {"alias", "sample"}})}));
    add(With(Descriptor("jump", Jump, H::Vm, "Flow",
                        {Param("target", VariantType::String, false, {}, CommandEditorWidget::Target)},
                        W::Immediate, R::Reversible, true),
             {Sample({{"target", "@sample-end"}})}));
    add(With(Descriptor("call", Call, H::Vm, "Flow",
                        {Param("target", VariantType::String, false, {}, CommandEditorWidget::Target),
                         // A subroutine call: arguments and where the result goes.
                         Param("args", VariantType::Object), Param("result", VariantType::String),
                         Param("resultType", VariantType::String), Param("resultScope", VariantType::String)},
                        W::Immediate, R::Reversible, true),
             {Sample({{"target", "@sample-end"}})}));
    // [return value]: a subroutine's result.
    add(With(Descriptor("return", Return, H::Vm, "Flow",
                        {Param("expression", VariantType::Object, false, {}, CommandEditorWidget::Expression)},
                        W::Immediate, R::Reversible, false),
             {Sample({})}));
    add(With(Descriptor("branch", Branch, H::Vm, "Logic",
                        {Param("expression", VariantType::Object, true, {}, CommandEditorWidget::Expression),
                         Param("trueTarget", VariantType::String, false, {}, CommandEditorWidget::Target),
                         Param("falseTarget", VariantType::String, false, {}, CommandEditorWidget::Target)},
                        W::Immediate, R::Reversible, false),
             {Sample({{"trueTarget", "@sample-end"}, {"falseTarget", "@sample-end"}},
                     {{"expression", ExpressionToValue(Expression::Literal(Variant(true)))}})}));
    add(With(Descriptor("var", Var, H::Vm, "Logic",
                        {Param("name", VariantType::String, true), Param("value", VariantType::Null),
                         Param("add", VariantType::Number),
                         Param("scope", VariantType::String, false, Variant("session"),
                               CommandEditorWidget::Default, {"session", "profile", "local"}),
                         // Story [set x = a + b]: computed when it runs,
                         // instead of value or add.
                         Param("expression", VariantType::Object, false, {},
                               CommandEditorWidget::Expression),
                         Param("type", VariantType::String, false, {}, CommandEditorWidget::Default,
                               {"boolean", "integer", "number", "string", "list", "table"})},
                        W::Immediate, R::Reversible, false),
             {Sample({{"name", "affection"}}, {{"add", Variant(std::int64_t{2})}}),
              Sample({{"name", "route"}}, {{"value", Str("aoi")}, {"scope", Str("session")}}),
              Sample({{"name", "affection"}, {"type", "integer"}},
                     {{"expression", ExpressionToValue(Expression::Binary(
                         ExpressionOperator::Add, Expression::Variable("affection"),
                         Expression::Literal(Variant(std::int64_t{1}))))}})}));
    add(With(Descriptor("bg", Bg, H::Vm, "Stage",
                        {Param("file", VariantType::ResourceRef, true, {}, CommandEditorWidget::Resource),
                         Param("time", VariantType::Integer),
                         Param("transition", VariantType::Bool), Param("x", VariantType::Number),
                         Param("y", VariantType::Number), Param("zoom", VariantType::Number),
                         Param("rotate", VariantType::Number), Param("anchor", VariantType::String),
                         Param("ease", VariantType::String), Param("from_x", VariantType::Number),
                         Param("from_y", VariantType::Number), Param("from_zoom", VariantType::Number)}),
             {Sample({{"file", kImage}, {"time", "0"}}), Sample({{"file", kImage},
                                                                 {"x", "-12"},
                                                                 {"zoom", "1.25"},
                                                                 {"anchor", "640,360"},
                                                                 {"time", "400"},
                                                                 {"ease", "outCubic"},
                                                                 {"from_zoom", "1.0"}})}));
    add(With(Descriptor("layer", Layer, H::Vm, "Stage",
                        {Param("name", VariantType::String, true),
                         Param("file", VariantType::ResourceRef, false, {}, CommandEditorWidget::Resource),
                         Param("x", VariantType::Number), Param("y", VariantType::Number),
                         Param("scale", VariantType::Number), Param("zoom", VariantType::Number),
                         Param("rotate", VariantType::Number), Param("anchor", VariantType::String),
                         Param("alpha", VariantType::Integer), Param("z", VariantType::Integer),
                         Param("time", VariantType::Integer), Param("ease", VariantType::String),
                         Param("from_x", VariantType::Number), Param("from_y", VariantType::Number),
                         Param("from_zoom", VariantType::Number), Param("from_alpha", VariantType::Integer)}),
             {Sample({{"name", "sign"},
                      {"file", kImage},
                      {"x", "100"},
                      {"y", "40"},
                      {"alpha", "200"},
                      {"z", "2"},
                      {"time", "0"}}),
              Sample({{"name", "sign"},
                      {"file", kImage},
                      {"zoom", "1.5"},
                      {"anchor", "10,20"},
                      {"time", "300"},
                      {"from_x", "50"},
                      {"from_alpha", "0"}})}));
    add(With(Descriptor("layer_clear", LayerClear, H::Vm, "Stage",
                        {Param("name", VariantType::String, true), Param("time", VariantType::Integer)}),
             {Sample({{"name", "sign"}, {"time", "0"}}), Sample({{"name", "all"}})}));
    add(With(Descriptor("char", Char, H::Vm, "Stage",
                        {Param("id", VariantType::String, true, {}, CommandEditorWidget::Character),
                         Param("file", VariantType::ResourceRef, false, {}, CommandEditorWidget::Resource),
                         Param("expression", VariantType::String), Param("pos", VariantType::Integer),
                         Param("x", VariantType::Number), Param("y", VariantType::Number),
                         Param("scale", VariantType::Number), Param("defaultScale", VariantType::Number),
                         Param("defaultY", VariantType::Number), Param("transition", VariantType::Bool),
                         Param("transitionMode", VariantType::String, false, {}, CommandEditorWidget::Default,
                               {"auto"}),
                         // Story positions: z (front/back), facing, the picture's anchor, its fade.
                         Param("z", VariantType::Integer), Param("flip", VariantType::Bool),
                         Param("anchor", VariantType::Number), Param("fade", VariantType::Integer)}),
             {Sample({{"id", "aoi"},
                      {"file", kImage},
                      {"pos", "1"},
                      {"x", "24"},
                      {"scale", "1.1"},
                      {"transition", "false"}}),
              Sample({{"id", "aoi"}, {"file", kImage}, {"transitionMode", "auto"}})}));
    add(With(Descriptor("char_clear", CharClear, H::Vm, "Stage",
                        {Param("id", VariantType::String, true, {}, CommandEditorWidget::Character),
                         Param("transition", VariantType::Bool), Param("fade", VariantType::Integer)}),
             {Sample({{"id", "aoi"}, {"transition", "false"}}), Sample({{"id", "aoi"}, {"fade", "800"}})}));
    add(With(Descriptor("char_clear_all", CharClearAll, H::Vm, "Stage",
                        {Param("transition", VariantType::Bool), Param("fade", VariantType::Integer)}),
             {Sample({{"transition", "false"}})}));
    // [arrange on|off]: characters shown without a position spread evenly.
    add(With(Descriptor("arrange", Arrange, H::Vm, "Stage",
                        {Param("mode", VariantType::String, true, {}, CommandEditorWidget::Default, {"on", "off"})}),
             {Sample({{"mode", "off"}})}));
    // [direction on|off focus= camera= motion=]: automatic direction.
    add(With(Descriptor("direction", Direction, H::Vm, "Stage",
                        {Param("mode", VariantType::String, false, {}, CommandEditorWidget::Default, {"on", "off"}),
                         Param("focus", VariantType::Bool), Param("camera", VariantType::Bool),
                         Param("motion", VariantType::Bool)}),
             {Sample({{"mode", "off"}}), Sample({{"focus", "false"}, {"camera", "true"}})}));
    // Stage dressing. `duration`: the fade in or out, in milliseconds.
    add(With(Descriptor("particles", Particles, H::Vm, "Stage",
                        {Param("value", VariantType::String, true, {}, CommandEditorWidget::Default,
                               {"snow", "rain", "petals", "dust", "embers", "none"}),
                         Param("amount", VariantType::Number), Param("wind", VariantType::Number),
                         Param("layer", VariantType::String, false, {}, CommandEditorWidget::Default,
                               {"front", "back"}),
                         Param("duration", VariantType::Integer)}),
             {Sample({{"value", "snow"}, {"amount", "1.8"}, {"wind", "-1"}, {"duration", "0"}}),
              Sample({{"value", "none"}, {"layer", "back"}})}));
    add(With(Descriptor("letterbox", Letterbox, H::Vm, "Stage",
                        {Param("value", VariantType::String, true, {}, CommandEditorWidget::Default, {"on", "off"}),
                         Param("size", VariantType::Number), Param("color", VariantType::String),
                         Param("duration", VariantType::Integer)}),
             {Sample({{"value", "on"}, {"size", "0.1"}, {"duration", "0"}}), Sample({{"value", "off"}})}));
    add(With(Descriptor("curtain", Curtain, H::Vm, "Stage",
                        {Param("value", VariantType::String, true, {}, CommandEditorWidget::Default, {"on", "off"}),
                         Param("color", VariantType::String), Param("duration", VariantType::Integer)}),
             {Sample({{"value", "on"}, {"color", "ffffff"}, {"duration", "0"}}), Sample({{"value", "off"}})}));
    add(With(Descriptor("mask", Mask, H::Vm, "Stage",
                        {Param("value", VariantType::String, true, {}, CommandEditorWidget::Default,
                               {"vignette", "memory", "scope", "keyhole", "image", "none"}),
                         Param("image", VariantType::ResourceRef, false, {}, CommandEditorWidget::Resource),
                         Param("amount", VariantType::Number), Param("duration", VariantType::Integer)}),
             {Sample({{"value", "vignette"}, {"amount", "0.6"}, {"duration", "0"}}),
              Sample({{"value", "image"}, {"image", kImage}}), Sample({{"value", "none"}})}));
    add(With(Descriptor("caption", Caption, H::Vm, "Stage",
                        {Param("text", VariantType::String), Param("style", VariantType::String, false, {},
                               CommandEditorWidget::Default, {"place", "subtitle"}),
                         Param("at", VariantType::String, false, {}, CommandEditorWidget::Default,
                               {"top-left", "top", "top-right", "center", "bottom-left", "bottom", "bottom-right"}),
                         Param("hold", VariantType::Integer)}),
             {Sample({{"text", "Three years ago"}, {"style", "place"}, {"hold", "4000"}}), Sample({})}));
    const auto moveParams = std::vector<CommandParameterDescriptor>{Param("id", VariantType::String, true, {},
                                                                          CommandEditorWidget::Character),
                                                                    Param("pos", VariantType::Integer),
                                                                    Param("x", VariantType::Number),
                                                                    Param("y", VariantType::Number),
                                                                    Param("scale", VariantType::Number),
                                                                    Param("duration", VariantType::Integer),
                                                                    Param("ease", VariantType::String),
                                                                    Param("wait", VariantType::Bool)};
    add(With(Descriptor("char_move", CharMove, H::Vm, "Stage", moveParams, W::Async),
             {Sample({{"id", "aoi"}, {"pos", "3"}, {"x", "8"}, {"duration", "0"}})}));
    add(With(Descriptor("move", Move, H::Vm, "Stage", moveParams, W::Async),
             {Sample({{"id", "aoi"}, {"x", "40"}, {"duration", "200"}, {"wait", "true"}})}));
    const auto animParams =
        std::vector<CommandParameterDescriptor>{Param("target", VariantType::String, true),
                                                Param("x", VariantType::Number),
                                                Param("y", VariantType::Number),
                                                Param("scale", VariantType::Number),
                                                Param("alpha", VariantType::Number),
                                                Param("duration", VariantType::Integer),
                                                Param("ease", VariantType::String),
                                                Param("wait", VariantType::Bool)};
    add(With(Descriptor("anim", Anim, H::Vm, "Animation", animParams, W::Async),
             {Sample({{"target", "aoi"}, {"x", "10"}, {"alpha", "128"}, {"duration", "0"}})}));
    add(With(Descriptor("tween", Tween, H::Vm, "Animation", animParams, W::Async),
             {Sample({{"target", "$camera"}, {"scale", "1.2"}, {"duration", "300"}, {"wait", "true"}})}));
    add(With(Descriptor("camera", Camera, H::Vm, "Animation",
                        {Param("x", VariantType::Number), Param("y", VariantType::Number),
                         Param("zoom", VariantType::Number), Param("duration", VariantType::Integer),
                         Param("ease", VariantType::String), Param("wait", VariantType::Bool),
                         Param("rotate", VariantType::Number), Param("focus", VariantType::Number),
                         Param("target", VariantType::String), Param("blur", VariantType::Number),
                         Param("sway", VariantType::Number)},
                        W::Async),
             {Sample({{"x", "20"}, {"zoom", "1.2"}, {"duration", "0"}}),
              Sample({{"y", "-10"}, {"duration", "400"}, {"wait", "true"}}),
              Sample({{"focus", "1"}, {"blur", "0.6"}, {"rotate", "-2"}, {"duration", "0"}}),
              Sample({{"target", "aoi"}, {"sway", "0.5"}, {"duration", "0"}})}));
    add(With(Descriptor("camera_move", CameraMove, H::Vm, "Animation",
                        {Param("move", VariantType::String, true, {}, CommandEditorWidget::Default,
                               {"push-in", "pull-back", "pan-left", "pan-right", "pan-up", "pan-down",
                                "rack-focus", "sway", "still", "reset"}),
                         Param("target", VariantType::String), Param("amount", VariantType::Number),
                         Param("duration", VariantType::Integer), Param("ease", VariantType::String),
                         Param("wait", VariantType::Bool)},
                        W::Async),
             {Sample({{"move", "push-in"}, {"target", "aoi"}, {"duration", "0"}}),
              Sample({{"move", "sway"}, {"amount", "0.5"}, {"wait", "false"}})}));
    add(With(Descriptor("depth", Depth, H::Vm, "Stage",
                        {Param("target", VariantType::String, true), Param("value", VariantType::Number, true),
                         Param("duration", VariantType::Integer), Param("ease", VariantType::String),
                         Param("wait", VariantType::Bool)},
                        W::Async),
             {Sample({{"target", "$bg"}, {"value", "3"}}),
              Sample({{"target", "aoi"}, {"value", "-0.3"}, {"duration", "400"}, {"wait", "true"}})}));
    add(With(Descriptor(
                 "shake", Shake, H::Vm, "Animation",
                 {Param("ms", VariantType::Integer), Param("amp", VariantType::Number),
                  Param("target", VariantType::String, false, Variant("stage"), CommandEditorWidget::Default,
                        {"stage", "window"}),
                  Param("dir", VariantType::String, false, {}, CommandEditorWidget::Default, {"h", "v", "r"}),
                  Param("count", VariantType::Integer)}),
             {Sample({{"ms", "300"}, {"amp", "6"}}),
              Sample({{"ms", "300"}, {"amp", "6"}, {"dir", "h"}, {"count", "4"}}),
              Sample({{"ms", "300"}, {"target", "window"}})}));
    add(With(Descriptor("actor_action", ActorAction, H::Vm, "Stage",
                        {Param("id", VariantType::String, true), Param("preset", VariantType::String, true),
                         Param("size", VariantType::Number), Param("time", VariantType::Integer),
                         Param("loop", VariantType::Integer), Param("ease", VariantType::String),
                         Param("target", VariantType::String)}),
             {Sample({{"id", "aoi"}, {"preset", "jump"}, {"time", "200"}}),
              Sample({{"id", "$window"}, {"preset", "shake"}})}));
    add(With(Descriptor("quake", Quake, H::Vm, "Animation",
                        {Param("time", VariantType::Integer), Param("power", VariantType::Number)}),
             {Sample({{"time", "300"}, {"power", "4"}})}));
    // `click`: Story [wait] without a time, a click wait without text.
    add(With(Descriptor("wait", Wait, H::Vm, "Flow",
                        {Param("ms", VariantType::Integer), Param("click", VariantType::Bool)}, W::Timer),
             {Sample({{"ms", "250"}}), Sample({{"click", "true"}})}));
    // [bgm a then b loop-start=12.5s]: `queue` lists the tracks after `file`;
    // loop points are as authored (s, ms or samples) for the last, looping one.
    add(With(Descriptor("bgm", Bgm, H::Vm, "Audio",
                        {Param("file", VariantType::ResourceRef, true, {}, CommandEditorWidget::Resource),
                         Param("queue", VariantType::Array),
                         Param("fade", VariantType::Integer), Param("loop", VariantType::Bool),
                         Param("volume", VariantType::Number), Param("loopStart", VariantType::String),
                         Param("loopEnd", VariantType::String)}),
             {Sample({{"file", kAudio}, {"fade", "0"}, {"volume", "80"}}),
              Sample({{"file", kAudio}, {"loopStart", "12.5s"}},
                     {{"queue", Variant(VariantArray{Str(kAudio)})}})}));
    add(With(Descriptor("bgm_control", BgmControl, H::Vm, "Audio",
                        {Param("op", VariantType::String, true, {}, CommandEditorWidget::Default,
                               {"queue", "clear", "next", "pause", "resume"}),
                         Param("queue", VariantType::Array), Param("fade", VariantType::Integer),
                         Param("loop", VariantType::Bool), Param("loopStart", VariantType::String),
                         Param("loopEnd", VariantType::String)}),
             {Sample({{"op", "next"}, {"fade", "500"}}),
              Sample({{"op", "queue"}}, {{"queue", Variant(VariantArray{Str(kAudio)})}})}));
    add(With(Descriptor("ambience", Ambience, H::Session, "Audio",
                        {Param("file", VariantType::ResourceRef, true, {}, CommandEditorWidget::Resource),
                         Param("fade", VariantType::Integer), Param("loop", VariantType::Bool),
                         Param("volume", VariantType::Number), Param("loopStart", VariantType::String),
                         Param("loopEnd", VariantType::String)}),
             {Sample({{"file", kAudio}})}));
    add(With(Descriptor("se", Se, H::Vm, "Audio",
                        {Param("file", VariantType::ResourceRef, true, {}, CommandEditorWidget::Resource),
                         Param("volume", VariantType::Number), Param("channel", VariantType::Integer),
                         Param("loop", VariantType::Bool), Param("fade", VariantType::Integer)}),
             {Sample({{"file", kAudio}, {"volume", "50"}}),
              Sample({{"file", kAudio}, {"channel", "2"}, {"loop", "true"}})}));
    add(With(Descriptor("voice", Voice, H::Vm, "Audio",
                        {Param("file", VariantType::ResourceRef, true, {}, CommandEditorWidget::Resource),
                         Param("volume", VariantType::Number)}),
             {Sample({{"file", kAudio}})}));
    add(With(Descriptor("stopbgm", StopBgm, H::Vm, "Audio", {Param("fade", VariantType::Integer)}),
             {Sample({{"fade", "0"}})}));
    add(With(Descriptor("stopambience", StopAmbience, H::Session, "Audio",
                        {Param("fade", VariantType::Integer)}),
             {Sample({})}));
    add(With(Descriptor("stopse", StopSe, H::Vm, "Audio",
                        {Param("fade", VariantType::Integer), Param("channel", VariantType::Integer)}),
             {Sample({}), Sample({{"channel", "2"}, {"fade", "100"}})}));
    add(With(Descriptor("stopvoice", StopVoice, H::Vm, "Audio"), {Sample({})}));
    const auto videoParams = std::vector<CommandParameterDescriptor>{
        Param("file", VariantType::ResourceRef, true, {}, CommandEditorWidget::Resource),
        Param("skippable", VariantType::Bool)};
    add(With(Descriptor("video", Video, H::Vm, "Video", videoParams, W::Async, R::Boundary),
             {Sample({{"file", "Content/Video/sample.mp4"}, {"skippable", "true"}})}));
    add(With(Descriptor("movie", Movie, H::Vm, "Video", videoParams, W::Async, R::Boundary),
             {Sample({{"file", "Content/Video/sample.mp4"}})}));
    add(With(Descriptor("route", Route, H::Session, "UI",
                        {Param("route", VariantType::String, true),
                         Param("operation", VariantType::String, false, Variant("replace"),
                               CommandEditorWidget::Default, {"push", "replace", "modal", "back"})},
                        W::Immediate, R::Reversible, false),
             {Sample({{"route", "save"}, {"operation", "push"}})}));
    add(With(
        Descriptor("auto_mode", AutoMode, H::Player, "UI",
                   {Param("mode", VariantType::String, true, {}, CommandEditorWidget::Default, {"on", "off"}),
                    Param("speed", VariantType::Integer), Param("wait", VariantType::Integer),
                    Param("lock", VariantType::Bool)}),
        {Sample({{"mode", "off"}})}));
    add(With(Descriptor("skip_control", SkipControl, H::Player, "UI",
                        {Param("op", VariantType::String, true, {}, CommandEditorWidget::Default,
                               {"stop", "disable", "enable"})}),
             {Sample({{"op", "stop"}})}));
    add(With(Descriptor("text_input", TextInput, H::Player, "UI",
                        {Param("variable", VariantType::String, true), Param("prompt", VariantType::String),
                         Param("default", VariantType::String), Param("maxLength", VariantType::Integer)},
                        W::Input, R::Boundary),
             {Sample({{"variable", "name"}, {"maxLength", "16"}})}));
    // [notice text]: a short HUD notice on notice.text, `duration` in
    // milliseconds. The VM fills the text in as a line; the host shows it.
    add(With(Descriptor("notice", Notice, H::Player, "UI",
                        {Param("text", VariantType::String, true), Param("duration", VariantType::Integer)}),
             {Sample({{"text", "Found the key"}, {"duration", "2500"}})}));
    add(With(Descriptor("hud_visibility", HudVisibility, H::Player, "UI",
                        {Param("visible", VariantType::Bool, true), Param("time", VariantType::Integer)}),
             {Sample({{"visible", "false"}, {"time", "200"}})}));
    add(With(Descriptor("screen_transition", ScreenTransition, H::Session, "Stage",
                        {Param("time", VariantType::Integer),
                         Param("style", VariantType::String, false, {}, CommandEditorWidget::Default,
                               {"none", "dissolve", "fade", "slide-left", "slide-right", "slide-up", "slide-down",
                                "push-left", "push-right", "push-up", "push-down", "wipe", "pixellate"}),
                         Param("color", VariantType::String), Param("hold", VariantType::Integer),
                         Param("rule", VariantType::ResourceRef, false, {}, CommandEditorWidget::Resource),
                         Param("pattern", VariantType::String, false, {}, CommandEditorWidget::Default,
                               {"horizontal", "vertical", "diagonal", "iris", "blinds", "checker", "noise"}),
                         Param("softness", VariantType::Number), Param("reverse", VariantType::Bool),
                         Param("wait", VariantType::Bool),
                         Param("effect", VariantType::String), Param("params", VariantType::String)},
                        W::Async),
             {Sample({{"time", "0"}}),
              Sample({{"time", "0"}, {"style", "wipe"}, {"pattern", "iris"}, {"softness", "0.2"}})}));
    add(With(Descriptor("animation", Animation, H::Session, "Animation",
                        {Param("clip", VariantType::ResourceRef, true, {}, CommandEditorWidget::Preset),
                         Param("await", VariantType::Bool), Param("speed", VariantType::Number)},
                        W::Async),
             {Sample({{"clip", "Content/Animations/sample.pxanim"}})}));
    add(With(Descriptor("screen_effect", ScreenEffect, H::Session, "Animation",
                        {Param("preset", VariantType::String, true, {}, CommandEditorWidget::Preset),
                         Param("duration", VariantType::Integer), Param("await", VariantType::Bool),
                         Param("params", VariantType::String), Param("amount", VariantType::Number)},
                        W::Async),
             {Sample({{"preset", "tone"}, {"mode", "sepia"}})}));
    add(With(Descriptor("cg", Cg, H::Vm, "Stage",
                        {Param("id", VariantType::String),
                         Param("image", VariantType::ResourceRef, true, {}, CommandEditorWidget::Resource)}),
             {Sample({{"id", "cg-1"}, {"image", kImage}, {"transition", "false"}})}));
    add(With(Descriptor("unlock", Unlock, H::Vm, "Progression",
                        {Param("kind", VariantType::String), Param("id", VariantType::String, true)},
                        W::Immediate, R::Boundary),
             {Sample({{"kind", "scene"}, {"id", "ending"}})}));
    add(With(Descriptor("speed", Speed, H::Vm, "Dialogue", {Param("value", VariantType::Integer, true)}),
             {Sample({{"value", "60"}})}));
    add(With(Descriptor("nvl", Nvl, H::Player, "Dialogue"), {Sample({})}));
    add(With(Descriptor("adv", Adv, H::Player, "Dialogue"), {Sample({})}));
    add(With(Descriptor("er", Er, H::Player, "Dialogue"), {Sample({})}));
    add(With(Descriptor("nvl_clear", NvlClear, H::Player, "Dialogue"), {Sample({})}));
    // Commands the Runtime IR adapter has always produced and the VM and
    // session executed, but the registry did not describe: Story [credits],
    // [face] and [motion]. Their parameters are what the adapter writes; none
    // is required, so every story that compiled before still compiles.
    add(With(Descriptor("credits", Credits, H::Vm, "Flow",
                        {Param("items", VariantType::Array), Param("ms", VariantType::Integer),
                         Param("skippable", VariantType::Bool), Param("size", VariantType::Integer),
                         Param("color", VariantType::String),
                         Param("font", VariantType::ResourceRef, false, {}, CommandEditorWidget::Resource)},
                        W::Timer),
             {Sample({{"ms", "1000"}, {"size", "24"}, {"color", "255,255,255,255"}},
                     {{"items", Variant(VariantArray{Variant(VariantObject{{"text", Str("Staff")},
                                                                           {"heading", Variant(true)}}),
                                                     Variant(VariantObject{{"text", Str("Aoi")}})})}})}));
    add(With(Descriptor("char_face", CharFace, H::Vm, "Stage",
                        {Param("id", VariantType::String, false, {}, CommandEditorWidget::Character),
                         Param("transition", VariantType::String), Param("faces", VariantType::Array),
                         Param("fade", VariantType::Integer)}),
             {Sample({{"id", "aoi"}, {"transition", "false"}},
                     {{"faces", Variant(VariantArray{Variant(
                                    VariantObject{{"base", Str("aoi-body")}, {"file", Str(kImage)}})})}})}));
    add(With(Descriptor("stage_motion", StageMotion, H::Session, "Animation",
                        {Param("path", VariantType::ResourceRef, false, {}, CommandEditorWidget::Resource),
                         Param("await", VariantType::Bool), Param("speed", VariantType::Number)},
                        W::Async),
             {Sample({{"path", "Content/Motion/sample.pxmotion"}})}));
    add(With(Descriptor("stage_motion_stop", StageMotionStop, H::Session, "Animation"), {Sample({})}));
    // Timed stage and camera changes are not waited out by a seek: it lands
    // them at their end state at once (Stage fast-forward; a flash or tone is
    // finished, a screen effect clip played to its end), so the Preview can
    // jump past them. A .pxanim clip and a stage motion still stop a seek.
    for (auto& descriptor : builtins)
        if (descriptor.rollbackPolicy == R::Reversible &&
            (descriptor.host == H::Vm || descriptor.opcode == ScreenTransition || descriptor.opcode == ScreenEffect))
            descriptor.seekSafe = true;
    return builtins;
}

struct BuiltinTable {
    std::vector<CommandDescriptor> descriptors;
    std::unordered_map<std::string_view, const CommandDescriptor*> byId;
    std::array<const CommandDescriptor*, static_cast<std::size_t>(CommandOpcode::Count)> byOpcode{};
};

}  // namespace

Status CommandRegistry::NormalizeAndValidateDescriptor(CommandDescriptor& descriptor) {
    if(descriptor.id.empty())return Status::Fail(SchemaError("PXSCHEMA7001","Command id cannot be empty",{}));
    std::unordered_set<std::string> names;
    for (const auto& parameter : descriptor.parameters) {
        if(parameter.name.empty()||!names.insert(parameter.name).second)
            return Status::Fail(SchemaError("PXSCHEMA7003",
                                            "Invalid or duplicate parameter in command " + descriptor.id, {},
                                            0, parameter.name));
        if((parameter.minimum||parameter.maximum)&&parameter.type!=VariantType::Integer&&parameter.type!=VariantType::Number)
            return Status::Fail(SchemaError(
                "PXSCHEMA7011",
                "Numeric range requires an integer or number parameter in command " + descriptor.id, {}, 0,
                parameter.name));
        if((parameter.minimum&&!std::isfinite(*parameter.minimum))||
           (parameter.maximum&&!std::isfinite(*parameter.maximum)))
            return Status::Fail(SchemaError(
                "PXSCHEMA7015", "Numeric range must use finite bounds in command " + descriptor.id, {}, 0,
                parameter.name));
        if(parameter.minimum&&parameter.maximum&&*parameter.minimum>*parameter.maximum)
            return Status::Fail(SchemaError("PXSCHEMA7012",
                                            "Parameter minimum exceeds maximum in command " + descriptor.id,
                                            {}, 0, parameter.name));
        if(!parameter.options.empty()&&parameter.type!=VariantType::String)
            return Status::Fail(SchemaError(
                "PXSCHEMA7013", "Parameter options require string type in command " + descriptor.id, {}, 0,
                parameter.name));
        std::unordered_set<std::string> options;
        for(const auto& option:parameter.options)if(option.empty()||!options.insert(option).second)
                return Status::Fail(
                    SchemaError("PXSCHEMA7016",
                                "Parameter options must be non-empty and unique in command " + descriptor.id,
                                {}, 0, parameter.name));
        if(!parameter.resourceType.empty()&&parameter.type!=VariantType::ResourceRef)
            return Status::Fail(SchemaError(
                "PXSCHEMA7017", "Resource filter requires a resource parameter in command " + descriptor.id,
                {}, 0, parameter.name));
        if (!EditorWidgetMatchesType(parameter.widget, parameter.type, !parameter.options.empty()))
            return Status::Fail(SchemaError(
                "PXSCHEMA7018", "Editor hint does not match parameter type in command " + descriptor.id, {},
                0, parameter.name));
        if (parameter.hasDefault && (!VariantMatchesType(parameter.defaultValue, parameter.type) ||
                                     !VariantMatchesConstraints(parameter.defaultValue, parameter)))
            return Status::Fail(SchemaError(
                "PXSCHEMA7014", "Parameter default does not satisfy its schema in command " + descriptor.id,
                {}, 0, parameter.name));
    }
    return Status::Ok();
}

namespace {

const BuiltinTable& Table() {
    static const BuiltinTable table = [] {
        BuiltinTable built;
        built.descriptors = MakeBuiltins();
        for (const auto& descriptor : built.descriptors) {
            // A malformed built-in table is an engine defect; the
            // consistency tests report which entry.
            if (descriptor.opcode == CommandOpcode::None) continue;
            built.byId.emplace(descriptor.id, &descriptor);
            auto& slot = built.byOpcode[static_cast<std::size_t>(descriptor.opcode)];
            if (!slot) slot = &descriptor;
        }
        return built;
    }();
    return table;
}

}  // namespace

std::span<const CommandDescriptor> CommandRegistry::BuiltinDescriptors() {
    return Table().descriptors;
}

const CommandDescriptor* CommandRegistry::FindBuiltin(const std::string_view id) {
    const auto& table = Table();
    const auto found = table.byId.find(id);
    return found == table.byId.end() ? nullptr : found->second;
}

const CommandDescriptor* CommandRegistry::BuiltinDescriptor(const CommandOpcode opcode) {
    const auto index = static_cast<std::size_t>(opcode);
    const auto& table = Table();
    return index < table.byOpcode.size() ? table.byOpcode[index] : nullptr;
}

CommandOpcode CommandRegistry::BuiltinOpcode(const std::string_view id) {
    const auto* descriptor = FindBuiltin(id);
    return descriptor ? descriptor->opcode : CommandOpcode::None;
}

Status CommandRegistry::Register(CommandDescriptor descriptor) {
    descriptor.opcode = CommandOpcode::None;
    descriptor.host = CommandHost::Extension;
    const Status valid = NormalizeAndValidateDescriptor(descriptor);
    if (!valid) return valid;
    if (Find(descriptor.id))
        return Status::Fail(SchemaError("PXSCHEMA7002", "Duplicate command id: " + descriptor.id, {}));
    m_byId[descriptor.id] = m_descriptors.size();
    m_descriptors.push_back(std::move(descriptor));
    ++m_generation;
    return Status::Ok();
}

Status CommandRegistry::ReplaceSource(const std::string_view sourceId,
                                      std::vector<CommandDescriptor> descriptors) {
    if (sourceId.empty())
        return Status::Fail(SchemaError("PXSCHEMA7020", "Command source id cannot be empty", {}));
    std::unordered_set<std::string> incoming;
    for (auto& descriptor : descriptors) {
        descriptor.sourceId = std::string(sourceId);
        descriptor.opcode = CommandOpcode::None;
        descriptor.host = CommandHost::Extension;
        const Status valid = NormalizeAndValidateDescriptor(descriptor);
        if (!valid) return valid;
        if (!incoming.insert(descriptor.id).second)
            return Status::Fail(SchemaError("PXSCHEMA7002", "Duplicate command id: " + descriptor.id, {}));
        if (const auto* current = Find(descriptor.id);
            current && current->sourceId != sourceId)
            return Status::Fail(SchemaError("PXSCHEMA7002", "Duplicate command id: " + descriptor.id, {}));
    }

    std::vector<CommandDescriptor> next;
    next.reserve(m_descriptors.size() + descriptors.size());
    for (auto& descriptor : m_descriptors)
        if (descriptor.sourceId != sourceId) next.push_back(std::move(descriptor));
    for (auto& descriptor : descriptors) next.push_back(std::move(descriptor));
    m_descriptors = std::move(next);
    Reindex();
    return Status::Ok();
}

Status CommandRegistry::RemoveSource(const std::string_view sourceId) {
    if (sourceId.empty()) return Status::Ok();
    std::erase_if(m_descriptors, [&](const CommandDescriptor& descriptor) {
        return descriptor.sourceId == sourceId;
    });
    Reindex();
    return Status::Ok();
}

void CommandRegistry::Reindex() {
    m_byId.clear();
    for (std::size_t index = 0; index < m_descriptors.size(); ++index)
        m_byId[m_descriptors[index].id] = index;
    ++m_generation;
}

const CommandDescriptor* CommandRegistry::Find(std::string_view id) const {
    if (const auto* builtin = FindBuiltin(id)) return builtin;
    const auto found = m_byId.find(id);
    return found == m_byId.end() ? nullptr : &m_descriptors[found->second];
}

std::vector<const CommandDescriptor*> CommandRegistry::Descriptors() const {
    std::vector<const CommandDescriptor*> all;
    const auto builtins = BuiltinDescriptors();
    all.reserve(builtins.size() + m_descriptors.size());
    for (const auto& descriptor : builtins) all.push_back(&descriptor);
    for (const auto& descriptor : m_descriptors) all.push_back(&descriptor);
    return all;
}

Status CommandRegistry::Validate(const Command& command, const std::string& sourcePath) const {
    const auto* descriptor = Find(command.type);
    if (!descriptor)
        return Status::Fail(
            SchemaError("PXSCHEMA7004", "Unknown command: " + command.type, sourcePath, command.line));
    Status status;
    std::unordered_set<std::string> accepted;
    for (const auto& parameter : descriptor->parameters) {
        accepted.insert(parameter.name);
        const std::string* value = command.Find(parameter.name);
        const Variant* typed = command.FindTyped(parameter.name);
        if (!value && !typed) {
            if (parameter.required)
                status.Add(SchemaError(
                    "PXSCHEMA7005", "Missing required parameter '" + parameter.name + "' for " + command.type,
                    sourcePath, command.line, parameter.name));
            continue;
        }
        if (typed &&
            (!VariantMatchesType(*typed, parameter.type) || !VariantMatchesConstraints(*typed, parameter)))
            status.Add(SchemaError("PXSCHEMA7008",
                                   "Wrong typed value for " + command.type + "." + parameter.name, sourcePath,
                                   command.line, parameter.name));
        else if (value && !StringMatchesType(*value, parameter))
            status.Add(SchemaError("PXSCHEMA7006", "Invalid value for " + command.type + "." + parameter.name,
                                   sourcePath, command.line, parameter.name));
    }
    // "$result" and its type are where the Story keeps an extension
    // command's result (`-> name`), not parameters.
    if(!descriptor->allowAdditionalParameters)for(const auto& arg:command.args)if(!accepted.contains(arg.key)&&!arg.key.starts_with('$'))
                status.Add(SchemaError("PXSCHEMA7007",
                                       "Unknown parameter '" + arg.key + "' for " + command.type, sourcePath,
                                       command.line, arg.key));
    if (!descriptor->allowAdditionalParameters)
        for (const auto& [name, _] : command.typedArgs)
            if (!accepted.contains(name))
                status.Add(SchemaError("PXSCHEMA7007",
                                       "Unknown typed parameter '" + name + "' for " + command.type,
                                       sourcePath, command.line, name));
    // A choice without a target goes on after its block.
    if((command.type=="jump"||command.type=="call")&&
       !command.Has("target")&&
       !(command.FindTyped("targetScenario")&&command.FindTyped("targetEntry")))
        status.Add(SchemaError("PXSCHEMA7005", "Command requires an explicit target", sourcePath,
                               command.line, "target"));
    return status;
}

Status CommandRegistry::ValidateParameters(std::string_view commandId, const VariantObject& parameters,
                                           const std::string& sourcePath, const Uuid& nodeId) const {
    const auto* descriptor = Find(commandId);
    if (!descriptor)
        return Status::Fail(SchemaError("PXSCHEMA7004", "Unknown command: " + std::string(commandId),
                                        sourcePath, 0, {}, nodeId));
    Status status;
    std::unordered_set<std::string> accepted;
    for (const auto& parameter : descriptor->parameters) {
        accepted.insert(parameter.name);
        auto found = parameters.find(parameter.name);
        if (found == parameters.end()) {
            if (parameter.required)
                status.Add(SchemaError("PXSCHEMA7005",
                                       "Missing required parameter '" + parameter.name + "' for " +
                                           std::string(commandId),
                                       sourcePath, 0, parameter.name, nodeId));
            continue;
        }
        if (!VariantMatchesType(found->second, parameter.type) ||
            !VariantMatchesConstraints(found->second, parameter))
            status.Add(SchemaError("PXSCHEMA7008",
                                   "Wrong typed value for " + std::string(commandId) + "." + parameter.name,
                                   sourcePath, 0, parameter.name, nodeId));
        else if(parameter.required && parameter.type==VariantType::String && found->second.TryGet<std::string>()->empty())
            status.Add(
                SchemaError("PXSCHEMA7009",
                            "Required string is empty for " + std::string(commandId) + "." + parameter.name,
                            sourcePath, 0, parameter.name, nodeId));
        else if(parameter.required && parameter.type==VariantType::ResourceRef && found->second.TryGet<ResourceRefValue>()->id.Empty())
            status.Add(SchemaError("PXSCHEMA7010",
                                   "Required resource is not selected for " + std::string(commandId) + "." +
                                       parameter.name,
                                   sourcePath, 0, parameter.name, nodeId));
    }
    if (!descriptor->allowAdditionalParameters)
        for (const auto& [name, _] : parameters)
            if (!accepted.contains(name))
                status.Add(SchemaError("PXSCHEMA7007",
                                       "Unknown parameter '" + name + "' for " + std::string(commandId),
                                       sourcePath, 0, name, nodeId));
    if (commandId == "branch") {
        const auto expression = parameters.find("expression");
        if (expression != parameters.end() && expression->second.Type() == VariantType::Object) {
            const auto parsed = ExpressionFromValue(expression->second, sourcePath);
            if (!parsed)
                for (auto diagnostic : parsed.Diagnostics()) {
                    diagnostic.source.nodeId = nodeId.ToString();
                    diagnostic.source.property = "expression";
                    status.Add(std::move(diagnostic));
                }
        }
    }
    if (commandId == "jump" || commandId == "call") {
        const bool local = parameters.contains("target");
        const bool story = parameters.contains("targetScenario") && parameters.contains("targetEntry");
        if (!local && !story)
            status.Add(SchemaError("PXSCHEMA7005", "Node requires a local or Story Map target", sourcePath, 0,
                                   "target", nodeId));
    }
    return status;
}

Status CommandRegistry::ValidateDescriptor(CommandDescriptor descriptor) {
    return NormalizeAndValidateDescriptor(descriptor);
}

CommandRegistry& CommandRegistry::Global() {
    static CommandRegistry registry;
    return registry;
}
const CommandRegistry& CommandRegistry::Builtins() {
    static const CommandRegistry registry;
    return registry;
}

}  // namespace px::vn
