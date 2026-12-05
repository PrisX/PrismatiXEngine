#include "Engine/Session/RuntimeIrAdapter.h"
#include "Engine/SDK/RuntimeIrView.h"
#include "Engine/Audio/AudioEngine.h"
#include "Engine/Graphics/AssetCache.h"
#include "Engine/Graphics/Renderer2D.h"
#include "Engine/IO/VFS.h"
#include "Engine/Text/Typography.h"
#include "Engine/UI/GalgameUI.h"
#include "Engine/VN/Commands/CommandRegistry.h"
#include "Engine/VN/Runtime/Backlog.h"
#include "Engine/VN/Runtime/Dialogue.h"
#include "Engine/VN/Runtime/Stage.h"
#include "Engine/VN/Runtime/VariableStore.h"
#include "Engine/VN/Runtime/VM.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <fstream>
#include <iostream>
#include <optional>
#include <set>

#include <nlohmann/json.hpp>

namespace {

px::sdk::RuntimeIrOperation Operation(
    std::string id, std::string kind,
    std::unordered_map<std::string, std::string> arguments = {},
    const std::uint32_t sourceLine = 0) {
    return {id, id, sourceLine, std::move(kind), {}, std::move(arguments)};
}

// Compiles a document as the public API does and, through its binary form,
// as the Player does (CompileRuntimeIr of ParseRuntimeIrView): both must give
// the same program, command for command.
px::vn::Program CompileRuntimeIrBothWays(const px::sdk::RuntimeIrDocument& document) {
    px::vn::Program program = px::CompileRuntimeIr(document);
    px::sdk::RuntimeIrDocument numbered = document;
    // The binary form always carries sourceLine; the adapter reads 0 as index + 1.
    for (std::size_t index = 0; index < numbered.operations.size(); ++index)
        if (numbered.operations[index].sourceLine == 0)
            numbered.operations[index].sourceLine = static_cast<std::uint32_t>(index + 1);
    const std::string bytes = px::sdk::SerializeRuntimeIr(numbered);
    const auto view = px::sdk::ParseRuntimeIrView(bytes);
    // Documents the contract refuses (a structural kind) never reach the adapter.
    if (!view.Valid()) return program;
    const px::vn::Program viewed =
        px::CompileRuntimeIr(view.document, px::vn::CommandRegistry::Global());
    assert(viewed.documentId == program.documentId);
    assert(viewed.errors == program.errors);
    assert(viewed.labels == program.labels);
    assert(viewed.branch == program.branch);
    assert(viewed.code.size() == program.code.size());
    for (std::size_t index = 0; index < program.code.size(); ++index) {
        const auto& a = program.code[index];
        const auto& b = viewed.code[index];
        assert(a.type == b.type && a.line == b.line && a.opcode == b.opcode);
        assert(a.sourceId == b.sourceId && a.operationId == b.operationId);
        assert(a.args.size() == b.args.size());
        for (std::size_t argument = 0; argument < a.args.size(); ++argument)
            assert(a.args[argument].key == b.args[argument].key &&
                   a.args[argument].value == b.args[argument].value);
        assert(a.typedArgs.size() == b.typedArgs.size());
        for (const auto& [name, value] : a.typedArgs) {
            const auto found = b.typedArgs.find(name);
            assert(found != b.typedArgs.end() && found->second == value);
        }
    }
    return program;
}

}  // namespace

int main() {
    px::vn::CommandDescriptor typedDescriptor;
    typedDescriptor.id = "game.setMood";
    typedDescriptor.displayName = "Set Mood";
    typedDescriptor.allowAdditionalParameters = false;
    px::vn::CommandParameterDescriptor mode;
    mode.name = "mood";
    mode.label = "Mood";
    mode.type = px::VariantType::String;
    mode.defaultValue = px::Variant("calm");
    mode.hasDefault = true;
    mode.required = true;
    mode.options = {"calm", "tense"};
    typedDescriptor.parameters.push_back(std::move(mode));
    px::vn::CommandParameterDescriptor amount;
    amount.name = "strength";
    amount.label = "Strength";
    amount.type = px::VariantType::Number;
    amount.minimum = 0.0;
    amount.maximum = 1.0;
    typedDescriptor.parameters.push_back(std::move(amount));
    px::vn::CommandParameterDescriptor enabled;
    enabled.name = "enabled";
    enabled.label = "Enabled";
    enabled.type = px::VariantType::Bool;
    enabled.defaultValue = px::Variant(true);
    enabled.hasDefault = true;
    typedDescriptor.parameters.push_back(std::move(enabled));
    px::vn::CommandParameterDescriptor asset;
    asset.name = "asset";
    asset.label = "Asset";
    asset.type = px::VariantType::ResourceRef;
    typedDescriptor.parameters.push_back(std::move(asset));
    const auto addParameter = [&typedDescriptor](std::string name,
                                                  const px::VariantType type) {
        px::vn::CommandParameterDescriptor parameter;
        parameter.name = std::move(name);
        parameter.label = parameter.name;
        parameter.type = type;
        typedDescriptor.parameters.push_back(std::move(parameter));
    };
    addParameter("target", px::VariantType::Uuid);
    addParameter("offset", px::VariantType::Vec2);
    addParameter("bounds", px::VariantType::Rect);
    addParameter("tint", px::VariantType::Color);
    addParameter("tags", px::VariantType::Array);
    addParameter("metadata", px::VariantType::Object);
    const auto registration =
        px::vn::CommandRegistry::Global().Register(std::move(typedDescriptor));
    assert(registration.IsOk());

    px::sdk::RuntimeIrDocument document;
    document.documentId = "scene-document";
    document.committedRevision = 4;
    document.operations = {
        Operation("scene", "scene", {{"title", "雨夜"}}),
        Operation("set", "setVariable",
                  {{"name", "affection"}, {"value", "3"}, {"scope", "profile"}, {"type", "integer"}}),
        Operation(
            "if", "condition",
            {{"expression",
              R"({"kind":"binary","op":"and","left":{"kind":"binary","op":"greater-equal",)"
              R"("left":{"kind":"variable","name":"affection"},"right":{"kind":"literal","value":3}},)"
              R"("right":{"kind":"unary","op":"not","operand":{"kind":"binary","op":"less",)"
              R"("left":{"kind":"variable","name":"affection"},"right":{"kind":"literal","value":3}}}})"}}),
        Operation("say-true", "dialogue", {{"speaker", "雪"}, {"text", "你還記得。"}}, 47),
        Operation("literal-speaker", "dialogue", {{"speaker", "村雨"}, {"character", ""}, {"text", "早安，主人。"}}),
        Operation("else", "else"),
        Operation("say-false", "dialogue", {{"speaker", "雪"}, {"text", "你忘了。"}}),
        Operation("end", "endCondition"),
        Operation("voice", "voice", {{"asset", "yuki/001.ogg"}}),
        Operation(
            "typed-action", "customNode",
            {{"type", "action"},
             {"value",
              R"({"id":"demo.typed","arguments":{"amount":2,"asset":"asset:33333333-3333-4333-8333-333333333333"}})"}}),
        Operation("wait", "wait", {{"duration", "0.4s"}}),
    };

    const px::vn::Program program = CompileRuntimeIrBothWays(document);
    for (const auto& error : program.errors) std::cerr << error << '\n';
    assert(program.errors.empty());
    assert(program.code.front().type == "chapter");
    assert(program.code.front().sourceId == "scene");
    assert(program.code[1].type == "var");
    const auto* profileScope = program.code[1].FindTyped("scope");
    assert(profileScope && profileScope->TryGet<std::string>() &&
           *profileScope->TryGet<std::string>() == "profile");
    const auto* profileValue = program.code[1].FindTyped("value");
    assert(profileValue && profileValue->TryGet<std::int64_t>() &&
           *profileValue->TryGet<std::int64_t>() == 3);
    assert(program.code[2].type == "branch");
    assert(program.code[2].FindTyped("expression") != nullptr);
    bool foundMappedLine = false;
    for (const auto& command : program.code) {
        if (command.Get("value") == "你還記得。") {
            foundMappedLine = true;
            assert(command.line == 47);
            assert(command.sourceId == "say-true");
        }
    }
    assert(foundMappedLine);
    const auto literalSay = std::find_if(
        program.code.begin(), program.code.end(), [](const auto& command) {
            return command.sourceId == "literal-speaker";
        });
    assert(literalSay != program.code.end());
    assert(literalSay->type == "say");
    assert(literalSay->Get("speaker") == "村雨");
    assert(literalSay->Get("char").empty());
    assert(literalSay->Get("value") == "早安，主人。");
    assert(program.LabelIndex("@if-else-if") >= 0);
    assert(program.LabelIndex("@if-end-if") >= 0);
    assert(program.code.back().type == "wait");
    assert(program.code.back().Get("ms") == "400");
    assert(program.code[program.code.size() - 2].type == "action");
    assert(program.code[program.code.size() - 2].Get("value").find("demo.typed") !=
           std::string::npos);
    const auto* actionArguments =
        program.code[program.code.size() - 2].FindTyped("arguments");
    const auto* actionObject = actionArguments ? actionArguments->AsObject() : nullptr;
    assert(actionObject != nullptr);
    assert(actionObject->at("amount").TryGet<std::int64_t>() != nullptr);
    assert(*actionObject->at("amount").TryGet<std::int64_t>() == 2);
    assert(actionObject->at("asset").TryGet<std::string>() != nullptr);
    assert(*actionObject->at("asset").TryGet<std::string>() ==
           "asset:33333333-3333-4333-8333-333333333333");

    px::sdk::RuntimeIrDocument authoredLabelDocument;
    authoredLabelDocument.documentId = "authored-label-alias";
    authoredLabelDocument.committedRevision = 1;
    auto authoredLabel = Operation(
        "replay-label", "label", {{"target", "pxscene.label.1234567890abcdef"}});
    authoredLabel.text = "*replay.yoshino.after";
    authoredLabelDocument.operations = {authoredLabel};
    const px::vn::Program authoredLabelProgram =
        CompileRuntimeIrBothWays(authoredLabelDocument);
    assert(authoredLabelProgram.errors.empty());
    assert(authoredLabelProgram.LabelIndex("@pxscene.label.1234567890abcdef") >= 0);
    assert(authoredLabelProgram.LabelIndex("replay.yoshino.after") ==
           authoredLabelProgram.LabelIndex("@pxscene.label.1234567890abcdef"));

    px::sdk::RuntimeIrDocument typedVariableDocument;
    typedVariableDocument.documentId = "typed-variables";
    typedVariableDocument.committedRevision = 1;
    typedVariableDocument.operations = {
        Operation("number", "setVariable",
                  {{"name", "ratio"}, {"value", "5"},
                   {"scope", "session"}, {"type", "number"}}),
        Operation("empty", "setVariable",
                  {{"name", "route"}, {"value", ""},
                   {"scope", "profile"}, {"type", "string"}}),
    };
    const px::vn::Program typedVariableProgram =
        CompileRuntimeIrBothWays(typedVariableDocument);
    assert(typedVariableProgram.errors.empty());
    assert(typedVariableProgram.code.size() == 2);
    assert(typedVariableProgram.code[0].FindTyped("value") &&
           typedVariableProgram.code[0].FindTyped("value")->TryGet<double>());
    assert(typedVariableProgram.code[1].FindTyped("value") &&
           typedVariableProgram.code[1].FindTyped("value")->TryGet<std::string>() &&
           typedVariableProgram.code[1].FindTyped("value")
               ->TryGet<std::string>()->empty());

    px::sdk::RuntimeIrDocument invalidVariableDocument;
    invalidVariableDocument.documentId = "invalid-variables";
    invalidVariableDocument.committedRevision = 1;
    invalidVariableDocument.operations = {
        Operation("bad-scope", "setVariable",
                  {{"name", "flag"}, {"value", "true"},
                   {"scope", "temporary"}, {"type", "boolean"}}),
        Operation("bad-value", "setVariable",
                  {{"name", "score"}, {"value", "3.5"},
                   {"scope", "profile"}, {"type", "integer"}}),
    };
    const px::vn::Program invalidVariableProgram =
        CompileRuntimeIrBothWays(invalidVariableDocument);
    assert(invalidVariableProgram.code.empty());
    assert(invalidVariableProgram.errors.size() == 2);

    px::sdk::RuntimeIrDocument fragmentDocument;
    fragmentDocument.documentId = "fragment-scene";
    fragmentDocument.committedRevision = 2;
    fragmentDocument.operations = {
        Operation("root", "scene", {{"title", "Fragment Test"}}),
        Operation("call", "callFragment", {{"target", "greeting"}}),
        Operation("end-story", "endStory"),
        Operation("fragment", "fragment", {{"target", "greeting"}}),
        Operation("fragment-say", "narration", {{"text", "Hello"}}),
        Operation("fragment-return", "return"),
    };
    const px::vn::Program fragmentProgram = CompileRuntimeIrBothWays(fragmentDocument);
    for (const auto& error : fragmentProgram.errors) std::cerr << error << '\n';
    assert(fragmentProgram.errors.empty());
    assert(fragmentProgram.LabelIndex("@greeting") >= 0);
    assert(fragmentProgram.LabelIndex("@document-end") >= 0);
    bool foundCall = false;
    bool foundReturn = false;
    for (const auto& command : fragmentProgram.code) {
        foundCall = foundCall || command.type == "call";
        foundReturn = foundReturn || command.type == "return";
    }
    assert(foundCall);
    assert(foundReturn);

    px::sdk::RuntimeIrDocument typedCommandDocument;
    typedCommandDocument.documentId = "typed-command";
    typedCommandDocument.committedRevision = 3;
    typedCommandDocument.operations = {
        Operation("typed-command", "customNode",
                  {{"type", "game.setMood"}, {"value", R"({"mood":"tense","strength":0.75})"}}),
        Operation(
            "typed-command-composite", "customNode",
            {{"type", "game.setMood"},
             {"value",
              R"({"strength":0.5,"asset":{"uuid":"11111111-1111-4111-8111-111111111111","kind":"uiImage",)"
              R"("name":"Portrait"},"target":"22222222-2222-4222-8222-222222222222","offset":[12,-4],)"
              R"("bounds":[0,0,100,50],"tint":[255,128,64,255],"tags":["story","night"],)"
              R"("metadata":{"nested":{"keep":true}}})"}}),
        Operation("opaque-command", "customNode",
                  {{"type", "removed.command"}, {"value", R"({"future":{"keep":true}})"}}),
    };
    const px::vn::Program typedCommandProgram = CompileRuntimeIrBothWays(typedCommandDocument);
    for (const auto& error : typedCommandProgram.errors) std::cerr << error << '\n';
    assert(typedCommandProgram.errors.empty());
    assert(typedCommandProgram.code.size() == 3);
    const auto& typedCommand = typedCommandProgram.code[0];
    assert(typedCommand.type == "game.setMood");
    assert(typedCommand.Get("mood") == "tense");
    assert(typedCommand.FindTyped("strength") &&
           *typedCommand.FindTyped("strength")->TryGet<double>() == 0.75);
    assert(typedCommand.FindTyped("enabled") &&
           *typedCommand.FindTyped("enabled")->TryGet<bool>());
    const auto& compositeCommand = typedCommandProgram.code[1];
    assert(compositeCommand.Get("mood") == "calm");
    assert(compositeCommand.FindTyped("enabled") &&
           *compositeCommand.FindTyped("enabled")->TryGet<bool>());
    const auto* resource = compositeCommand.FindTyped("asset");
    assert(resource && resource->TryGet<px::ResourceRefValue>() &&
           resource->TryGet<px::ResourceRefValue>()->id.ToString() ==
               "11111111-1111-4111-8111-111111111111");
    assert(compositeCommand.FindTyped("target") &&
           compositeCommand.FindTyped("target")->TryGet<px::Uuid>() &&
           compositeCommand.FindTyped("target")->TryGet<px::Uuid>()->ToString() ==
               "22222222-2222-4222-8222-222222222222");
    assert(compositeCommand.FindTyped("offset") &&
           compositeCommand.FindTyped("offset")->TryGet<px::Vec2>() &&
           compositeCommand.FindTyped("offset")->TryGet<px::Vec2>()->x == 12.0f &&
           compositeCommand.FindTyped("offset")->TryGet<px::Vec2>()->y == -4.0f);
    assert(compositeCommand.FindTyped("bounds") &&
           compositeCommand.FindTyped("bounds")->TryGet<px::Rect>() &&
           compositeCommand.FindTyped("bounds")->TryGet<px::Rect>()->w == 100.0f);
    assert(compositeCommand.FindTyped("tint") &&
           compositeCommand.FindTyped("tint")->TryGet<px::Color>() &&
           compositeCommand.FindTyped("tint")->TryGet<px::Color>()->g == 128);
    assert(compositeCommand.FindTyped("tags") &&
           compositeCommand.FindTyped("tags")->AsArray() &&
           compositeCommand.FindTyped("tags")->AsArray()->size() == 2);
    assert(compositeCommand.FindTyped("metadata") &&
           compositeCommand.FindTyped("metadata")->AsObject() &&
           compositeCommand.FindTyped("metadata")->AsObject()->contains("nested"));
    assert(typedCommandProgram.code[2].type == "removed.command");
    assert(typedCommandProgram.code[2].Get("value") ==
           R"({"future":{"keep":true}})");

    px::sdk::RuntimeIrDocument invalidTypedCommandDocument;
    invalidTypedCommandDocument.documentId = "invalid-typed-command";
    invalidTypedCommandDocument.committedRevision = 1;
    invalidTypedCommandDocument.operations = {
        Operation("invalid", "customNode",
                  {{"type", "game.setMood"},
                   {"value", R"({"mood":"removed","strength":2,"extra":true})"}}),
    };
    const px::vn::Program invalidTypedCommandProgram =
        CompileRuntimeIrBothWays(invalidTypedCommandDocument);
    assert(!invalidTypedCommandProgram.errors.empty());

    px::sdk::RuntimeIrDocument parityDocument;
    parityDocument.documentId = "narrative-parity";
    parityDocument.committedRevision = 9;
    parityDocument.operations = {
        Operation("dialogue", "dialogue",
                  {{"character", "yuki"},
                   {"text", "Don't forget me."},
                   {"color", "255,240,230,255"},
                   {"outline", "0,0,0,255"},
                   {"speed", "36"},
                   {"effect", "shake"},
                   {"voice", "asset:voice-id"}}),
        Operation("character", "showCharacter",
                  {{"character", "yuki"},
                   {"sprite", "asset:sprite-id"},
                   {"expression", "smile"},
                   {"position", "1"},
                   {"x", "-24"},
                   {"y", "12"},
                    {"scale", "1.25"},
                    {"transition", "none"}}),
        Operation("character-move", "timeline",
                  {{"mode", "move"},
                   {"target", "yuki"},
                   {"position", "3"},
                   {"x", "-48"},
                   {"y", "32"},
                   {"scale", "1"},
                   {"duration", "450ms"},
                   {"ease", "easeInOut"},
                   {"wait", "true"}}),
        Operation("add", "setVariable", {{"name", "affection"}, {"add", "2"}}),
        Operation("transition", "background",
                  {{"asset", "asset:background-id"},
                   {"transition", "wipe"},
                   {"rule", "asset:rule-id"},
                   {"duration", "0.6s"},
                   {"softness", "0.25"}}),
        Operation("animate", "timeline",
                  {{"mode", "animate"},
                   {"target", "yuki"},
                   {"x", "20"},
                   {"y", "0"},
                   {"scale", "1"},
                   {"alpha", "192"},
                   {"duration", "600ms"},
                   {"ease", "outCubic"},
                   {"wait", "true"}}),
        Operation("route", "ui", {{"route", "settings"}, {"operation", "modal"}}),
    };
    const px::vn::Program parityProgram = CompileRuntimeIrBothWays(parityDocument);
    for (const auto& error : parityProgram.errors) std::cerr << error << '\n';
    const auto check = [](const bool condition, const char* message) {
        if (!condition) std::cerr << "Narrative parity adapter failure: " << message << '\n';
        return condition;
    };
    if (!check(parityProgram.errors.empty(), "program must compile") ||
        !check(parityProgram.code.size() == 8, "expected eight commands") ||
        !check(parityProgram.code[0].type == "say", "dialogue command") ||
        !check(parityProgram.code[0].Get("char") == "yuki", "dialogue character") ||
        !check(parityProgram.code[0].Get("voice") == "asset:voice-id", "dialogue voice") ||
        !check(parityProgram.code[0].Get("effect") == "shake", "dialogue effect") ||
        !check(parityProgram.code[1].type == "char", "character command") ||
        !check(parityProgram.code[1].Get("file") == "asset:sprite-id", "sprite override") ||
         !check(parityProgram.code[1].Get("transition") == "false", "explicit instant character swap") ||
        !check(parityProgram.code[1].Get("pos") == "1", "position slot") ||
        !check(parityProgram.code[2].type == "char_move", "character move command") ||
        !check(parityProgram.code[2].Get("pos") == "3", "move position slot") ||
        !check(parityProgram.code[2].Get("x") == "-48", "move horizontal offset") ||
        !check(parityProgram.code[2].Get("duration") == "450", "move duration") ||
        !check(parityProgram.code[2].Get("wait") == "true", "move wait policy") ||
        !check(parityProgram.code[3].type == "var", "variable command") ||
        !check(parityProgram.code[3].FindTyped("add") != nullptr, "typed add") ||
        !check(parityProgram.code[4].type == "bg", "background command") ||
        !check(parityProgram.code[4].Get("time") == "600", "background time") ||
        !check(parityProgram.code[4].Get("transition") == "false", "background changes under the wipe") ||
        !check(parityProgram.code[5].type == "screen_transition", "the wipe follows the background") ||
        !check(parityProgram.code[5].Get("style") == "wipe", "wipe style") ||
        !check(parityProgram.code[5].Get("rule") == "asset:rule-id", "wipe rule") ||
        !check(parityProgram.code[5].Get("softness") == "0.25", "wipe softness") ||
        !check(parityProgram.code[5].Get("wait").empty(), "a background wipe holds the story like [transition]") ||
        !check(parityProgram.code[6].type == "anim", "actor animation command") ||
        !check(parityProgram.code[6].Get("alpha") == "192", "animation alpha") ||
        !check(parityProgram.code[6].Get("wait") == "true", "animation wait") ||
        !check(parityProgram.code[7].type == "route", "route command") ||
        !check(parityProgram.code[7].Get("route") == "settings", "route id") ||
        !check(parityProgram.code[7].Get("operation") == "modal", "route operation")) {
        return 1;
    }

    // Keep this list mechanically tied to the published schema.  Adding a
    // RuntimeIR kind without an executable lowering case must make CI red.
    std::ifstream schemaInput(PRISMATIX_RUNTIME_IR_SCHEMA_PATH,
                              std::ios::binary);
    assert(schemaInput.good());
    nlohmann::json schema;
    schemaInput >> schema;
    std::set<std::string> schemaKinds;
    for (const auto& kind : schema.at("properties").at("operations")
                                .at("items").at("properties").at("kind")
                                .at("enum")) {
        schemaKinds.insert(kind.get<std::string>());
    }
    const std::set<std::string> exercisedKinds{
        "scene",          "fragment",       "callFragment", "return",
        "endStory",       "dialogue",       "narration",    "choiceOption",
        "background",     "showCharacter",  "hideCharacter", "hideCharacters", "voice",
        "bgm",            "stopBgm",        "soundEffect",  "ambience",
        "stopAmbience",   "video",          "setVariable",    "condition",
        "else",           "endCondition",   "label",        "jump",
        "wait",           "timeline",       "effect",       "shake",        "ui",
        "hudVisibility",  "unlock",         "customNode",   "camera",
        "actorAction",    "stopSoundEffect", "stopVoice",
        "image",          "hideImage",      "transition",  "textMode",
        "autoMode",       "skipControl",     "musicControl",
    };
    assert(schemaKinds == exercisedKinds);

    px::sdk::RuntimeIrDocument allKindsDocument;
    allKindsDocument.documentId = "all-runtime-kinds";
    allKindsDocument.committedRevision = 1;
    allKindsDocument.operations = {
        Operation("all-scene", "scene", {{"title", "Conformance"}}),
        Operation("all-dialogue", "dialogue", {{"speaker", "A"}, {"text", "D"}}),
        Operation("all-narration", "narration", {{"text", "N"}}),
        Operation("all-choice", "choiceOption", {{"text", "Continue"}, {"target", "end"}}),
        Operation("all-background", "background", {{"asset", "bg.png"}}),
        Operation("all-show", "showCharacter", {{"character", "hero"}, {"sprite", "hero.png"}}),
        Operation("all-show-auto", "showCharacter", {{"character", "hero"},
            {"sprite", "hero-expression.pxportrait"}, {"transition", "auto"}}),
        Operation("all-hide", "hideCharacter", {{"character", "hero"}}),
        Operation("all-hide-characters", "hideCharacters", {{"transition", "none"}}),
        Operation("all-voice", "voice", {{"asset", "voice.ogg"}}),
        Operation("all-bgm", "bgm", {{"asset", "music-intro.ogg"},
                                      {"queue", R"(["music.ogg"])"},
                                      {"loopStart", "12.5s"},
                                      {"fade", "150ms"}}),
        Operation("all-music-control", "musicControl", {{"op", "next"}, {"fade", "1s"}}),
        Operation("all-bgm-once", "bgm", {{"asset", "sting.ogg"},
                                           {"loop", "false"}}),
        Operation("all-stop-bgm", "stopBgm", {{"fade", "100ms"}}),
        Operation("all-se", "soundEffect", {{"asset", "click.wav"}}),
        Operation("all-ambience", "ambience", {{"asset", "wind.ogg"},
                                                {"fade", "50ms"}, {"loop", "false"}}),
        Operation("all-stop-ambience", "stopAmbience", {{"fade", "25ms"}}),
        Operation("all-video", "video", {{"asset", "op.mp4"}, {"skippable", "true"}}),
        Operation("all-set", "setVariable", {{"name", "flag"}, {"value", "true"}}),
        Operation("all-if", "condition", {{"expression", "true"}}),
        Operation("all-if-body", "narration", {{"text", "yes"}}),
        Operation("all-else", "else"),
        Operation("all-else-body", "narration", {{"text", "no"}}),
        Operation("all-endif", "endCondition"),
        Operation("all-label", "label", {{"target", "end"}}),
        Operation("all-jump", "jump", {{"target", "end"}}),
        Operation("all-wait", "wait", {{"duration", "1ms"}}),
        Operation("all-timeline-asset", "timeline", {{"timeline", "intro.pxanim"},
                                                    {"await", "true"}, {"speed", "1.25"}}),
        Operation("all-stage-motion", "timeline", {{"mode", "stage-motion"},
            {"timeline", "intro.pxmotion"}, {"await", "true"}, {"speed", "1.5"}}),
        Operation("all-stage-motion-stop", "timeline", {{"mode", "stage-motion-stop"}}),
        Operation("all-timeline-inline", "timeline", {{"mode", "animate"}, {"target", "hero"}, {"x", "4"}, {"duration", "1ms"}}),
        Operation("all-effect", "effect", {{"value", "fade"}}),
        Operation("all-shake", "shake", {{"duration", "250ms"}, {"amplitude", "15"}}),
        Operation("all-ui", "ui", {{"route", "title"}, {"operation", "replace"}}),
        Operation("all-hud", "hudVisibility", {{"visible", "false"}, {"time", "0.5s"}}),
        Operation("all-act", "actorAction", {{"character", "hero"}, {"preset", "nod"},
            {"size", "8"}, {"time", "150ms"}, {"loop", "2"}, {"ease", "out"}}),
        Operation("all-stop-se", "stopSoundEffect", {{"fade", "200ms"}}),
        Operation("all-stop-voice", "stopVoice"),
        Operation("all-unlock", "unlock", {{"kind", "cg"}, {"id", "ev101a"}}),
        Operation("all-custom", "customNode", {{"type", "nvl"}, {"value", "{}"}}),
        Operation("all-camera", "camera", {{"value", "pan"}}),
        Operation("all-text-mode", "textMode", {{"mode", "nvl"}}),
        Operation("all-auto-mode", "autoMode", {{"mode", "on"}, {"speed", "20"},
            {"wait", "2.5s"}, {"lock", "true"}}),
        Operation("all-skip-control", "skipControl", {{"op", "disable"}}),
        Operation("all-image", "image", {{"name", "cg"}, {"asset", "cg.png"},
            {"x", "-10"}, {"zoom", "0.5"}, {"anchor", "10,20"}, {"alpha", "128"},
            {"z", "9"}, {"duration", "300ms"}, {"fromAlpha", "0"}}),
        Operation("all-hide-image", "hideImage", {{"name", "*"}, {"duration", "1s"}}),
        Operation("all-transition", "transition", {{"duration", "0.5s"}, {"style", "wipe"},
            {"rule", "rule.png"}, {"softness", "0.2"}, {"wait", "false"}}),
        Operation("all-call", "callFragment", {{"target", "fragment"}}),
        Operation("all-end-story", "endStory"),
        Operation("all-fragment", "fragment", {{"target", "fragment"}}),
        Operation("all-return", "return"),
    };
    const px::vn::Program allKindsProgram =
        CompileRuntimeIrBothWays(allKindsDocument);
    for (const auto& error : allKindsProgram.errors) std::cerr << error << '\n';
    assert(allKindsProgram.errors.empty());
    assert(std::ranges::any_of(allKindsProgram.code, [](const auto& command) {
        return command.type == "auto_mode" && command.Get("wait") == "2500" &&
               command.Get("lock") == "true" && command.Get("speed") == "20";
    }));
    assert(std::ranges::any_of(allKindsProgram.code, [](const auto& command) {
        return command.type == "skip_control" && command.Get("op") == "disable";
    }));
    assert(std::ranges::any_of(allKindsProgram.code, [](const auto& command) {
        return command.type == "hud_visibility" && command.Get("visible") == "false" &&
               command.Get("time") == "500";
    }));
    assert(std::ranges::any_of(allKindsProgram.code, [](const auto& command) {
        return command.type == "bgm" && command.Get("file") == "music-intro.ogg" &&
               command.FindTyped("queue") != nullptr && command.Get("loopStart") == "12.5s" &&
               command.Get("fade") == "150";
    }));
    assert(std::ranges::any_of(allKindsProgram.code, [](const auto& command) {
        return command.type == "bgm_control" && command.Get("op") == "next" && command.Get("fade") == "1000";
    }));
    assert(std::ranges::any_of(allKindsProgram.code, [](const auto& command) {
        return command.type == "bgm" && command.Get("file") == "sting.ogg" &&
               command.Get("loop") == "false";
    }));
    assert(std::ranges::any_of(allKindsProgram.code, [](const auto& command) {
        return command.type == "ambience" && command.Get("loop") == "false" &&
               command.Get("fade") == "50";
    }));
    assert(std::ranges::any_of(allKindsProgram.code, [](const auto& command) {
        return command.type == "animation" && command.Get("clip") == "intro.pxanim" &&
               command.Get("await") == "true" && command.Get("speed") == "1.25";
    }));
    assert(std::ranges::any_of(allKindsProgram.code, [](const auto& command) {
        return command.type == "stage_motion" &&
               command.Get("path") == "intro.pxmotion" &&
               command.Get("await") == "true" && command.Get("speed") == "1.5";
    }));
    assert(std::ranges::any_of(allKindsProgram.code, [](const auto& command) {
        return command.type == "stage_motion_stop";
    }));
    assert(std::ranges::any_of(allKindsProgram.code, [](const auto& command) {
        return command.type == "hud_visibility" && command.Get("visible") == "false";
    }));
    assert(std::ranges::any_of(allKindsProgram.code, [](const auto& command) {
        return command.type == "actor_action" && command.Get("id") == "hero" &&
               command.Get("preset") == "nod" && command.Get("time") == "150" &&
               command.Get("loop") == "2";
    }));
    assert(std::ranges::any_of(allKindsProgram.code, [](const auto& command) {
        return command.type == "stopse" && command.Get("fade") == "200";
    }));
    assert(std::ranges::any_of(allKindsProgram.code, [](const auto& command) {
        return command.type == "stopvoice";
    }));
    assert(std::ranges::any_of(allKindsProgram.code, [](const auto& command) {
        return command.type == "layer" && command.Get("name") == "cg" &&
               command.Get("anchor") == "10,20" && command.Get("time") == "300" &&
               command.Get("from_alpha") == "0";
    }));
    assert(std::ranges::any_of(allKindsProgram.code, [](const auto& command) {
        return command.type == "layer_clear" && command.Get("name") == "*" &&
               command.Get("time") == "1000";
    }));
    assert(std::ranges::any_of(allKindsProgram.code, [](const auto& command) {
        return command.type == "screen_transition" && command.Get("time") == "500" &&
               command.Get("style") == "wipe" && command.Get("softness") == "0.2" &&
               command.Get("wait") == "false";
    }));
    assert(std::ranges::any_of(allKindsProgram.code, [](const auto& command) {
        return command.type == "char" && command.Get("transitionMode") == "auto" &&
               !command.Has("transition");
    }));
    assert(std::ranges::any_of(allKindsProgram.code, [](const auto& command) {
        return command.type == "char_clear_all" && command.Get("transition") == "false";
    }));
    assert(px::vn::CommandRegistry::Builtins().Find("char_clear_all") != nullptr);
    assert(std::count_if(allKindsProgram.code.begin(), allKindsProgram.code.end(),
                         [](const auto& command) {
                             return command.type == "screen_effect";
                         }) == 2);
    assert(std::none_of(allKindsProgram.code.begin(), allKindsProgram.code.end(),
                        [](const auto& command) {
                            return command.type == "camera";
                        }));

    px::io::VFS clearVfs;
    px::audio::AudioEngine clearAudio(clearVfs);
    px::graphics::AssetCache clearAssets(nullptr, clearVfs);
    px::graphics::Renderer2D clearRenderer(nullptr, clearAssets);
    px::vn::Stage clearStage(clearRenderer, clearAssets);
    px::vn::Dialogue clearDialogue;
    px::vn::VariableStore clearVariables;
    px::vn::Backlog clearBacklog;
    px::vn::VM clearVm(clearVfs, clearAudio, clearStage, clearDialogue,
                       clearVariables, clearBacklog);
    clearStage.SetBackground("Assets/background.webp", false);
    clearStage.SetCharacter("hero", "Assets/hero.webp", 2, false);
    clearStage.SetCharacter("friend", "Assets/friend.webp", 3, false);
    px::sdk::RuntimeIrDocument clearDocument;
    clearDocument.documentId = "clear-all-runtime";
    clearDocument.operations = {
        Operation("clear-all", "hideCharacters", {{"transition", "none"}}),
        Operation("clear-end", "endStory"),
    };
    assert(clearVm.LoadCompiledProgram(CompileRuntimeIrBothWays(clearDocument),
                                       "memory://clear-all-runtime"));
    assert(clearStage.CaptureState().actors.empty());
    assert(clearStage.BackgroundPath() == "Assets/background.webp");

    // An expression-only show keeps a visible actor's placement; an explicit
    // position is a fresh placement with default offsets and scale.
    clearStage.SetCharacter("hero", "Assets/hero.webp", 1, false, 12.0f, -4.0f, 0.8f);
    px::sdk::RuntimeIrDocument placementDocument;
    placementDocument.documentId = "placement-runtime";
    placementDocument.operations = {
        Operation("keep", "showCharacter", {{"character", "hero"},
            {"sprite", "Assets/hero-smile.webp"}, {"transition", "none"}}),
        Operation("placement-end", "endStory"),
    };
    assert(clearVm.LoadCompiledProgram(CompileRuntimeIrBothWays(placementDocument),
                                       "memory://placement-runtime"));
    const auto kept = clearStage.FindCharacterPlacement("hero");
    assert(kept && kept->slot == 1 && kept->offsetX == 12.0f &&
           kept->offsetY == -4.0f && kept->scale == 0.8f);
    placementDocument.operations.front().arguments["position"] = "3";
    assert(clearVm.LoadCompiledProgram(CompileRuntimeIrBothWays(placementDocument),
                                       "memory://placement-runtime-moved"));
    const auto moved = clearStage.FindCharacterPlacement("hero");
    assert(moved && moved->slot == 3 && moved->offsetX == 0.0f && moved->scale == 1.0f);
    clearStage.ClearCharacters(false);

    // A character's own size (.pxcharacter stage) replaces 1 and 0 for a
    // fresh placement only: an expression change keeps a [move] zoom.
    {
        px::sdk::RuntimeIrDocument sized;
        sized.documentId = "default-size-runtime";
        sized.operations = {
            Operation("first", "showCharacter", {{"character", "tall"},
                {"sprite", "Assets/tall.webp"}, {"transition", "none"},
                {"defaultScale", "0.5"}, {"defaultY", "40"}}),
            Operation("sized-end", "endStory"),
        };
        assert(clearVm.LoadCompiledProgram(CompileRuntimeIrBothWays(sized),
                                           "memory://default-size-first"));
        const auto first = clearStage.FindCharacterPlacement("tall");
        // Shown without a position, a newcomer joins the arranged characters.
        assert(first && first->slot == px::vn::Stage::kSlotArranged && first->scale == 0.5f &&
               first->offsetY == 40.0f);
        clearStage.SetCharacter("tall", "Assets/tall.webp", 2, false, 0.0f, 40.0f, 0.7f);
        sized.operations.front().arguments["sprite"] = "Assets/tall-smile.webp";
        assert(clearVm.LoadCompiledProgram(CompileRuntimeIrBothWays(sized),
                                           "memory://default-size-keep"));
        const auto zoomed = clearStage.FindCharacterPlacement("tall");
        assert(zoomed && zoomed->scale == 0.7f && zoomed->offsetY == 40.0f);
        sized.operations.front().arguments["position"] = "1";
        sized.operations.front().arguments["scale"] = "0.9";
        assert(clearVm.LoadCompiledProgram(CompileRuntimeIrBothWays(sized),
                                           "memory://default-size-placed"));
        const auto placed = clearStage.FindCharacterPlacement("tall");
        assert(placed && placed->slot == 1 && placed->scale == 0.9f && placed->offsetY == 40.0f);
        clearStage.ClearCharacters(false);
    }

    // Relative actions return to rest, loop until stopped, and survive saves.
    {
        bool finished = false;
        const auto nod = px::vn::ExpandActorAction({"nod", 0.0f, 100, 1, ""});
        assert(nod && nod->keys.size() == 3);
        const auto peak = px::vn::SampleActorAction(*nod, 0.1, finished);
        assert(!finished && peak.y == 10.0f && peak.x == 0.0f);
        const auto rest = px::vn::SampleActorAction(*nod, 10.0, finished);
        assert(finished && rest.y == 0.0f);
        // いいえ (loop 1): left, right, left, then back to rest, as image_act.lua.
        const auto shake = px::vn::ExpandActorAction({"shake-head", 0.0f, 100, 1, ""});
        assert(shake && shake->keys.size() == 4 && shake->keys[0].to.x == -12.0f &&
               shake->keys[1].to.x == 12.0f && shake->keys[2].to.x == -12.0f &&
               shake->keys[3].to.x == 0.0f);
        const auto floating = px::vn::ExpandActorAction({"float", 5.0f, 100, -1, "linear"});
        assert(floating && floating->loopFrom == 1);
        const auto later = px::vn::SampleActorAction(*floating, 100.05, finished);
        assert(!finished && std::abs(later.y) <= 5.0f);
        assert(!px::vn::ExpandActorAction({"moonwalk", 0.0f, 0, 1, ""}));
        assert(!px::vn::ExpandActorAction({"nod", 0.0f, 0, 0, ""}));

        clearStage.SetCharacter("hero", "Assets/hero.webp", 2, false);
        assert(!clearStage.PlayActorAction("nobody", {"nod", 0.0f, 0, 1, ""}));
        assert(clearStage.PlayActorAction("hero", {"float", 0.0f, 0, -1, ""}));
        clearStage.Update(0.25f);
        auto saved = clearStage.Snapshot();
        assert(saved.size() == 1 && saved.front().action &&
               saved.front().action->preset == "float" &&
               saved.front().actionElapsed > 0.2);
        clearStage.Restore(saved);
        assert(clearStage.Snapshot().front().action);
        assert(clearStage.PlayActorAction("hero", {"stop", 0.0f, 0, 1, ""}));
        clearStage.Update(1.0f);
        assert(!clearStage.Snapshot().front().action);
        clearStage.ClearCharacters(false);
    }

    // Image layers and the background play the same actions. Saved state
    // resumes every running action; a new image or background ends one.
    {
        using SavedLayer = px::vn::Stage::SavedLayer;
        const auto layerAction = [](const px::vn::Stage::RuntimeState& state) {
            const auto found = std::ranges::find(state.layers, std::string("cg4"),
                                                 &SavedLayer::name);
            return found == state.layers.end() ? std::optional<SavedLayer>{}
                                               : std::optional<SavedLayer>{*found};
        };
        clearStage.SetLayer("cg4", "Assets/cg.webp", 0.0f, 0.0f, 0.5f, 255, 4);
        px::sdk::RuntimeIrDocument actDocument;
        actDocument.documentId = "image-action-runtime";
        actDocument.operations = {
            Operation("bg-act", "actorAction", {{"image", "$bg"}, {"preset", "shake-head"},
                {"size", "10"}, {"time", "100ms"}, {"loop", "-1"}}),
            Operation("cg-act", "actorAction", {{"image", "cg4"}, {"preset", "float"},
                {"loop", "-1"}}),
            Operation("missing-act", "actorAction", {{"image", "cg9"}, {"preset", "float"}}),
            Operation("act-end", "endStory"),
        };
        const px::vn::Program actProgram = CompileRuntimeIrBothWays(actDocument);
        assert(actProgram.errors.empty());
        assert(std::ranges::any_of(actProgram.code, [](const auto& command) {
            return command.type == "actor_action" && command.Get("id") == "$bg" &&
                   command.Get("target") == "image" && command.Get("time") == "100";
        }));
        assert(clearVm.LoadCompiledProgram(actProgram, "memory://image-action-runtime"));
        assert(!clearStage.PlayImageAction("cg9", {"float", 0.0f, 0, 1, ""}));
        assert(!clearStage.PlayImageAction("cg4", {"moonwalk", 0.0f, 0, 1, ""}));
        clearStage.SetCharacter("hero", "Assets/hero.webp", 2, false);
        assert(clearStage.PlayActorAction("hero", {"nod", 0.0f, 0, -1, ""}));
        clearStage.Update(0.25f);

        const auto saved = clearStage.CaptureState();
        assert(saved.backgroundAction && saved.backgroundAction->preset == "shake-head" &&
               saved.backgroundAction->size == 10.0f && saved.backgroundAction->timeMs == 100 &&
               saved.backgroundActionElapsed > 0.2);
        const auto savedLayer = layerAction(saved);
        assert(savedLayer && savedLayer->action && savedLayer->action->preset == "float" &&
               savedLayer->actionElapsed > 0.2);
        assert(saved.actors.size() == 1 && saved.actors.front().action);
        assert(static_cast<bool>(clearStage.RestoreState(saved)));
        const auto restored = clearStage.CaptureState();
        assert(restored.backgroundAction &&
               restored.backgroundActionElapsed == saved.backgroundActionElapsed);
        const auto restoredLayer = layerAction(restored);
        assert(restoredLayer && restoredLayer->action &&
               restoredLayer->actionElapsed == savedLayer->actionElapsed);
        assert(restored.actors.size() == 1 && restored.actors.front().action &&
               restored.actors.front().action->preset == "nod");

        // Reframing the same image keeps its action; another image ends it.
        clearStage.SetLayerTransform("cg4", "Assets/cg.webp", 40.0f, 0.0f, 0.5f, 0.5f,
                                     0.0f, 255, 4);
        assert(layerAction(clearStage.CaptureState())->action);
        clearStage.SetLayer("cg4", "Assets/cg-night.webp", 0.0f, 0.0f, 0.5f, 255, 4);
        assert(!layerAction(clearStage.CaptureState())->action);
        assert(clearStage.PlayImageAction("cg4", {"sway", 0.0f, 0, 1, ""}));
        assert(clearStage.PlayImageAction("cg4", {"stop", 0.0f, 0, 1, ""}));
        clearStage.Update(1.0f);
        assert(!layerAction(clearStage.CaptureState())->action);
        clearStage.SetBackground("Assets/night.webp", false);
        assert(!clearStage.CaptureState().backgroundAction);

        clearStage.ClearLayer("cg4");
        clearStage.ClearCharacters(false);
        clearStage.SetBackground("Assets/background.webp", false);
    }

    // Inline dialogue styles: tags become runs over the plain text next to
    // ruby, take no typewriter step and stay in the backlog as markup.
    {
        const auto rich = px::text::ParseRubyMarkup(
            "ab[size=150%][b]CD[/b][/size][color=#FF000080]E[ruby=い]F[/ruby][/color][bogus]G");
        assert(rich.plain == "abCDEFG");
        assert(rich.ruby.size() == 1 && rich.ruby.front().prefix == "abCDE");
        assert(rich.runs.size() == 4);
        assert(rich.runs[0].byteStart == 0 && rich.runs[0].byteLength == 2 &&
               rich.runs[0].style.Plain());
        assert(rich.runs[1].byteLength == 2 && rich.runs[1].style.bold &&
               rich.runs[1].style.scale == 1.5f);
        assert(rich.runs[2].byteStart == 4 && rich.runs[2].byteLength == 2 &&
               rich.runs[2].style.color && rich.runs[2].style.color->r == 255 &&
               rich.runs[2].style.color->g == 0 && rich.runs[2].style.color->a == 0x80);
        assert(rich.runs[3].byteStart == 6 && rich.runs[3].style.Plain());
        assert(px::text::ParseRubyMarkup("[ruby=a]b[/ruby][br]c").runs.empty());
        assert(px::text::ParseRubyMarkup("[b][/b]x").runs.empty());
        // Relative sizes multiply, an absolute size resets the scale, and an
        // unclosed tag lasts to the end.
        const auto nested = px::text::ParseRubyMarkup(
            "[size=50%][size=200%]x[/size][size=30]y[/size]z[i]w");
        assert(nested.plain == "xyzw" && nested.runs.size() == 4);
        assert(nested.runs[0].style.Plain());
        assert(nested.runs[1].style.size == 30 && nested.runs[1].style.scale == 1.0f);
        assert(nested.runs[2].style.scale == 0.5f && !nested.runs[2].style.italic);
        assert(nested.runs[3].style.italic && nested.runs[3].byteStart == 3);
        // Closing tags need not nest strictly; a stray one changes nothing.
        const auto crossed = px::text::ParseRubyMarkup("[b][font=F.otf]x[/b]y[/font][/color]z");
        assert(crossed.runs.size() == 3 && crossed.runs[1].style.font == "F.otf" &&
               !crossed.runs[1].style.bold && crossed.runs[2].style.Plain());
        assert(px::text::ParseRubyMarkup("[color=red]x").runs.empty());
        assert(px::text::StyleTagLength("[b]x") == 3);
        assert(px::text::StyleTagLength("[/color]") == 8);
        assert(px::text::StyleTagLength("[bold]") == 0);
        assert(px::text::StyleTagLength("[size]") == 0);
        assert(px::text::StyleTagLength("[/b=1]") == 0);
        assert(px::text::StyledFontPath("F.otf", true, true) == "F.otf|bi");
        assert(px::text::StyledFontPath("F.otf", false, false) == "F.otf");

        px::vn::Dialogue styled;
        styled.SetText("A", "a[size=200%]bc[/size]d[b]", 10, {}, {});
        assert(styled.State().totalChars == 4);
        assert(styled.State().fullText == "a[size=200%]bc[/size]d[b]");
        styled.Update(1000);
        styled.Update(1015);
        assert(styled.State().displayText == "a");
        styled.Update(1020);
        assert(styled.State().displayText == "a[size=200%]b");
        styled.Update(1030);
        assert(styled.State().displayText == "a[size=200%]bc[/size]");
        styled.Update(1040);
        assert(styled.State().finished &&
               styled.State().displayText == "a[size=200%]bc[/size]d[b]");

        px::vn::Program styledLine;
        px::vn::Command say;
        say.type = "say";
        say.args = {{"speaker", "A"}, {"text", "[size=75%]quiet[/size] {w=100}[color=#102030]end"}};
        styledLine.code.push_back(std::move(say));
        assert(clearVm.LoadCompiledProgram(std::move(styledLine), "memory://styled-say"));
        assert(clearDialogue.State().fullText == "[size=75%]quiet[/size] [color=#102030]end");
        assert(!clearBacklog.Entries().empty() &&
               clearBacklog.Entries().back().text == clearDialogue.State().fullText);
    }

    // Sound effect channels reach the VM with their loop and fade.
    {
        px::sdk::RuntimeIrDocument seDocument;
        seDocument.documentId = "se-channels";
        seDocument.operations = {
            Operation("rain", "soundEffect", {{"asset", "Assets/rain.ogg"}, {"channel", "2"},
                {"loop", "true"}, {"fade", "500ms"}, {"volume", "40"}}),
            Operation("rain-stop", "stopSoundEffect", {{"channel", "2"}, {"fade", "300ms"}}),
            Operation("all-stop", "stopSoundEffect"),
        };
        const px::vn::Program seProgram = CompileRuntimeIrBothWays(seDocument);
        assert(seProgram.errors.empty());
        assert(seProgram.code.size() == 3);
        assert(seProgram.code[0].type == "se" && seProgram.code[0].Get("channel") == "2" &&
               seProgram.code[0].Get("loop") == "true" && seProgram.code[0].Get("fade") == "500");
        assert(seProgram.code[1].type == "stopse" && seProgram.code[1].Get("channel") == "2" &&
               seProgram.code[1].Get("fade") == "300");
        assert(seProgram.code[2].type == "stopse" && !seProgram.code[2].Has("channel"));
        // Headless audio accepts the calls and keeps no channel state.
        assert(clearVm.LoadCompiledProgram(seProgram, "memory://se-channels"));
        assert(clearAudio.CaptureState().seChannels.empty());
        px::audio::AudioEngine::RuntimeState invalid;
        invalid.seChannels.push_back({0, {}});
        assert(!clearAudio.ValidateState(invalid, false));
        invalid.seChannels = {{2, {}}, {2, {}}};
        assert(!clearAudio.ValidateState(invalid, false));
        invalid.seChannels = {{2, {.gain = 0.5f}}};
        assert(clearAudio.ValidateState(invalid, false));
    }

    // Narration after dialogue shows no speaker.
    {
        px::sdk::RuntimeIrDocument lines;
        lines.documentId = "narration-speaker";
        lines.operations = {
            Operation("said", "dialogue", {{"speaker", "Alice"}, {"text", "Hi"}}),
            Operation("narrated", "narration", {{"text", "Wind."}}),
        };
        const px::vn::Program narration = CompileRuntimeIrBothWays(lines);
        assert(narration.errors.empty() && narration.code.size() == 2);
        assert(narration.code[1].Has("speaker") && narration.code[1].Get("speaker").empty());
        assert(clearVm.LoadCompiledProgram(narration, "memory://narration-speaker"));
        assert(clearDialogue.State().speaker == "Alice");
        clearDialogue.ShowAll();
        clearVm.OnAdvance();
        (void)clearVm.RunSlice(64);
        assert(clearDialogue.State().speaker.empty() && clearDialogue.State().fullText == "Wind.");
    }

    // A line's face= reaches the dialogue state with its speaker.
    {
        px::sdk::RuntimeIrDocument faceDocument;
        faceDocument.documentId = "face";
        faceDocument.operations = {
            Operation("faced", "dialogue", {{"speaker", "Alice"}, {"character", "alice-id"},
                {"text", "Hi"}, {"face", "smile-id"}}),
        };
        const px::vn::Program faceProgram = CompileRuntimeIrBothWays(faceDocument);
        assert(faceProgram.errors.empty() && faceProgram.code[0].Get("face") == "smile-id");
        assert(clearVm.LoadCompiledProgram(faceProgram, "memory://face"));
        assert(clearDialogue.State().faceCharacter == "alice-id" &&
               clearDialogue.State().faceExpression == "smile-id");
        clearDialogue.Relocalize("Alice", "Bonjour");
        assert(clearDialogue.State().faceExpression == "smile-id");
    }

    // Artemis quake: -6 at once, then +6, -6*0.85 (rounded up), ... and 0,
    // each swing 60 ms with the first half as long; dir=r moves x twice as fast.
    {
        const px::vn::QuakeCurve curve{'h', 6.0f, 0.06, 10};
        assert(std::abs(px::vn::QuakeDuration(curve) - 0.63) < 1e-9);
        const auto at = [&](const double t) { return px::vn::SampleQuake(curve, t); };
        assert(at(0.0).first == -6.0f && at(0.0).second == 0.0f);
        assert(at(0.03).first == 6.0f);                   // end of the half swing
        assert(std::abs(at(0.09).first - -5.0f) < 1e-4);  // ceil(-5.1) = -5
        assert(std::abs(at(0.15).first - 5.0f) < 1e-4);   // ceil(4.335) = 5
        assert(at(0.63).first == 0.0f && at(1.0).first == 0.0f);
        const px::vn::QuakeCurve vertical{'v', 6.0f, 0.06, 10};
        assert(px::vn::SampleQuake(vertical, 0.03).first == 0.0f &&
               px::vn::SampleQuake(vertical, 0.03).second == 6.0f);
        const px::vn::QuakeCurve both{'r', 6.0f, 0.06, 10};
        assert(px::vn::SampleQuake(both, 0.015).first == 6.0f &&   // x: quarter swing
               px::vn::SampleQuake(both, 0.03).second == 6.0f);
        // Saved with the Stage and resumed on the same curve.
        clearStage.Quake(630, 6.0f, 'r', 10);
        clearStage.Update(0.1f);
        const auto shaking = clearStage.CaptureState();
        assert(shaking.shakeAxis == 'r' && shaking.shakeCount == 10);
        assert(static_cast<bool>(clearStage.RestoreState(shaking)));
        assert(clearStage.CaptureState().shakeAxis == 'r');
        clearStage.Shake(0, 0.0f);
        px::sdk::RuntimeIrDocument quakeDocument;
        quakeDocument.documentId = "quake";
        quakeDocument.operations = {Operation("q", "shake", {{"duration", "630ms"},
            {"amplitude", "6"}, {"dir", "r"}, {"count", "10"}, {"target", "window"}})};
        const px::vn::Program quakeProgram = CompileRuntimeIrBothWays(quakeDocument);
        assert(quakeProgram.errors.empty() && quakeProgram.code[0].Get("dir") == "r" &&
               quakeProgram.code[0].Get("count") == "10" && quakeProgram.code[0].Get("ms") == "630");
    }

    // wiggle stretches x and y in anti-phase (ウゴウゴ: x 100->95, y 100->105).
    {
        const auto wiggle = px::vn::ExpandActorAction({"wiggle", 0.0f, 100, 1, ""});
        assert(wiggle && !wiggle->keys.empty());
        const auto& first = wiggle->keys.front().to;
        assert(std::abs(first.scale - 0.95f) < 1e-5f &&
               std::abs(first.scale * first.scaleY - 1.05f) < 1e-5f);
        const auto& rest = wiggle->keys.back().to;
        assert(rest.scale == 1.0f && rest.scaleY == 1.0f);
        bool finished = false;
        const auto mid = px::vn::SampleActorAction(*wiggle, 0.05, finished);
        assert(mid.scale < 1.0f && mid.scale * mid.scaleY > 1.0f);
        const auto nod = px::vn::ExpandActorAction({"nod", 0.0f, 0, 1, ""});
        assert(nod && nod->keys.front().to.scaleY == 1.0f);
    }

    // Characters turn about their centre; the turn is saved and tweens.
    {
        clearStage.SetCharacter("turner", "Assets/hero.webp", 2, false);
        assert(clearStage.SetCharacterRotation("turner", -90.0f));
        assert(clearStage.FindCharacterPlacement("turner")->rotation == -90.0f);
        px::vn::Stage::TweenSpec spin;
        spin.hasRotation = true;
        spin.rotation = 0.0f;
        spin.durationMs = 1000;
        spin.ease = "linear";
        assert(clearStage.Animate("turner", spin));
        clearStage.Update(0.5f);
        const float halfway = clearStage.FindCharacterPlacement("turner")->rotation;
        assert(halfway > -60.0f && halfway < -30.0f);
        const auto saved = clearStage.CaptureState();
        assert(static_cast<bool>(clearStage.RestoreState(saved)));
        assert(clearStage.FindCharacterPlacement("turner")->rotation == halfway);
        clearStage.Update(1.0f);
        assert(clearStage.FindCharacterPlacement("turner")->rotation == 0.0f);
        clearStage.ClearCharacters(false);
        px::sdk::RuntimeIrDocument turnDocument;
        turnDocument.documentId = "turn";
        turnDocument.operations = {
            Operation("t1", "showCharacter", {{"character", "hero"}, {"sprite", "hero.webp"}, {"rotate", "-90"}}),
            Operation("t2", "timeline", {{"mode", "move"}, {"target", "hero"}, {"rotate", "180"}}),
        };
        const px::vn::Program turnProgram = CompileRuntimeIrBothWays(turnDocument);
        assert(turnProgram.errors.empty() && turnProgram.code[0].Get("rotate") == "-90" &&
               turnProgram.code[1].Get("rotate") == "180");
    }

    // Tweens loop and yoyo, turn image layers, and keep their pass in saves.
    {
        clearStage.SetLayer("spinner", "Assets/cg.webp", 0.0f, 0.0f, 1.0f, 255, 3);
        px::vn::Stage::TweenSpec swing;
        swing.hasRotation = true;
        swing.rotation = 10.0f;
        swing.durationMs = 1000;
        swing.ease = "linear";
        swing.loop = 3;
        swing.yoyo = true;
        assert(clearStage.Animate("spinner", swing));
        const auto rotationOf = [&] {
            const auto state = clearStage.CaptureState();
            const auto found = std::ranges::find(state.layers, std::string("spinner"),
                                                 &px::vn::Stage::SavedLayer::name);
            return found->rotation;
        };
        clearStage.Update(0.5f);
        assert(std::abs(rotationOf() - 5.0f) < 1e-3f);
        clearStage.Update(0.75f);   // pass 2 runs back: 1.25 s -> 7.5
        assert(std::abs(rotationOf() - 7.5f) < 1e-3f);
        const auto saved = clearStage.CaptureState();
        assert(saved.tweens.size() == 1 && saved.tweens.front().passes == 1 &&
               saved.tweens.front().spec.loop == 3 && saved.tweens.front().spec.yoyo);
        assert(static_cast<bool>(clearStage.RestoreState(saved)));
        clearStage.Update(1.0f);    // 2.25 s: third pass forward -> 2.5
        assert(std::abs(rotationOf() - 2.5f) < 1e-3f);
        clearStage.Update(1.0f);    // done after three passes, at the end: 10
        assert(std::abs(rotationOf() - 10.0f) < 1e-3f && clearStage.CaptureState().tweens.empty());
        swing.loop = -1;
        assert(clearStage.Animate("spinner", swing));
        clearStage.Update(100.25f);
        assert(clearStage.CaptureState().tweens.size() == 1);
        clearStage.ClearLayer("spinner");
    }

    // [nvl], [adv] and [nvl.clear] lower to the Player's NVL commands.
    {
        px::sdk::RuntimeIrDocument nvlDocument;
        nvlDocument.documentId = "nvl-mode";
        nvlDocument.operations = {
            Operation("to-nvl", "textMode", {{"mode", "nvl"}}),
            Operation("page", "textMode", {{"mode", "clear"}}),
            Operation("to-adv", "textMode", {{"mode", "adv"}}),
        };
        const px::vn::Program nvlProgram = CompileRuntimeIrBothWays(nvlDocument);
        assert(nvlProgram.errors.empty());
        assert(nvlProgram.code.size() == 3 && nvlProgram.code[0].type == "nvl" &&
               nvlProgram.code[1].type == "nvl_clear" && nvlProgram.code[2].type == "adv");
        nvlDocument.operations = {Operation("bad", "textMode", {{"mode", "scroll"}})};
        assert(!CompileRuntimeIrBothWays(nvlDocument).errors.empty());
        assert(px::ui::GalgameUI::NvlPageMarkup({"a", "【B】[b]c[/b]"}) ==
               "a[br][br]【B】[b]c[/b]");
    }

    px::vn::GameCatalog localizedCatalog;
    bool charactersDeclared = false;
    constexpr std::string_view localizedCharacterId =
        "11111111-1111-4111-8111-111111111111";
    const auto localizedCatalogStatus = localizedCatalog.LoadCharacterResources(
        R"({"format":"PrismatiXProject","schemaRevision":1,"assets":[],)"
        R"("characters":[{"id":"11111111-1111-4111-8111-111111111111","displayName":"凛",)"
        R"("source":"Characters/rin.pxcharacter"}]})",
        [](std::string_view) -> std::optional<std::string> {
            return R"({"format":"PrismatiXCharacter","schemaRevision":1,)"
                   R"("id":"11111111-1111-4111-8111-111111111111","displayName":"凛",)"
                   R"("displayNames":{"ja-JP":"リン"},"expressions":[]})";
        },
        [](std::string_view) { return false; }, charactersDeclared);
    assert(localizedCatalogStatus.IsOk());
    assert(charactersDeclared);
    clearVm.SetGameCatalog(localizedCatalog);
    const auto playSay = [&](const std::string_view locale,
                             const std::string_view explicitSpeaker = {}) {
        clearVm.SetCharacterLocale(std::string(locale));
        px::vn::Program lines;
        px::vn::Command say;
        say.type = "say";
        say.args = {{"char", std::string(localizedCharacterId)},
                    {"text", "Hello"}};
        if (!explicitSpeaker.empty())
            say.args.push_back({"speaker", std::string(explicitSpeaker)});
        lines.code.push_back(std::move(say));
        assert(clearVm.LoadCompiledProgram(std::move(lines), "memory://localized-say"));
        return clearDialogue.State().speaker;
    };
    assert(playSay("ja-JP") == "リン");
    assert(playSay("zh-TW") == "凛");
    assert(playSay("ja-JP", "Authored speaker") == "Authored speaker");

    // [bg x duration=300ms] on an empty Stage (the first background of a
    // game) fades in over its duration like any later change; it used to
    // appear at once. transition=false still shows it immediately.
    {
        const auto firstBackground = [](std::unordered_map<std::string, std::string> arguments) {
            px::io::VFS vfs;
            px::audio::AudioEngine audio(vfs);
            px::graphics::AssetCache assets(nullptr, vfs);
            px::graphics::Renderer2D renderer(nullptr, assets);
            px::vn::Stage stage(renderer, assets);
            px::vn::Dialogue dialogue;
            px::vn::VariableStore variables;
            px::vn::Backlog backlog;
            px::vn::VM vm(vfs, audio, stage, dialogue, variables, backlog);
            px::sdk::RuntimeIrDocument document;
            document.documentId = "first-background";
            document.operations = {Operation("first-bg", "background", std::move(arguments)),
                                   Operation("first-end", "endStory")};
            assert(vm.LoadCompiledProgram(CompileRuntimeIrBothWays(document),
                                          "memory://first-background"));
            return stage.CaptureState();
        };
        const auto fading = firstBackground(
            {{"asset", "Assets/first.webp"}, {"duration", "300ms"}});
        assert(fading.background == "Assets/first.webp");
        assert(fading.backgroundFade == 0.0f);
        assert(std::abs(fading.backgroundFadeSpeed - 1000.0f / 300.0f) < 0.001f);
        const auto instant = firstBackground(
            {{"asset", "Assets/first.webp"}, {"duration", "300ms"}, {"transition", "none"}});
        assert(instant.background == "Assets/first.webp" && instant.backgroundFade == 1.0f);
    }

    px::sdk::RuntimeIrDocument unknownDocument;
    unknownDocument.documentId = "unknown-operation";
    unknownDocument.committedRevision = 1;
    unknownDocument.operations = {
        Operation("structural", "sequence"),
    };
    const px::vn::Program unknownProgram = CompileRuntimeIrBothWays(unknownDocument);
    assert(!unknownProgram.errors.empty());
    assert(unknownProgram.errors.front().find("unknown or structural") !=
           std::string::npos);
    return 0;
}
