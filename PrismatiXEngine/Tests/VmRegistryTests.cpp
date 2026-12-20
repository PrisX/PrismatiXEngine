// The command registry as the single source of built-in commands, and the
// VM that dispatches through it.
//
// - OpInfo-style consistency: every built-in descriptor is checked against
//   its own declared samples: schema validity, which layer executes it,
//   execute -> capture -> restore gives the same observable state, and so
//   does execute -> save file -> load -> restore, a seek
//   past a seekSafe command equals executing through it, and a rollbackSafe
//   command is undone exactly by restoring the state before it.
// - Registry ownership: two sessions in one process keep their extensions
//   apart, built-ins cannot be overridden, extension executors run in the VM.
// - Saves written by the engine before this change load, and the same
//   story saved now gives the same bytes.
// - The Runtime IR -> native command table that the authoring SDK's drift
//   test reads is checked against the adapter and against the committed copy
//   (--write-manifest regenerates it).
#include "Engine/Progression/SaveSystem.h"
#include "Engine/SDK/RuntimeIr.h"
#include "Engine/Session/RuntimeIrAdapter.h"
#include "Engine/Session/RuntimeSession.h"
#include "Engine/Support/Utf8Path.h"
#include "Engine/VN/Commands/CommandRegistry.h"
#include "Engine/VN/Expression/Expression.h"
#include "Engine/VN/Runtime/Stage.h"
#include "Tests/TestSupport/SaveCompatibilityFixture.h"
#include "Tests/TestSupport/TestHarness.h"

#include <SDL3/SDL_stdinc.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace {

using Json = nlohmann::json;
using px::vn::CommandDescriptor;
using px::vn::CommandHost;
using px::vn::CommandOpcode;
using px::vn::CommandRegistry;
namespace savecompat = px::test::savecompat;

std::string ReadFile(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}

// A plain save with its animation clips in id order and no integrity hash.
// The engine that wrote the committed fixture saved the clips in its hash
// table's order (MSVC's); saves now list them by id, the same with every
// standard library, and nothing else about them changed. Empty when the
// text is not a plain save.
std::string CanonicalSave(const std::string& bytes) {
    const auto header = bytes.find('\n');
    if (header == std::string::npos) return {};
    Json save = Json::parse(bytes.substr(header + 1), nullptr, false);
    if (!save.is_object() || !save.contains("state") || !save["state"].is_object()) return {};
    save.erase("integrityHash");
    if (auto clips = save["state"].find("animationClips");
        clips != save["state"].end() && clips->is_array()) {
        std::ranges::sort(clips->get_ref<Json::array_t&>(), {}, [](const Json& clip) {
            const Json parsed = Json::parse(clip.is_string() ? clip.get<std::string>() : clip.dump(),
                                            nullptr, false);
            return parsed.is_object() ? parsed.value("id", std::string()) : std::string();
        });
    }
    return bytes.substr(0, header + 1) + save.dump();
}

void WriteFile(const std::filesystem::path& path, const std::string& text) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    stream.write(text.data(), static_cast<std::streamsize>(text.size()));
}

// Assets the samples name: restore requires the Stage's images to exist.
void WriteSampleAssets(const std::filesystem::path& root) {
    savecompat::WriteAssets(root);
    const std::string png = ReadFile(root / "Content/Images/room.png");
    WriteFile(root / "Content/Images/sample.png", png);
    WriteFile(root / "Content/Audio/sample.ogg", "");
}

// What a save keeps of a state, as the envelope SaveSystem writes: the
// observable state the consistency checks compare. Serialized in memory: the
// suite takes thousands of fingerprints, and writing each through to disk
// made its run time depend on the disk (6 s to over 60 s under load).
class Fingerprinter {
public:
    std::string operator()(px::RuntimeSession& session, const bool transient = true) const {
        auto snapshot = savecompat::Snapshot(session);
        // Registered clips come from a hash map: their order is not state.
        std::sort(snapshot.animationClips.begin(), snapshot.animationClips.end(),
                  [](const auto& left, const auto& right) {
                      return left.id.ToString() < right.id.ToString();
                  });
        if (!transient) {
            // A seek does not keep presentation history or play sounds: what
            // it must reproduce is the story state, not the way there.
            snapshot.backlog.clear();
            snapshot.audio = {};
            snapshot.dialogue = {};
            snapshot.vm.currentLineSeen = true;
        }
        return px::progress::SerializeSaveEnvelope(snapshot).value_or("<unsaveable>");
    }
};

px::vn::Command SampleCommand(const CommandDescriptor& descriptor,
                              const px::vn::CommandSample& sample, const std::string& source) {
    px::vn::Command command;
    command.type = descriptor.id;
    command.args = sample.args;
    for (const auto& [name, value] : sample.typedArgs) command.typedArgs.emplace(name, value);
    command.line = 2;
    command.sourceId = source;
    command.operationId = source + "-op";
    return command;
}

px::vn::Command Simple(std::string type, std::vector<px::vn::Arg> args, std::string source,
                       const int line) {
    px::vn::Command command;
    command.type = std::move(type);
    command.args = std::move(args);
    command.line = line;
    command.sourceId = source;
    command.operationId = source + "-op";
    return command;
}

px::vn::Command Say(const std::string& text, const std::string& source, const int line) {
    return Simple("say", {{"speaker", "Aoi"}, {"value", text}, {"textId", source}}, source, line);
}

// [say before] [sample] [label @sample-end] [say after]
std::shared_ptr<const px::vn::Program> SampleProgram(const CommandDescriptor& descriptor,
                                                     const px::vn::CommandSample& sample,
                                                     const CommandRegistry& registry,
                                                     const bool leadingLine) {
    std::vector<px::vn::Command> code;
    if (leadingLine) code.push_back(Say("Before.", "before", 1));
    code.push_back(SampleCommand(descriptor, sample, "sample"));
    code.push_back(Simple("label", {{"name", "@sample-end"}}, "sample-end", 3));
    code.push_back(Say("After.", "after", 4));
    auto program = px::vn::CompileProgram(std::move(code), registry);
    program.documentId = "sample-document";
    px::vn::LinkProgram(program);
    return std::make_shared<const px::vn::Program>(std::move(program));
}

struct SampleRun {
    // `observeVm`: record what the VM hands to its command hook (instead of
    // the session executing it), to see which layer a command reaches.
    explicit SampleRun(const std::filesystem::path& root, const bool observeVm = false)
        : headless(root) {
        const auto record = [this](const px::vn::Command& command) {
            delegated.push_back(command.type);
            return true;
        };
        if (observeVm) session().VM().SetCommandHook(record);
        else session().SetExtensionCommandHandler(record);
    }
    px::RuntimeSession& session() { return headless.session; }

    savecompat::Headless headless;
    std::vector<std::string> delegated;
};

// Advances past whatever the VM waits for, as a skipping player would.
void Step(px::RuntimeSession& session) {
    auto& vm = session.VM();
    switch (vm.State()) {
        case px::vn::VMState::WaitingChoice: session.SelectChoice(0); break;
        case px::vn::VMState::WaitingExternal: vm.NotifyExternalDone(); break;
        case px::vn::VMState::WaitingVideo: vm.NotifyVideoDone(); break;
        default:
            session.Dialogue().ShowAll();
            session.Advance();
            break;
    }
}

bool AtSource(const px::RuntimeSession& session, const std::string& source) {
    return session.VM().State() == px::vn::VMState::WaitingClick &&
           session.VM().CurrentSourceId() == source;
}

std::string Describe(const CommandDescriptor& descriptor, const std::size_t sample) {
    return descriptor.id + " sample " + std::to_string(sample);
}

void TestBuiltinTable(px::test::Suite& suite) {
    suite.Run("BuiltinTableIsComplete", [&] {
        std::set<CommandOpcode> opcodes;
        std::set<std::string> ids;
        for (const auto& descriptor : CommandRegistry::BuiltinDescriptors()) {
            suite.Expect(static_cast<bool>(CommandRegistry::ValidateDescriptor(descriptor)),
                         "built-in descriptor satisfies the registration schema", descriptor.id);
            suite.Expect(descriptor.opcode != CommandOpcode::None &&
                             opcodes.insert(descriptor.opcode).second,
                         "every built-in has its own opcode", descriptor.id);
            suite.Expect(ids.insert(descriptor.id).second, "built-in ids are unique", descriptor.id);
            suite.Expect(descriptor.sourceId.empty(), "built-ins have no source id", descriptor.id);
            suite.Expect(descriptor.host != CommandHost::Extension,
                         "every built-in names the layer that runs it", descriptor.id);
            suite.Expect(CommandRegistry::FindBuiltin(descriptor.id) == &descriptor &&
                             CommandRegistry::BuiltinDescriptor(descriptor.opcode) == &descriptor &&
                             CommandRegistry::BuiltinOpcode(descriptor.id) == descriptor.opcode,
                         "id and opcode lookups agree", descriptor.id);
            suite.Expect(!descriptor.samples.empty(), "every built-in declares samples",
                         descriptor.id);
            // The safety flags follow from the policies (CommandRegistry.cpp).
            suite.Expect(descriptor.rollbackSafe ==
                             (descriptor.rollbackPolicy == px::vn::RollbackPolicy::Reversible),
                         "rollbackSafe follows the rollback policy", descriptor.id);
            suite.Expect(!descriptor.seekSafe || descriptor.rollbackSafe,
                         "a seekSafe command is also rollbackSafe", descriptor.id);
        }
        for (int value = 1; value < static_cast<int>(CommandOpcode::Count); ++value)
            suite.Expect(opcodes.contains(static_cast<CommandOpcode>(value)),
                         "every opcode is a registered built-in", std::to_string(value));
    });

    suite.Run("SamplesSatisfyTheirSchema", [&] {
        const auto& registry = CommandRegistry::Builtins();
        for (const auto& descriptor : CommandRegistry::BuiltinDescriptors())
            for (std::size_t index = 0; index < descriptor.samples.size(); ++index) {
                const auto command = SampleCommand(descriptor, descriptor.samples[index], "s");
                const px::Status valid = registry.Validate(command);
                std::string detail = Describe(descriptor, index);
                for (const auto& diagnostic : valid.Diagnostics())
                    detail += " / " + diagnostic.message;
                suite.Expect(static_cast<bool>(valid), "sample validates against its descriptor",
                             detail);
            }
    });
}

void TestExecutionLayers(px::test::Suite& suite, const std::filesystem::path& root) {
    suite.Run("EachBuiltinRunsInItsDeclaredLayer", [&] {
        for (const auto& descriptor : CommandRegistry::BuiltinDescriptors())
            for (std::size_t index = 0; index < descriptor.samples.size(); ++index) {
                SampleRun run(root, true);
                const auto program = SampleProgram(descriptor, descriptor.samples[index],
                                                   run.session().Commands(), false);
                suite.Require(program->errors.empty(), "sample program compiles",
                              Describe(descriptor, index));
                (void)run.session().StartPreparedRuntimeIr(program, "Runtime/sample.pxir");
                const auto& args = descriptor.samples[index].args;
                const auto argument = [&args](const char* key) {
                    for (const auto& arg : args) if (arg.key == key) return arg.value;
                    return std::string{};
                };
                // A window shake or action is the host's message window.
                const bool windowTarget =
                    (descriptor.opcode == CommandOpcode::Shake && argument("target") == "window") ||
                    (descriptor.opcode == CommandOpcode::ActorAction && argument("id") == "$window");
                const bool hosted = descriptor.host != CommandHost::Vm || windowTarget;
                const bool delegated =
                    std::count(run.delegated.begin(), run.delegated.end(), descriptor.id) == 1;
                suite.Expect(hosted ? delegated : run.delegated.empty(),
                             hosted ? "host-run built-in reaches the command hook exactly once"
                                    : "VM-run built-in executes without the host",
                             Describe(descriptor, index));
            }
    });
}

void TestStateConsistency(px::test::Suite& suite, const std::filesystem::path& root) {
    Fingerprinter fingerprint;

    suite.Run("ExecuteCaptureRestoreRoundTrips", [&] {
        for (const auto& descriptor : CommandRegistry::BuiltinDescriptors())
            for (std::size_t index = 0; index < descriptor.samples.size(); ++index) {
                // By design a credits roll is not saved with the Stage: a
                // save made during [credits] resumes after the roll.
                if (descriptor.opcode == CommandOpcode::Credits) continue;
                SampleRun run(root);
                const auto program = SampleProgram(descriptor, descriptor.samples[index],
                                                   run.session().Commands(), false);
                (void)run.session().StartPreparedRuntimeIr(program, "Runtime/sample.pxir");
                const auto state = run.session().CaptureState(0, true);
                const std::string executed = fingerprint(run.session());

                SampleRun restored(root);
                const px::Status status = restored.session().RestoreState(state);
                suite.Expect(static_cast<bool>(status), "captured state restores",
                             Describe(descriptor, index));
                const std::string again = fingerprint(restored.session());
                suite.Expect(again == executed, "restore reproduces the observable state",
                             Describe(descriptor, index));
                const char* dump = SDL_getenv("PRISMATIX_VMREG_DUMP");
                if (again != executed && dump && *dump) {
                    const auto directory = px::PathFromUtf8(dump);
                    WriteFile(directory / (descriptor.id + "-executed.json"), executed);
                    WriteFile(directory / (descriptor.id + "-restored.json"), again);
                }
            }
    });

    // The same round trip through the save file: what the Player writes to
    // disk (SerializeSaveEnvelope) and reads back (ParseSaveEnvelope) must
    // restore what the command did, so a command whose state the in-memory
    // capture keeps but the save envelope drops fails here.
    suite.Run("ExecuteSaveLoadRoundTrips", [&] {
        for (const auto& descriptor : CommandRegistry::BuiltinDescriptors())
            for (std::size_t index = 0; index < descriptor.samples.size(); ++index) {
                if (descriptor.opcode == CommandOpcode::Credits) continue;  // see above
                SampleRun run(root);
                const auto program = SampleProgram(descriptor, descriptor.samples[index],
                                                   run.session().Commands(), false);
                (void)run.session().StartPreparedRuntimeIr(program, "Runtime/sample.pxir");
                const std::string executed = fingerprint(run.session());
                const auto envelope = px::progress::SerializeSaveEnvelope(savecompat::Snapshot(run.session()));
                suite.Require(envelope.has_value(), "the state after the command can be saved",
                              Describe(descriptor, index));
                const auto loaded = px::progress::ParseSaveEnvelope(*envelope);
                suite.Require(loaded.has_value(), "the save it writes loads", Describe(descriptor, index));

                SampleRun restored(root);
                px::RuntimeSession::GameState state;
                state.runtimeProgram = program;
                state.vm = loaded->vm;
                state.dialogue = loaded->dialogue;
                state.typedVariables = loaded->typedVariables;
                state.stage = loaded->stage;
                state.audio = loaded->audio;
                state.backlog = loaded->backlog;
                state.routes = loaded->routes;
                state.timelines = loaded->timelines;
                state.animationClips = loaded->animationClips;
                state.ui = loaded->ui;
                suite.Expect(static_cast<bool>(restored.session().RestoreState(state)),
                             "a loaded save restores", Describe(descriptor, index));
                suite.Expect(fingerprint(restored.session()) == executed,
                             "save and load reproduce the observable state", Describe(descriptor, index));
            }
    });

    suite.Run("SeekPastSeekSafeCommandEqualsExecution", [&] {
        for (const auto& descriptor : CommandRegistry::BuiltinDescriptors()) {
            if (!descriptor.seekSafe) continue;
            for (std::size_t index = 0; index < descriptor.samples.size(); ++index) {
                // Executing through: skip-reading to the line after the command.
                SampleRun through(root);
                const auto program = SampleProgram(descriptor, descriptor.samples[index],
                                                   through.session().Commands(), true);
                (void)through.session().StartPreparedRuntimeIr(program, "Runtime/sample.pxir");
                through.session().VM().SetFastForward(true);
                for (int guard = 0; guard < 16 && !AtSource(through.session(), "after"); ++guard)
                    Step(through.session());
                through.session().VM().SetFastForward(false);
                suite.Require(AtSource(through.session(), "after"),
                              "execution reaches the line after the command",
                              Describe(descriptor, index));
                through.session().Stage().SettleTransitions();

                // Seeking: the Player's "play from a line".
                SampleRun seek(root);
                (void)seek.session().StartPreparedRuntimeIr(program, "Runtime/sample.pxir");
                const int target = static_cast<int>(program->code.size()) - 1;
                const std::vector<int> choices{0};
                const auto status = seek.session().VM().ReplayCompiledProgramAt(target, choices);
                suite.Require(status == px::vn::ProgramSeekStatus::Applied, "seek is applied",
                              Describe(descriptor, index));
                suite.Expect(fingerprint(seek.session(), false) ==
                                 fingerprint(through.session(), false),
                             "seek past a seekSafe command equals executing through it",
                             Describe(descriptor, index));
                const auto& shown = seek.session().Dialogue().State();
                const auto& read = through.session().Dialogue().State();
                suite.Expect(shown.fullText == read.fullText && shown.speaker == read.speaker &&
                                 shown.faceCharacter == read.faceCharacter,
                             "a seek shows the line executing through shows",
                             Describe(descriptor, index));

                // Seeking to a command that is not a line shows the last line
                // the seek passed.
                SampleRun label(root);
                (void)label.session().StartPreparedRuntimeIr(program, "Runtime/sample.pxir");
                const std::string before = label.session().Dialogue().State().fullText;
                suite.Require(label.session().VM().ReplayCompiledProgramAt(target - 1, choices) ==
                                  px::vn::ProgramSeekStatus::Applied,
                              "seek to the label is applied", Describe(descriptor, index));
                const std::string expected = descriptor.opcode == CommandOpcode::Say ||
                                                     (descriptor.opcode == CommandOpcode::Text &&
                                                      program->instructions[1].sayLike)
                                                 ? program->code[1].Get("value")
                                                 : before;
                suite.Expect(label.session().Dialogue().State().fullText == expected,
                             "a seek to a command shows the last line before it",
                             Describe(descriptor, index) + ": '" +
                                 label.session().Dialogue().State().fullText + "' instead of '" +
                                 expected + "'");
            }
        }
    });

    suite.Run("RollbackRestoresTheStateBeforeTheCommand", [&] {
        for (const auto& descriptor : CommandRegistry::BuiltinDescriptors()) {
            if (!descriptor.rollbackSafe) continue;
            for (std::size_t index = 0; index < descriptor.samples.size(); ++index) {
                SampleRun run(root);
                const auto program = SampleProgram(descriptor, descriptor.samples[index],
                                                   run.session().Commands(), true);
                (void)run.session().StartPreparedRuntimeIr(program, "Runtime/sample.pxir");
                suite.Require(AtSource(run.session(), "before"), "story waits before the command",
                              Describe(descriptor, index));
                const auto before = run.session().CaptureState(0, true);
                const std::string expected = fingerprint(run.session());
                Step(run.session());
                suite.Expect(static_cast<bool>(run.session().RestoreState(before)),
                             "rollback restores", Describe(descriptor, index));
                suite.Expect(fingerprint(run.session()) == expected,
                             "rollback restores the state before the command",
                             Describe(descriptor, index));
            }
        }
    });
}

// An extension descriptor with one integer parameter.
CommandDescriptor ExtensionCommand(std::string id, px::vn::CommandExecutor executor = {}) {
    CommandDescriptor descriptor;
    descriptor.id = std::move(id);
    descriptor.displayName = descriptor.id;
    px::vn::CommandParameterDescriptor count;
    count.name = "count";
    count.label = "count";
    count.type = px::VariantType::Integer;
    descriptor.parameters.push_back(std::move(count));
    descriptor.executor = std::move(executor);
    return descriptor;
}

std::string CustomNodeStory(const std::string& type) {
    return R"({"format":"PrismatiXRuntimeIR","schemaRevision":1,"documentId":"extension-story",
"committedRevision":1,"operations":[
{"operationId":"o1","sourceId":"s1","kind":"customNode","text":"","arguments":{"type":")" +
           type + R"(","value":"{\"count\":3}"}},
{"operationId":"o2","sourceId":"s2","kind":"dialogue","text":"","arguments":{"speaker":"Aoi","text":"Done."}}]})";
}

void TestRegistryOwnership(px::test::Suite& suite, const std::filesystem::path& root) {
    suite.Run("SessionsKeepTheirExtensionsApart", [&] {
        savecompat::Headless first(root);
        savecompat::Headless second(root);
        std::vector<std::int64_t> executed;
        suite.Require(static_cast<bool>(first.session.Commands().ReplaceSource(
                          "first.extension",
                          {ExtensionCommand("demo.first", [&](px::vn::CommandExecutionContext& context,
                                                              const px::vn::Command& command) {
                              suite.Expect(context.runtimeSession == &first.session,
                                           "executor receives its session");
                              const px::Variant* count = command.FindTyped("count");
                              executed.push_back(count && count->TryGet<std::int64_t>()
                                                     ? *count->TryGet<std::int64_t>()
                                                     : -1);
                              return px::vn::CommandExecutionResult{};
                          })})),
                      "extension registers on the first session");
        suite.Expect(first.session.Commands().Find("demo.first") != nullptr &&
                         second.session.Commands().Find("demo.first") == nullptr &&
                         CommandRegistry::Global().Find("demo.first") == nullptr,
                     "only the first session's registry knows the extension");

        std::vector<std::string> secondHost;
        second.session.SetExtensionCommandHandler([&](const px::vn::Command& command) {
            secondHost.push_back(command.Get("value"));
            return true;
        });
        suite.Require(first.session.StartRuntimeIrText(CustomNodeStory("demo.first"),
                                                       "Runtime/first.pxir"),
                      "first session runs its extension command");
        suite.Expect(executed == std::vector<std::int64_t>{3},
                     "the executor ran in the VM with typed arguments");
        suite.Require(second.session.StartRuntimeIrText(CustomNodeStory("demo.first"),
                                                        "Runtime/second.pxir"),
                      "second session runs the same story");
        suite.Expect(secondHost == std::vector<std::string>{R"({"count":3})"},
                     "without the extension the command reaches the host untyped");
    });

    suite.Run("BuiltinsCannotBeOverridden", [&] {
        CommandRegistry registry;
        suite.Expect(!registry.Register(ExtensionCommand("bg")), "Register rejects a built-in id");
        suite.Expect(!registry.ReplaceSource("ext", {ExtensionCommand("say")}),
                     "ReplaceSource rejects a built-in id");
        suite.Expect(static_cast<bool>(registry.RemoveSource("")) &&
                         registry.Find("say") == CommandRegistry::FindBuiltin("say"),
                     "built-ins survive source removal");
        suite.Expect(registry.Find("say")->opcode == CommandOpcode::Say,
                     "a registry's built-in is the shared descriptor");
        CommandDescriptor smuggled = ExtensionCommand("ext.cmd");
        smuggled.opcode = CommandOpcode::Bg;
        smuggled.host = CommandHost::Vm;
        suite.Require(static_cast<bool>(registry.Register(smuggled)), "extension registers");
        suite.Expect(registry.Find("ext.cmd")->opcode == CommandOpcode::None &&
                         registry.Find("ext.cmd")->host == CommandHost::Extension,
                     "an extension cannot claim a built-in opcode or layer");
    });

    suite.Run("SuspendingExecutorAndReplacedSource", [&] {
        savecompat::Headless headless(root);
        int calls = 0;
        const auto suspend = [&](px::vn::CommandExecutionContext&, const px::vn::Command&) {
            ++calls;
            return px::vn::CommandExecutionResult{px::vn::CommandExecutionState::Suspended, {}};
        };
        auto& commands = headless.session.Commands();
        suite.Require(static_cast<bool>(commands.ReplaceSource(
                          "wait.extension", {ExtensionCommand("demo.wait", suspend)})),
                      "suspending extension registers");
        suite.Require(headless.session.StartRuntimeIrText(CustomNodeStory("demo.wait"),
                                                          "Runtime/wait.pxir"),
                      "story starts");
        suite.Expect(calls == 1 && headless.session.VM().State() ==
                                       px::vn::VMState::WaitingExternal,
                     "a suspended executor holds the story");
        headless.session.VM().NotifyExternalDone();
        suite.Expect(headless.session.Dialogue().State().fullText == "Done.",
                     "the host resumes the story after the command");

        // Unloading the extension: the VM drops the executor it resolved.
        std::vector<std::string> host;
        headless.session.SetExtensionCommandHandler([&](const px::vn::Command& command) {
            host.push_back(command.type);
            return true;
        });
        suite.Require(static_cast<bool>(commands.RemoveSource("wait.extension")),
                      "extension unloads");
        suite.Require(headless.session.VM().RestartAt(0), "story restarts");
        suite.Expect(calls == 1 && host == std::vector<std::string>{"demo.wait"},
                     "a removed executor is not called again");
    });

    // ctx.session.say before the handler's first await runs while the VM
    // still holds the state the Story came from (idle at the start, after
    // the previous command or a choice): the line shows all the same (PXVM7602
    // before).
    suite.Run("ExtensionCommandSaysBeforeItsFirstAwait", [&] {
        savecompat::Headless headless(root);
        std::vector<std::string> said;
        const auto say = [&](px::vn::CommandExecutionContext&, const px::vn::Command& command) {
            px::vn::Command line = command;
            line.type = "say";
            line.args.clear();
            line.typedArgs.clear();
            line.args.push_back({"text", "Line " + std::to_string(said.size() + 1)});
            const bool shown = headless.session.VM().PresentScriptSay(line).IsOk();
            said.push_back(shown ? headless.session.Dialogue().State().fullText : std::string("failed"));
            return px::vn::CommandExecutionResult{px::vn::CommandExecutionState::Suspended, {}};
        };
        suite.Require(static_cast<bool>(headless.session.Commands().ReplaceSource(
                          "say.extension", {ExtensionCommand("demo.say", say)})),
                      "saying extension registers");
        const std::string story = R"({"format":"PrismatiXRuntimeIR","schemaRevision":1,"documentId":"extension-story",
"committedRevision":1,"operations":[
{"operationId":"o1","sourceId":"s1","kind":"customNode","text":"","arguments":{"type":"demo.say","value":"{\"count\":1}"}},
{"operationId":"o2","sourceId":"s2","kind":"customNode","text":"","arguments":{"type":"demo.say","value":"{\"count\":2}"}},
{"operationId":"o3","sourceId":"s3","kind":"dialogue","text":"","arguments":{"speaker":"Aoi","text":"Done."}}]})";
        suite.Require(headless.session.StartRuntimeIrText(story, "Runtime/say.pxir"), "story starts");
        suite.Expect(said == std::vector<std::string>{"Line 1"} &&
                         headless.session.VM().State() == px::vn::VMState::WaitingExternal,
                     "the first command says its line at the start and waits");
        headless.session.VM().NotifyExternalDone();
        suite.Expect(said == std::vector<std::string>{"Line 1", "Line 2"},
                     "the next command says its line after the previous one ended");
        headless.session.VM().NotifyExternalDone();
        suite.Expect(headless.session.Dialogue().State().fullText == "Done.", "the story goes on after both");
    });
}

void TestSaveCompatibility(px::test::Suite& suite, const std::filesystem::path& root,
                           const std::filesystem::path& fixtures) {
    suite.Run("SameStorySavesTheSameBytes", [&] {
        px::test::TempDirectory written("vm-registry-saves");
        suite.Require(savecompat::WriteSaves(root, written.path), "current engine writes saves");
        for (int slot = 1; slot <= savecompat::kSavePoints; ++slot) {
            const std::string name = "save_" + std::to_string(slot) + ".pxsav";
            const std::string again = ReadFile(written.path / name);
            const std::string writtenSave = CanonicalSave(again);
            const std::string committedSave = CanonicalSave(ReadFile(fixtures / name));
            suite.Expect(!writtenSave.empty() && writtenSave == committedSave,
                         "save matches the one the previous engine wrote (clips in id order)",
                         name + ": " + savecompat::DescribeDifference(writtenSave, committedSave));
            // The engine itself writes the clips in id order.
            const Json saved = Json::parse(again.substr(again.find('\n') + 1), nullptr, false);
            std::vector<std::string> ids;
            if (saved.is_object())
                for (const Json& clip : saved["state"].value("animationClips", Json::array()))
                    ids.push_back(Json::parse(clip.get<std::string>(), nullptr, false).value("id", std::string()));
            suite.Expect(!ids.empty() && std::ranges::is_sorted(ids),
                         "a save lists its animation clips in id order", name);
        }
    });

    suite.Run("PreviousEngineSavesLoad", [&] {
        px::progress::SaveSystem saves;
        saves.Configure(fixtures.string(), nullptr);
        Fingerprinter fingerprint;
        for (int slot = 1; slot <= savecompat::kSavePoints; ++slot) {
            const auto snapshot = saves.Load(slot);
            suite.Require(snapshot.has_value(), "fixture save loads", std::to_string(slot));
            savecompat::Headless headless(root);
            px::RuntimeSession::GameState state;
            state.runtimeProgram = headless.session.PrepareRuntimeIr(std::string(savecompat::kStoryPath));
            state.vm = snapshot->vm;
            state.dialogue = snapshot->dialogue;
            state.typedVariables = snapshot->typedVariables;
            state.stage = snapshot->stage;
            state.audio = snapshot->audio;
            state.backlog = snapshot->backlog;
            state.routes = snapshot->routes;
            state.timelines = snapshot->timelines;
            state.animationClips = snapshot->animationClips;
            state.ui = snapshot->ui;
            suite.Require(static_cast<bool>(headless.session.RestoreState(state)),
                          "previous engine's save restores", std::to_string(slot));
            // The state the old save restores is the one the story reaches now.
            savecompat::Headless executed(root);
            suite.Require(savecompat::AdvanceTo(executed.session, slot - 1),
                          "story reaches the save point");
            suite.Expect(fingerprint(headless.session) == fingerprint(executed.session),
                         "previous engine's save restores the state the story reaches",
                         std::to_string(slot));
            if (slot == 1) {
                Step(headless.session);
                suite.Expect(headless.session.Dialogue().State().fullText == "The room is quiet.",
                             "story continues from the loaded line");
            }
            if (slot == savecompat::kSavePoints) {
                headless.session.SelectChoice(0);
                suite.Expect(headless.session.Dialogue().State().fullText == "Then stay a while.",
                             "a loaded choice continues to its target");
            }
        }
    });
}

// ---------------------------------------------------------------------------
// Runtime IR operation -> native command: what the adapter does with each
// argument the authoring SDK's compiler emits. Verified here against the
// adapter; the authoring SDK checks its Story schema against it.

struct IrArgument {
    const char* ir;
    const char* native;  // native argument name; nullptr: read, not passed on
    const char* sample;
};

struct IrMapping {
    const char* kind;
    // Selector argument and value that pick this mapping, if any; "*" is
    // any non-empty value.
    const char* selector;
    const char* selectorValue;
    const char* command;
    std::vector<IrArgument> arguments;
};

const std::vector<IrMapping>& IrMappings() {
    static const std::vector<IrMapping> mappings = {
        {"scene", nullptr, nullptr, "chapter", {{"title", "title", "One"}}},
        {"callFragment", nullptr, nullptr, "call", {{"target", "target", "frag"},
            {"args", "args", R"({"x":{"kind":"literal","value":1}})"}, {"result", "result", "price"},
            {"resultType", "resultType", "integer"}, {"resultScope", "resultScope", "session"}}},
        {"fragment", nullptr, nullptr, "label", {{"target", "name", "frag"}}},
        {"return", nullptr, nullptr, "return", {{"expression", "expression", R"({"kind":"literal","value":1})"}}},
        {"endStory", nullptr, nullptr, "jump", {}},
        {"dialogue", nullptr, nullptr, "say",
         {{"speaker", "speaker", "Aoi"}, {"character", "char", "aoi"}, {"text", "value", "Hi"},
          {"color", "color", "1,2,3"}, {"outline", "outline", "1,2,3"}, {"speed", "speed", "30"},
          {"effect", "effect", "wave"}, {"voice", "voice", "v.ogg"}, {"face", "face", "smile"},
          {"extend", "extend", "true"}, {"direction", "direction", "off"},
          {"conditions", "conditions", R"([{"kind":"literal","value":true}])"},
          {"interpolations", "interpolations", R"([{"kind":"literal","value":1}])"}}},
        {"narration", nullptr, nullptr, "say",
         {{"character", "char", "aoi"}, {"text", "value", "Hi"}, {"color", "color", "1,2,3"},
          {"outline", "outline", "1,2,3"}, {"speed", "speed", "30"}, {"effect", "effect", "wave"},
          {"voice", "voice", "v.ogg"}, {"face", "face", "smile"}, {"extend", "extend", "true"},
          {"conditions", "conditions", R"([{"kind":"literal","value":true}])"},
          {"interpolations", "interpolations", R"([{"kind":"literal","value":1}])"}}},
        {"choiceOption", nullptr, nullptr, "choice",
         {{"text", "text", "Go"}, {"target", "target", "next"}, {"condition", "condition", "x > 1"},
          {"conditions", "conditions", R"([{"kind":"literal","value":true}])"},
          {"interpolations", "interpolations", R"([{"kind":"literal","value":1}])"},
          {"else", "else", "disabled"}, {"reason", "reason", "Not yet"},
          {"timeout", "timeout", "5s"}, {"timeoutTarget", "timeoutTarget", "late"},
          {"timeoutOption", "timeoutOption", "2"}}},
        {"background", nullptr, nullptr, "bg",
         {{"asset", "file", "a.png"}, {"duration", "time", "500ms"},
          // A style other than dissolve: the background changes at once and a
          // screen_transition that the style arguments go to follows it.
          {"transition", nullptr, "fade"}, {"color", nullptr, "FFFFFF"}, {"hold", nullptr, "200ms"},
          {"pattern", nullptr, "iris"}, {"rule", nullptr, "r.png"}, {"softness", nullptr, "0.2"},
          {"reverse", nullptr, "true"}, {"x", "x", "1"},
          {"y", "y", "1"}, {"zoom", "zoom", "1.2"}, {"rotate", "rotate", "5"},
          {"anchor", "anchor", "1,2"}, {"ease", "ease", "linear"}, {"fromX", "from_x", "1"},
          {"fromY", "from_y", "1"}, {"fromZoom", "from_zoom", "1"}}},
        {"image", nullptr, nullptr, "layer",
         {{"name", "name", "sign"}, {"asset", "file", "a.png"}, {"duration", "time", "500ms"},
          {"x", "x", "1"}, {"y", "y", "1"}, {"zoom", "zoom", "1.2"}, {"rotate", "rotate", "5"},
          {"anchor", "anchor", "1,2"}, {"alpha", "alpha", "1"}, {"z", "z", "1"},
          {"ease", "ease", "linear"}, {"fromX", "from_x", "1"}, {"fromY", "from_y", "1"},
          {"fromZoom", "from_zoom", "1"}, {"fromAlpha", "from_alpha", "0"}}},
        {"hideImage", nullptr, nullptr, "layer_clear",
         {{"name", "name", "sign"}, {"duration", "time", "500ms"}}},
        {"transition", nullptr, nullptr, "screen_transition",
         {{"duration", "time", "500ms"}, {"style", "style", "wipe"}, {"color", "color", "FFFFFF"},
          {"hold", "hold", "200ms"}, {"pattern", "pattern", "iris"}, {"rule", "rule", "r.png"},
          {"softness", "softness", "0.2"}, {"reverse", "reverse", "true"},
          {"wait", "wait", "true"}, {"effect", "effect", "wipe"}, {"params", "params", "{}"}}},
        {"showCharacter", "faces", "*", "char_face",
         {{"character", "id", "aoi"}, {"transition", "transition", "dissolve"},
          {"duration", "fade", "800ms"}, {"color", nullptr, "FFFFFF"}, {"hold", nullptr, "200ms"},
          {"pattern", nullptr, "iris"}, {"rule", nullptr, "r.png"}, {"softness", nullptr, "0.2"},
          {"reverse", nullptr, "true"},
          {"faces", "faces", R"([{"base":"b","sprite":"f.png"}])"}}},
        {"showCharacter", nullptr, nullptr, "char",
         {{"character", "id", "aoi"}, {"sprite", "file", "a.png"},
          {"expression", "expression", "smile"}, {"position", "pos", "2"}, {"x", "x", "1"},
          {"y", "y", "1"}, {"scale", "scale", "1.1"}, {"rotate", "rotate", "5"},
          {"defaultScale", "defaultScale", "1"}, {"defaultY", "defaultY", "0"},
          {"z", "z", "1"}, {"flip", "flip", "true"}, {"anchor", "anchor", "0.4"},
          // dissolve fades the character itself over `duration`.
          {"transition", nullptr, "dissolve"}, {"duration", "fade", "800ms"}, {"color", nullptr, "FFFFFF"},
          {"hold", nullptr, "200ms"}, {"pattern", nullptr, "iris"}, {"rule", nullptr, "r.png"},
          {"softness", nullptr, "0.2"}, {"reverse", nullptr, "true"}}},
        {"hideCharacter", nullptr, nullptr, "char_clear",
         {{"character", "id", "aoi"}, {"transition", nullptr, "dissolve"}, {"duration", "fade", "800ms"},
          {"color", nullptr, "FFFFFF"}, {"hold", nullptr, "200ms"}, {"pattern", nullptr, "iris"},
          {"rule", nullptr, "r.png"}, {"softness", nullptr, "0.2"}, {"reverse", nullptr, "true"}}},
        {"hideCharacters", nullptr, nullptr, "char_clear_all",
         {{"transition", nullptr, "dissolve"}, {"duration", "fade", "800ms"}, {"color", nullptr, "FFFFFF"},
          {"hold", nullptr, "200ms"}, {"pattern", nullptr, "iris"}, {"rule", nullptr, "r.png"},
          {"softness", nullptr, "0.2"}, {"reverse", nullptr, "true"}}},
        {"voice", nullptr, nullptr, "voice",
         {{"asset", "file", "v.ogg"}, {"fade", "fade", "100ms"}, {"volume", "volume", "80"}}},
        {"bgm", nullptr, nullptr, "bgm",
         {{"asset", "file", "m.ogg"}, {"fade", "fade", "100ms"}, {"volume", "volume", "80"},
          {"queue", "queue", R"(["q.ogg"])"}, {"loop", "loop", "true"},
          {"loopStart", "loopStart", "12.5s"}, {"loopEnd", "loopEnd", "40s"}}},
        {"musicControl", nullptr, nullptr, "bgm_control",
         {{"op", "op", "queue"}, {"queue", "queue", R"(["q.ogg"])"}, {"fade", "fade", "100ms"},
          {"loop", "loop", "true"}, {"loopStart", "loopStart", "1s"}, {"loopEnd", "loopEnd", "2s"}}},
        {"soundEffect", nullptr, nullptr, "se",
         {{"asset", "file", "s.ogg"}, {"fade", "fade", "100ms"}, {"volume", "volume", "80"},
          {"loop", "loop", "true"}, {"channel", "channel", "2"}}},
        {"ambience", nullptr, nullptr, "ambience",
         {{"asset", "file", "a.ogg"}, {"fade", "fade", "100ms"}, {"volume", "volume", "80"},
          {"loop", "loop", "true"}, {"loopStart", "loopStart", "1s"}, {"loopEnd", "loopEnd", "2s"}}},
        {"stopBgm", nullptr, nullptr, "stopbgm", {{"fade", "fade", "100ms"}}},
        {"stopAmbience", nullptr, nullptr, "stopambience", {{"fade", "fade", "100ms"}}},
        {"video", nullptr, nullptr, "video",
         {{"asset", "file", "v.mp4"}, {"skippable", "skippable", "true"}}},
        {"setVariable", "add", "*", "var",
         {{"name", "name", "x"}, {"scope", "scope", "session"}, {"add", "add", "2"}}},
        {"setVariable", "expression", "*", "var",
         {{"name", "name", "x"}, {"scope", "scope", "session"},
          {"expression", "expression", R"({"kind":"variable","name":"y"})"},
          {"type", "type", "integer"}}},
        {"setVariable", nullptr, nullptr, "var",
         {{"name", "name", "x"}, {"scope", "scope", "session"}, {"value", "value", "3"},
          {"type", nullptr, "integer"}}},
        {"condition", nullptr, nullptr, "branch", {{"expression", "expression", "x > 1"}}},
        {"else", nullptr, nullptr, "jump", {}},
        {"endCondition", nullptr, nullptr, nullptr, {}},
        {"label", nullptr, nullptr, "label", {{"target", "name", "here"},
            {"params", "params", R"([{"name":"x","value":"1","type":"integer"}])"}}},
        {"jump", nullptr, nullptr, "jump", {{"target", "target", "here"}}},
        {"wait", "click", "*", "wait", {{"click", "click", "true"}}},
        {"wait", nullptr, nullptr, "wait", {{"duration", "ms", "500ms"}}},
        {"timeline", "mode", "stage-motion", "stage_motion",
         {{"mode", nullptr, "stage-motion"}, {"timeline", "path", "m.pxmotion"},
          {"await", "await", "true"}, {"speed", "speed", "1"}}},
        {"timeline", "mode", "stage-motion-stop", "stage_motion_stop",
         {{"mode", nullptr, "stage-motion-stop"}}},
        {"timeline", "mode", "credits", "credits",
         {{"mode", nullptr, "credits"}, {"items", "items", R"([{"text":"Staff"}])"},
          {"duration", "ms", "30s"}, {"skippable", "skippable", "true"}, {"size", "size", "32"},
          {"color", "color", "#ffffff"}, {"font", "font", "f.ttf"}}},
        {"timeline", "mode", "move", "char_move",
         {{"mode", nullptr, "move"}, {"target", "id", "aoi"}, {"position", "pos", "2"},
          {"x", "x", "1"}, {"y", "y", "1"}, {"scale", "scale", "1"}, {"rotate", "rotate", "1"},
          {"ease", "ease", "linear"}, {"wait", "wait", "true"}, {"duration", "duration", "500ms"}}},
        {"timeline", "mode", "depth", "depth",
         {{"mode", nullptr, "depth"}, {"target", "target", "$bg"}, {"value", "value", "3"},
          {"ease", "ease", "linear"}, {"wait", "wait", "true"}, {"duration", "duration", "500ms"}}},
        {"timeline", "mode", "arrange", "arrange",
         {{"mode", nullptr, "arrange"}, {"value", "mode", "off"}}},
        {"timeline", "mode", "particles", "particles",
         {{"mode", nullptr, "particles"}, {"value", "value", "snow"}, {"amount", "amount", "1.8"},
          {"wind", "wind", "-1"}, {"layer", "layer", "back"}, {"duration", "duration", "2s"}}},
        {"timeline", "mode", "letterbox", "letterbox",
         {{"mode", nullptr, "letterbox"}, {"value", "value", "on"}, {"size", "size", "0.1"},
          {"color", "color", "000000"}, {"duration", "duration", "800ms"}}},
        {"timeline", "mode", "curtain", "curtain",
         {{"mode", nullptr, "curtain"}, {"value", "value", "on"}, {"color", "color", "ffffff"},
          {"duration", "duration", "1s"}}},
        {"timeline", "mode", "mask", "mask",
         {{"mode", nullptr, "mask"}, {"value", "value", "image"}, {"image", "image", "Assets/bg/mask.png"},
          {"amount", "amount", "0.8"}, {"duration", "duration", "800ms"}}},
        {"timeline", "mode", "caption", "caption",
         {{"mode", nullptr, "caption"}, {"text", "text", "Tokyo"}, {"style", "style", "place"},
          {"at", "at", "top-left"}, {"hold", "hold", "4s"}}},
        {"timeline", "mode", "direction", "direction",
         {{"mode", nullptr, "direction"}, {"value", "mode", "on"}, {"focus", "focus", "false"},
          {"camera", "camera", "true"}, {"motion", "motion", "false"}}},
        {"timeline", "mode", "animate", "anim",
         {{"mode", nullptr, "animate"}, {"target", "target", "aoi"}, {"x", "x", "1"},
          {"y", "y", "1"}, {"scale", "scale", "1"}, {"alpha", "alpha", "1"},
          {"ease", "ease", "linear"}, {"wait", "wait", "true"}, {"duration", "duration", "500ms"}}},
        {"timeline", nullptr, nullptr, "animation",
         {{"mode", nullptr, "timeline"}, {"timeline", "clip", "t.pxtimeline"},
          {"await", "await", "true"}, {"speed", "speed", "1"}}},
        {"effect", nullptr, nullptr, "screen_effect",
         {{"value", "preset", "flash"}, {"color", "color", "ffffff"}, {"alpha", "alpha", "1"},
          {"loop", "loop", "1"}, {"mode", "mode", "gray"}, {"params", "params", "{}"},
          {"duration", "duration", "200ms"}, {"amount", "amount", "0.5"}}},
        {"shake", nullptr, nullptr, "shake",
         {{"duration", "ms", "300ms"}, {"amplitude", "amp", "12"}, {"target", "target", "stage"},
          {"dir", "dir", "h"}, {"count", "count", "3"}}},
        {"actorAction", "image", "*", "actor_action",
         {{"image", "id", "sign"}, {"preset", "preset", "jump"}, {"size", "size", "1"},
          {"time", "time", "200ms"}, {"loop", "loop", "1"}, {"ease", "ease", "linear"}}},
        {"actorAction", nullptr, nullptr, "actor_action",
         {{"character", "id", "aoi"}, {"preset", "preset", "jump"}, {"size", "size", "1"},
          {"time", "time", "200ms"}, {"loop", "loop", "1"}, {"ease", "ease", "linear"}}},
        {"stopSoundEffect", nullptr, nullptr, "stopse",
         {{"fade", "fade", "100ms"}, {"channel", "channel", "2"}}},
        {"autoMode", nullptr, nullptr, "auto_mode",
         {{"mode", "mode", "on"}, {"speed", "speed", "30"}, {"wait", "wait", "1s"},
          {"lock", "lock", "true"}}},
        {"skipControl", nullptr, nullptr, "skip_control", {{"op", "op", "stop"}}},
        {"textMode", "mode", "nvl", "nvl", {{"mode", nullptr, "nvl"}}},
        {"textMode", "mode", "adv", "adv", {{"mode", nullptr, "adv"}}},
        {"textMode", "mode", "clear", "nvl_clear", {{"mode", nullptr, "clear"}}},
        {"stopVoice", nullptr, nullptr, "stopvoice", {}},
        {"ui", "operation", "input", "text_input",
         {{"operation", nullptr, "input"}, {"route", nullptr, "input"},
          {"variable", "variable", "name"},
          {"prompt", "prompt", "Name?"}, {"default", "default", "Aoi"},
          {"maxLength", "maxLength", "16"}, {"scope", "scope", "session"}}},
        {"ui", "operation", "notice", "notice",
         {{"operation", nullptr, "notice"}, {"text", "text", "Found the key"},
          {"duration", "duration", "2.5s"}}},
        {"ui", nullptr, nullptr, "route",
         {{"route", "route", "save"}, {"operation", "operation", "push"}}},
        {"hudVisibility", nullptr, nullptr, "hud_visibility",
         {{"visible", "visible", "true"}, {"time", "time", "200ms"}}},
        {"unlock", nullptr, nullptr, "unlock", {{"kind", "kind", "cg"}, {"id", "id", "cg1"}}},
        {"camera", "move", "*", "camera_move",
         {{"move", "move", "push-in"}, {"target", "target", "aoi"}, {"amount", "amount", "1.5"},
          {"ease", "ease", "linear"}, {"wait", "wait", "true"}, {"duration", "duration", "500ms"}}},
        {"camera", "value", "*", "screen_effect", {{"value", "preset", "pan"}}},
        {"camera", nullptr, nullptr, "camera",
         {{"x", "x", "1"}, {"y", "y", "1"}, {"zoom", "zoom", "1.2"}, {"ease", "ease", "linear"},
          {"wait", "wait", "true"}, {"duration", "duration", "500ms"}, {"rotate", "rotate", "-2"},
          {"focus", "focus", "1"}, {"target", "target", "aoi"}, {"blur", "blur", "0.6"}, {"sway", "sway", "0.5"}}},
        {"customNode", nullptr, nullptr, nullptr,
         {{"type", nullptr, "demo.cmd"}, {"value", nullptr, "{}"}}},
    };
    return mappings;
}

std::vector<px::vn::Command> CompileOperation(const IrMapping& mapping) {
    px::sdk::RuntimeIrDocument document;
    document.documentId = "mapping";
    document.committedRevision = 1;
    px::sdk::RuntimeIrOperation operation;
    operation.operationId = "op";
    operation.sourceId = "src";
    operation.sourceLine = 1;
    operation.kind = mapping.kind;
    for (const auto& argument : mapping.arguments) operation.arguments[argument.ir] = argument.sample;
    // "*" selects on a non-empty argument; the argument's sample supplies it.
    if (mapping.selector && std::strcmp(mapping.selectorValue, "*") != 0)
        operation.arguments[mapping.selector] = mapping.selectorValue;
    std::vector<px::sdk::RuntimeIrOperation> operations;
    if (std::strcmp(mapping.kind, "else") == 0 || std::strcmp(mapping.kind, "endCondition") == 0) {
        px::sdk::RuntimeIrOperation condition;
        condition.operationId = "if";
        condition.sourceId = "if-src";
        condition.kind = "condition";
        condition.arguments["expression"] = "x > 1";
        operations.push_back(std::move(condition));
    }
    operations.push_back(std::move(operation));
    if (std::strcmp(mapping.kind, "condition") == 0 || std::strcmp(mapping.kind, "else") == 0) {
        // A condition compiles only as part of a closed block.
        px::sdk::RuntimeIrOperation end;
        end.operationId = "end";
        end.sourceId = "end-src";
        end.kind = "endCondition";
        operations.push_back(std::move(end));
    }
    document.operations = std::move(operations);
    return px::CompileRuntimeIr(document, CommandRegistry::Builtins()).code;
}

void TestIrMappings(px::test::Suite& suite) {
    suite.Run("RuntimeIrMappingTableMatchesTheAdapter", [&] {
        for (const auto& mapping : IrMappings()) {
            const auto commands = CompileOperation(mapping);
            const std::string name = std::string(mapping.kind) +
                                     (mapping.selector ? std::string(" ") + mapping.selector : "");
            if (!mapping.command) continue;
            const px::vn::Command* command = nullptr;
            for (const auto& candidate : commands)
                if (candidate.sourceId == "src" && candidate.type == mapping.command) command = &candidate;
            suite.Require(command != nullptr, "operation compiles to its native command", name);
            suite.Expect(CommandRegistry::FindBuiltin(mapping.command) != nullptr,
                         "mapped command is a built-in", name);
            for (const auto& argument : mapping.arguments) {
                if (!argument.native) continue;
                suite.Expect(command->Has(argument.native),
                             "IR argument reaches its native argument",
                             name + "." + argument.ir + " -> " + argument.native);
            }
        }
    });
}

const char* TypeName(const px::VariantType type) {
    switch (type) {
        case px::VariantType::Null: return "any";
        case px::VariantType::Bool: return "boolean";
        case px::VariantType::Integer: return "integer";
        case px::VariantType::Number: return "number";
        case px::VariantType::String: return "string";
        case px::VariantType::ResourceRef: return "resource";
        case px::VariantType::Array: return "array";
        case px::VariantType::Object: return "object";
        default: return "other";
    }
}

const char* HostName(const CommandHost host) {
    switch (host) {
        case CommandHost::Vm: return "vm";
        case CommandHost::Session: return "session";
        case CommandHost::Player: return "player";
        case CommandHost::Extension: return "extension";
    }
    return "extension";
}

Json Manifest() {
    Json commands = Json::array();
    for (const auto& descriptor : CommandRegistry::BuiltinDescriptors()) {
        Json parameters = Json::array();
        for (const auto& parameter : descriptor.parameters) {
            Json entry{{"name", parameter.name}, {"type", TypeName(parameter.type)},
                       {"required", parameter.required}};
            if (!parameter.options.empty()) entry["options"] = parameter.options;
            parameters.push_back(std::move(entry));
        }
        commands.push_back({{"id", descriptor.id},
                            {"host", HostName(descriptor.host)},
                            {"previewSafe", descriptor.previewSafe},
                            {"seekSafe", descriptor.seekSafe},
                            {"rollbackSafe", descriptor.rollbackSafe},
                            {"allowAdditionalParameters", descriptor.allowAdditionalParameters},
                            {"parameters", std::move(parameters)}});
    }
    Json runtimeIr = Json::array();
    for (const auto& mapping : IrMappings()) {
        // How the adapter carries each argument over, observed by compiling
        // the sample: "copy" (the same text), "duration" (500ms/1.5s become
        // milliseconds) or "transform" (typed, label-qualified, ...).
        const auto compiled = CompileOperation(mapping);
        const px::vn::Command* command = nullptr;
        for (const auto& candidate : compiled)
            if (candidate.sourceId == "src" && mapping.command && candidate.type == mapping.command)
                command = &candidate;
        Json arguments = Json::object();
        for (const auto& argument : mapping.arguments) {
            if (!argument.native) {
                arguments[argument.ir] = nullptr;
                continue;
            }
            std::string conversion = "transform";
            if (const std::string* value = command ? command->Find(argument.native) : nullptr) {
                if (*value == argument.sample) conversion = "copy";
                else if (std::string_view(argument.sample).ends_with("s")) conversion = "duration";
            }
            arguments[argument.ir] = {{"native", argument.native}, {"conversion", conversion}};
        }
        Json entry{{"kind", mapping.kind}, {"arguments", std::move(arguments)}};
        entry["command"] = mapping.command ? Json(mapping.command) : Json(nullptr);
        if (mapping.selector) entry["when"] = {{mapping.selector, mapping.selectorValue}};
        runtimeIr.push_back(std::move(entry));
    }
    return {{"format", "PrismatiXNativeCommandRegistry"},
            {"revision", 1},
            {"generatedBy", "PrismatiXVmRegistryTests --write-manifest"},
            {"commands", std::move(commands)},
            {"runtimeIr", std::move(runtimeIr)}};
}

std::filesystem::path ManifestPath() {
    return std::filesystem::path(PRISMATIX_REPOSITORY_DIR) / "packages" / "authoring-sdk" /
           "test" / "fixtures" / "native-command-registry.json";
}

void TestManifest(px::test::Suite& suite) {
    suite.Run("CommittedManifestMatchesTheRegistry", [&] {
        const Json committed = Json::parse(ReadFile(ManifestPath()), nullptr, false);
        suite.Expect(!committed.is_discarded() && committed == Manifest(),
                     "packages/authoring-sdk/test/fixtures/native-command-registry.json is current",
                     "run PrismatiXVmRegistryTests --write-manifest after changing a built-in");
    });
}

}  // namespace

int main(int argc, char** argv) {
    if (argc == 3 && std::strcmp(argv[1], "--write-save-fixture") == 0) {
        px::test::TempDirectory assets("save-compatibility-assets");
        savecompat::WriteAssets(assets.path);
        return savecompat::WriteSaves(assets.path, argv[2]) ? 0 : 1;
    }
    if (argc == 2 && std::strcmp(argv[1], "--write-manifest") == 0) {
        WriteFile(ManifestPath(), Manifest().dump(2) + "\n");
        return 0;
    }
    px::test::Suite suite("VmRegistry");
    px::test::TempDirectory assets("vm-registry-assets");
    WriteSampleAssets(assets.path);
    TestBuiltinTable(suite);
    TestExecutionLayers(suite, assets.path);
    TestStateConsistency(suite, assets.path);
    TestRegistryOwnership(suite, assets.path);
    TestSaveCompatibility(suite, assets.path,
                          savecompat::FixtureDirectory(PRISMATIX_ENGINE_SOURCE_DIR));
    TestIrMappings(suite);
    TestManifest(suite);
    return suite.Finish();
}
