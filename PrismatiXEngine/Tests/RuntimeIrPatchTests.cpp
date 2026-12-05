#include "Engine/Audio/AudioEngine.h"
#include "Engine/Graphics/AssetCache.h"
#include "Engine/Graphics/Renderer2D.h"
#include "Engine/IO/VFS.h"
#include "Engine/Diagnostics/Diagnostic.h"
#include "Engine/SDK/SourceMap.h"
#include "Engine/Session/RuntimeSession.h"
#include "Engine/VN/Runtime/Backlog.h"
#include "Engine/VN/Runtime/Dialogue.h"
#include "Engine/VN/Runtime/Stage.h"
#include "Engine/VN/Runtime/VariableStore.h"
#include "Engine/VN/Runtime/VM.h"

#include <algorithm>
#include <cassert>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

px::vn::Command Say(std::string sourceId, std::string text) {
    px::vn::Command command;
    command.type = "say";
    command.sourceId = std::move(sourceId);
    command.args.push_back({"speaker", "雪"});
    command.args.push_back({"text", std::move(text)});
    return command;
}

px::vn::Program DialogueProgram(std::string text,
                                const bool appendOperation = false) {
    px::vn::Program program;
    program.code.push_back(Say("block-01", std::move(text)));
    program.branch.push_back(-1);
    if (appendOperation) {
        program.code.push_back(Say("block-02", "新增段落"));
        program.branch.push_back(-1);
    }
    return program;
}

px::vn::Program InfiniteJumpProgram() {
    px::vn::Command jump;
    jump.type = "jump";
    jump.sourceId = "loop-jump";
    jump.operationId = "loop-operation";
    jump.line = 42;
    jump.args.push_back({"target", "loop"});
    px::vn::Program program;
    program.code.push_back(std::move(jump));
    program.labels["loop"] = 0;
    program.branch.push_back(0);
    return program;
}

// A line, a [video], a line: a replay that passes waits reaches the second.
px::vn::Program VideoProgram() {
    px::vn::Program program;
    program.code.push_back(Say("before-video", "影片前"));
    px::vn::Command video;
    video.type = "video";
    video.sourceId = "video";
    video.args.push_back({"file", "op.webm"});
    program.code.push_back(std::move(video));
    program.code.push_back(Say("after-video", "影片後"));
    program.branch.assign(program.code.size(), -1);
    return program;
}

px::vn::Program ChoiceProgram(const std::string& documentId) {
    px::vn::Command choice;
    choice.type = "choice";
    choice.sourceId = "shared-source";
    choice.operationId = "shared-operation";
    choice.args.push_back({"text", "Choose"});
    px::vn::Program program;
    program.documentId = documentId;
    program.code.push_back(std::move(choice));
    program.branch.push_back(-1);
    return program;
}

}  // namespace

int main() {
    px::io::VFS vfs;
    px::audio::AudioEngine audio(vfs);
    px::graphics::AssetCache assets(nullptr, vfs);
    px::graphics::Renderer2D renderer(nullptr, assets);
    px::vn::Stage stage(renderer, assets);
    px::vn::Dialogue dialogue;
    px::vn::VariableStore variables;
    px::vn::Backlog backlog;
    px::vn::VM vm(vfs, audio, stage, dialogue, variables, backlog);

    constexpr const char* path = "memory://preview/runtime-ir.json";
    assert(vm.LoadCompiledProgram(DialogueProgram("修改前"), path));
    assert(vm.State() == px::vn::VMState::WaitingClick);
    assert(vm.ProgramCounter() == 1);
    assert(vm.CurrentSourceId() == "block-01");
    assert(dialogue.State().fullText == "修改前");
    assert(backlog.Entries().size() == 1);

    const auto patched =
        vm.PatchCompiledProgram(DialogueProgram("修改後"), path);
    assert(patched == px::vn::ProgramPatchStatus::Applied);
    assert(vm.State() == px::vn::VMState::WaitingClick);
    assert(vm.ProgramCounter() == 1);
    assert(vm.CurrentSourceId() == "block-01");
    assert(dialogue.State().fullText == "修改後");
    assert(backlog.Entries().size() == 1);

    const auto structural = vm.PatchCompiledProgram(
        DialogueProgram("不應套用", true), path);
    assert(structural == px::vn::ProgramPatchStatus::StructuralChange);
    assert(dialogue.State().fullText == "修改後");
    assert(vm.CurrentProgram().code.size() == 1);

    // A shared program refused as a patch is left whole, to be started instead.
    const auto shared = std::make_shared<const px::vn::Program>(DialogueProgram("共用", true));
    assert(vm.PatchCompiledProgram(shared, path) ==
           px::vn::ProgramPatchStatus::StructuralChange);
    assert(shared->code.size() == 2);
    assert(dialogue.State().fullText == "修改後");
    assert(vm.LoadCompiledProgram(shared, path));
    assert(dialogue.State().fullText == "共用");
    const auto sharedText = std::make_shared<const px::vn::Program>(DialogueProgram("共用後", true));
    assert(vm.PatchCompiledProgram(sharedText, path) ==
           px::vn::ProgramPatchStatus::Applied);
    assert(vm.CurrentSourceId() == "block-01");
    assert(dialogue.State().fullText == "共用後");
    assert(vm.PatchCompiledProgram(std::shared_ptr<const px::vn::Program>{}, path) ==
           px::vn::ProgramPatchStatus::InvalidProgram);

    backlog.Clear();
    const auto seek = vm.LoadCompiledProgramAt(
        DialogueProgram("第一段", true), path, 1);
    assert(seek == px::vn::ProgramSeekStatus::Applied);
    assert(vm.State() == px::vn::VMState::WaitingClick);
    assert(vm.ProgramCounter() == 2);
    assert(vm.CurrentSourceId() == "block-02");
    assert(dialogue.State().fullText == "新增段落");
    assert(backlog.Entries().empty());

    const auto invalidSeek = vm.LoadCompiledProgramAt(
        DialogueProgram("第一段", true), path, 2);
    assert(invalidSeek == px::vn::ProgramSeekStatus::InvalidOperation);

    auto replayProgram = DialogueProgram("第一段", true);
    replayProgram.labels["second-scene"] = 1;
    assert(vm.LoadCompiledProgram(std::move(replayProgram), path));
    assert(vm.CurrentSourceId() == "block-01");
    assert(vm.RestartAtLabel("second-scene"));
    assert(vm.State() == px::vn::VMState::WaitingClick);
    assert(vm.ProgramCounter() == 2);
    assert(vm.CurrentSourceId() == "block-02");
    assert(dialogue.State().fullText == "新增段落");
    assert(!vm.RestartAtLabel("missing-scene"));
    assert(vm.CurrentSourceId() == "block-02");

    // Past the last line the story has ended; a save made there is anchored
    // to that last line (it was refused with PXSAVE6101 for an empty anchor).
    // The first click may only finish showing the line; keep going until it ends.
    for (int click = 0; click < 4 && vm.State() == px::vn::VMState::WaitingClick; ++click) {
        vm.OnAdvance();
        vm.Update(static_cast<std::uint64_t>(click + 1) * 1000, 1.0f);
    }
    assert(vm.ProgramCounter() >= 2 && vm.State() != px::vn::VMState::WaitingClick);
    assert(vm.CurrentSourceId() == "block-02");
    assert(vm.CurrentOperationIndex() == 1);

    // Restarting without running leaves the program Idle at the index, for
    // a replay to run it.
    assert(vm.RestartAt(0, /*run=*/false));
    assert(vm.State() == px::vn::VMState::Idle && vm.ProgramCounter() == 0);
    assert(!vm.RestartAt(9, false));

    // A replay stops at a [video]; one that passes waits does not play it.
    int videosStarted = 0;
    vm.SetVideoHook([&videosStarted](const std::string&, bool) { ++videosStarted; });
    assert(vm.LoadCompiledProgram(VideoProgram(), path));
    assert(vm.RestartAt(0, false));
    assert(vm.ReplayCompiledProgramAt(2) == px::vn::ProgramSeekStatus::UnsupportedBlockingState);
    assert(videosStarted == 1);
    vm.SetPassWaits(true);
    assert(vm.RestartAt(0, false));
    assert(vm.ReplayCompiledProgramAt(2) == px::vn::ProgramSeekStatus::Applied);
    vm.DebugContinue();
    assert(vm.State() == px::vn::VMState::WaitingClick);
    assert(vm.CurrentSourceId() == "after-video");
    assert(videosStarted == 1);
    vm.SetPassWaits(false);
    vm.SetVideoHook({});

    std::vector<std::string> choiceSeen;
    vm.SetChoiceSeenHook(
        [&choiceSeen](const std::string& key) { choiceSeen.push_back(key); });
    assert(vm.LoadCompiledProgram(ChoiceProgram("document-a"), path));
    vm.SelectChoice(0);
    assert(vm.LoadCompiledProgram(ChoiceProgram("document-b"), path));
    vm.SelectChoice(0);
    assert(choiceSeen.size() == 2 && choiceSeen[0] != choiceSeen[1]);
    assert(choiceSeen[0] ==
           "document-a:shared-source:shared-operation");

    auto scriptProgram = DialogueProgram("Story line");
    scriptProgram.documentId = "script-document";
    assert(vm.LoadCompiledProgram(std::move(scriptProgram), path));
    const int scriptSavePoint = vm.SavePoint();
    const auto scriptState = vm.State();
    backlog.Clear();
    std::vector<std::string> scriptSeen;
    vm.SetSeenHook([&scriptSeen](const std::string& key) {
        scriptSeen.push_back(key);
        return false;
    });
    auto scriptedSay = Say("script-line", "Script text");
    scriptedSay.operationId = "script-operation";
    assert(vm.PresentScriptSay(scriptedSay).IsOk());
    assert(scriptSeen == std::vector<std::string>{
        "script-document:script-line:script-operation"});
    assert(!vm.CurrentLineSeen());
    assert(dialogue.State().speaker == "雪" &&
           dialogue.State().fullText == "Script text");
    assert(backlog.Entries().size() == 1 &&
           backlog.Entries().back().sourceId == "script-line" &&
           backlog.Entries().back().operationId == "script-operation");
    assert(vm.SavePoint() == scriptSavePoint && vm.State() == scriptState);
    scriptedSay.operationId.clear();
    assert(!vm.PresentScriptSay(scriptedSay));
    assert(backlog.Entries().size() == 1);

    px::vn::VMConfig limits;
    limits.maxInstructionsPerTick = 4;
    limits.maxInstructionsWithoutYield = 12;
    vm.SetConfig(limits);
    assert(vm.LoadCompiledProgram(InfiniteJumpProgram(), path));
    assert(vm.State() == px::vn::VMState::Running);
    vm.Update(1, 0.016f);
    vm.Update(2, 0.016f);
    assert(vm.State() == px::vn::VMState::Finished);
    assert(vm.LastRunResult().status == px::vn::VMRunStatus::Faulted);

    const auto invalidMap = px::sdk::ParseSourceMap(R"({
      "format":"PrismatiXSourceMap","schemaRevision":1,"documentId":"doc",
      "mappings":[{"operationId":"op","sourceId":"source",
        "sourceUri":"../outside.pxstory","startLine":1,"startColumn":1,
        "endLine":1,"endColumn":2}]
    })");
    assert(!invalidMap.Valid());

    px::RuntimeSession session({vfs, audio, renderer, assets});
    const auto prepared = std::make_shared<const px::vn::Program>(
        DialogueProgram("背景預載完成"));
    assert(session.StartPreparedRuntimeIr(
        prepared, "Content/Runtime/preloaded.pxir",
        /*resetVariables=*/false));
    assert(session.RuntimeProgramIdentity() == prepared);
    assert(session.Dialogue().State().fullText == "背景預載完成");

    assert(session.SetSourceMapText(R"({
      "format":"PrismatiXSourceMap","schemaRevision":1,"documentId":"loop-document",
      "mappings":[
        {"operationId":"label-operation","sourceId":"label-source",
         "sourceUri":"Story/Loop.pxstory","startLine":6,"startColumn":1,
         "endLine":6,"endColumn":7},
        {"operationId":"jump-operation","sourceId":"jump-source",
         "sourceUri":"Story/Loop.pxstory","startLine":77,"startColumn":3,
         "endLine":77,"endColumn":14}
      ]
    })", "Content/Runtime/loop.pxmap"));
    px::vn::VMConfig mappedLimits;
    mappedLimits.maxInstructionsPerTick = 3;
    mappedLimits.maxInstructionsWithoutYield = 9;
    session.VM().SetConfig(mappedLimits);
    std::vector<px::diag::Diagnostic> emitted;
    px::diag::Global().SetListener(
        [&emitted](const px::diag::Diagnostic& diagnostic) {
            emitted.push_back(diagnostic);
        });
    assert(session.StartRuntimeIrText(R"({
      "format":"PrismatiXRuntimeIR","schemaRevision":1,
      "documentId":"loop-document","committedRevision":1,
      "operations":[
        {"operationId":"label-operation","sourceId":"label-source",
         "sourceLine":6,"kind":"label","text":"loop",
         "arguments":{"target":"loop"}},
        {"operationId":"jump-operation","sourceId":"jump-source",
         "sourceLine":77,"kind":"jump","text":"loop",
         "arguments":{"target":"loop"}}
      ]
    })", "Content/Runtime/loop.pxir"));
    session.Update(1, 0.016f);
    session.Update(2, 0.016f);
    px::diag::Global().SetListener({});
    const auto mappedFatal = std::find_if(
        emitted.begin(), emitted.end(), [](const auto& diagnostic) {
            return diagnostic.code == "PXRUNTIME7311";
        });
    assert(mappedFatal != emitted.end());
    // The fatal names the loop: it is reported at the label the jump goes
    // back to (a Story [while] line), mapped through the source map.
    assert(mappedFatal->source.path == "Story/Loop.pxstory");
    assert(mappedFatal->source.line == 6);
    assert(mappedFatal->source.column == 1);
    assert(mappedFatal->source.endLine == 6);
    assert(mappedFatal->source.endColumn == 7);
    assert(mappedFatal->documentId == "loop-document");
    assert(mappedFatal->sourceId == "label-source");
    assert(mappedFatal->operationId == "label-operation");
    assert(mappedFatal->message.find("loop starting at line 6") != std::string::npos);

    // The same story and source map in their binary form (what the compiler
    // writes): the session compiles the IR from views of its bytes, checks it
    // against the map and maps the diagnostic the same way.
    {
        const std::string loopIr = R"({
          "format":"PrismatiXRuntimeIR","schemaRevision":1,
          "documentId":"loop-document","committedRevision":1,
          "operations":[
            {"operationId":"label-operation","sourceId":"label-source",
             "sourceLine":6,"kind":"label","text":"loop",
             "arguments":{"target":"loop"}},
            {"operationId":"jump-operation","sourceId":"jump-source",
             "sourceLine":77,"kind":"jump","text":"loop",
             "arguments":{"target":"loop"}}
          ]
        })";
        const auto parsedIr = px::sdk::ParseRuntimeIr(loopIr);
        assert(parsedIr.Valid());
        const std::string binaryIr = px::sdk::SerializeRuntimeIr(parsedIr.document);
        px::RuntimeSession binarySession({vfs, audio, renderer, assets});
        const auto parsedMap = px::sdk::ParseSourceMap(R"({
          "format":"PrismatiXSourceMap","schemaRevision":1,"documentId":"loop-document",
          "mappings":[
            {"operationId":"label-operation","sourceId":"label-source",
             "sourceUri":"Story/Loop.pxstory","startLine":6,"startColumn":1,
             "endLine":6,"endColumn":7},
            {"operationId":"jump-operation","sourceId":"jump-source",
             "sourceUri":"Story/Loop.pxstory","startLine":77,"startColumn":3,
             "endLine":77,"endColumn":14}
          ]
        })");
        assert(parsedMap.Valid());
        assert(binarySession.SetSourceMapText(px::sdk::SerializeSourceMap(parsedMap.document),
                                              "Content/Runtime/loop.pxmap"));
        binarySession.VM().SetConfig(mappedLimits);
        std::vector<px::diag::Diagnostic> binaryEmitted;
        px::diag::Global().SetListener(
            [&binaryEmitted](const px::diag::Diagnostic& diagnostic) {
                binaryEmitted.push_back(diagnostic);
            });
        assert(binarySession.StartRuntimeIrText(binaryIr, "Content/Runtime/loop.pxir"));
        binarySession.Update(1, 0.016f);
        binarySession.Update(2, 0.016f);
        px::diag::Global().SetListener({});
        const auto binaryFatal = std::find_if(
            binaryEmitted.begin(), binaryEmitted.end(), [](const auto& diagnostic) {
                return diagnostic.code == "PXRUNTIME7311";
            });
        assert(binaryFatal != binaryEmitted.end());
        assert(binaryFatal->source.path == "Story/Loop.pxstory");
        assert(binaryFatal->source.line == 6 && binaryFatal->source.column == 1);
        assert(binaryFatal->operationId == "label-operation");

        // A map that disagrees with the binary IR is refused as with JSON.
        auto wrongLine = parsedMap.document;
        wrongLine.mappings[1].startLine = 78;
        wrongLine.mappings[1].endLine = 78;
        px::RuntimeSession mismatched({vfs, audio, renderer, assets});
        assert(mismatched.SetSourceMapText(px::sdk::SerializeSourceMap(wrongLine),
                                           "Content/Runtime/loop.pxmap"));
        assert(!mismatched.StartRuntimeIrText(binaryIr, "Content/Runtime/loop.pxir"));
        // A damaged binary IR is refused with the contract's diagnostic.
        px::RuntimeSession damaged({vfs, audio, renderer, assets});
        assert(!damaged.StartRuntimeIrText(std::string_view(binaryIr).substr(0, binaryIr.size() - 2),
                                           "Content/Runtime/loop.pxir"));
    }

    return 0;
}
