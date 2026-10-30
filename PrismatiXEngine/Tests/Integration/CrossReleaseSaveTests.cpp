// A save made on one release of a game loads on the next one, whatever the
// update changed in the Story.
//
// Build A plays a three-scene story to a save point and saves (through the
// save envelope a slot file holds). Build B is the same game after an update.
// The save is placed in B's program the way the Player's LoadSlot places it
// (progress::PlaceSaveInProgram, then ForgetMissingMedia), restored into a
// session of B, and run until it shows a line:
//
// - an unchanged line, or a line whose text was edited, resumes exactly;
// - a deleted line resumes at the nearest earlier label;
// - a deleted scene resumes at the nearest earlier label of what is left;
// - a renamed label still takes a pending choice to its (renamed) target;
// - a removed image no longer blocks the restore;
// - a save whose every read line is gone starts the story again.
//
// Variables and read flags come back as saved in every case.
#include "Engine/Progression/SaveResume.h"
#include "Engine/Progression/SaveSystem.h"
#include "Engine/Support/Utf8Path.h"
#include "Tests/TestSupport/SaveCompatibilityFixture.h"
#include "Tests/TestSupport/TestHarness.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;
namespace savecompat = px::test::savecompat;
using Json = nlohmann::json;
using px::progress::SaveResumeKind;

struct Operation {
    std::string id;  // sourceId; the operation ID derives from it
    std::string kind;
    Json arguments = Json::object();
    std::string text;
};

Operation Say(std::string id, std::string text) {
    return {std::move(id), "dialogue", {{"speaker", "Aoi"}, {"text", std::move(text)}}};
}

Operation LabelOf(std::string id, const std::string& name) {
    return {std::move(id), "label", {{"target", name}}, "*" + name};
}

// Build A. Save points (AdvanceTo): 0 "Good morning.", 1 "Nice weather.",
// 2 "Shall we talk?", 3 "About the festival.", 4 "The festival is busy.",
// 5 "Lanterns everywhere.", 6 "Night falls.", 7 the choice.
std::vector<Operation> BuildA() {
    return {
        {"s1", "scene", {{"title", "Morning"}}},
        {"s2", "background", {{"asset", "Content/Images/room.png"}, {"duration", "0ms"}}},
        LabelOf("s3", "morning"),
        Say("s4", "Good morning."),
        Say("s5", "Nice weather."),
        LabelOf("s6", "talk"),
        Say("s7", "Shall we talk?"),
        Say("s8", "About the festival."),
        {"s9", "setVariable", {{"name", "met"}, {"value", "true"}, {"type", "boolean"}}},
        {"s10", "scene", {{"title", "Festival"}}},
        {"s11", "showCharacter",
         {{"character", "aoi"}, {"sprite", "Content/Images/aoi.png"}, {"position", "1"},
          {"transition", "false"}}},
        Say("s12", "The festival is busy."),
        Say("s13", "Lanterns everywhere."),
        {"s14", "scene", {{"title", "Night"}}},
        Say("s15", "Night falls."),
        {"s16", "choiceOption", {{"text", "Stay"}, {"target", "stay"}}},
        {"s17", "choiceOption", {{"text", "Leave"}, {"target", "leave"}}},
        LabelOf("s18", "stay"),
        Say("s19", "Then stay a while."),
        {"s20", "endStory"},
        LabelOf("s21", "leave"),
        Say("s22", "See you."),
        {"s23", "endStory"},
    };
}

std::string RuntimeIr(const std::vector<Operation>& operations) {
    Json document{{"format", "PrismatiXRuntimeIR"},
                  {"schemaRevision", 1},
                  {"documentId", "cross-release-story"},
                  {"committedRevision", 1},
                  {"operations", Json::array()}};
    int line = 0;
    for (const auto& operation : operations)
        document["operations"].push_back({{"operationId", "op-" + operation.id},
                                          {"sourceId", operation.id},
                                          {"sourceLine", ++line},
                                          {"kind", operation.kind},
                                          {"text", operation.text},
                                          {"arguments", operation.arguments}});
    return document.dump();
}

void WriteBuild(const fs::path& root, const std::vector<Operation>& operations) {
    savecompat::WriteAssets(root);
    std::ofstream stream(root / std::string(savecompat::kStoryPath),
                         std::ios::binary | std::ios::trunc);
    const std::string text = RuntimeIr(operations);
    stream.write(text.data(), static_cast<std::streamsize>(text.size()));
}

std::vector<Operation> Without(std::vector<Operation> operations,
                               const std::vector<std::string>& ids) {
    std::erase_if(operations, [&](const Operation& operation) {
        return std::ranges::find(ids, operation.id) != ids.end();
    });
    return operations;
}

struct Loaded {
    std::unique_ptr<savecompat::Headless> build;
    px::progress::SaveResume resume;
    bool restored = false;
};

// Saves at `point` on build A and loads that save on build B as the Player does.
Loaded SaveOnALoadOnB(px::test::Suite& suite, const fs::path& temp, const int point,
                      const std::vector<Operation>& b,
                      const std::function<void(const fs::path&)>& editB = {}) {
    const fs::path rootA = temp / ("a-" + std::to_string(point));
    static int build = 0;
    const fs::path rootB = temp / ("b-" + std::to_string(++build));
    WriteBuild(rootA, BuildA());
    WriteBuild(rootB, b);
    if (editB) editB(rootB);

    std::optional<px::progress::SaveSnapshot> save;
    {
        savecompat::Headless a(rootA);
        suite.Require(savecompat::AdvanceTo(a.session, point), "build A reaches the save point");
        const auto envelope = px::progress::SerializeSaveEnvelope(savecompat::Snapshot(a.session));
        suite.Require(envelope.has_value(), "build A's state is a valid save");
        save = px::progress::ParseSaveEnvelope(*envelope);
        suite.Require(save.has_value(), "the save reads back");
    }

    Loaded loaded;
    loaded.build = std::make_unique<savecompat::Headless>(rootB);
    auto& session = loaded.build->session;
    const auto program = session.PrepareRuntimeIr(std::string(savecompat::kStoryPath));
    suite.Require(program != nullptr, "build B's Story compiles");
    loaded.resume = px::progress::PlaceSaveInProgram(*program, *save);
    (void)px::progress::ForgetMissingMedia(*save, [&](const std::string_view path) {
        return loaded.build->vfs.Exists(path);
    });
    px::RuntimeSession::GameState state;
    state.runtimeProgram = program;
    state.vm = save->vm;
    state.vm.scriptPath = std::string(savecompat::kStoryPath);
    state.dialogue = save->dialogue;
    state.variables = save->variables;
    state.typedVariables = save->typedVariables;
    state.stage = save->stage;
    state.audio = save->audio;
    state.backlog = save->backlog;
    state.routes = save->routes;
    state.timelines = save->timelines;
    state.animationClips = save->animationClips;
    state.ui = save->ui;
    const auto restored = session.RestoreState(state);
    loaded.restored = static_cast<bool>(restored);
    suite.Require(loaded.restored, "build B restores the save",
                  restored.Diagnostics().empty() ? std::string{}
                      : restored.Diagnostics().front().message + " " +
                            restored.Diagnostics().front().details);
    session.Update(0, 0.0f);
    return loaded;
}

std::string Shown(const Loaded& loaded) {
    return loaded.build->session.Dialogue().State().fullText;
}

bool MetIsTrue(const Loaded& loaded) {
    const auto* value = loaded.build->session.Variables().GetValue("met");
    const bool* flag = value ? value->TryGet<bool>() : nullptr;
    return flag && *flag;
}

}  // namespace

int main() {
    px::test::TempDirectory temp("cross-release-saves");
    px::test::Suite suite("CrossReleaseSave");

    suite.Run("UnchangedLineResumesExactly", [&] {
        auto b = BuildA();
        b[6].arguments["text"] = "Shall we talk? (edited)";  // s7, the saved line
        const auto loaded = SaveOnALoadOnB(suite, temp.path, 2, b);
        suite.Expect(loaded.resume.kind == SaveResumeKind::Exact, "the saved line still exists");
        suite.Expect(loaded.build->session.VM().State() == px::vn::VMState::WaitingClick,
                     "the save waits on its line again");
        loaded.build->session.Dialogue().ShowAll();
        loaded.build->session.Advance();
        suite.Expect(Shown(loaded) == "About the festival.", "the story continues after the saved line");
    });

    suite.Run("DeletedLineResumesAtTheNearestEarlierLabel", [&] {
        // The save is on "Shall we talk?" (s7), which B deletes. "*talk"
        // stands between the last line still there and the deleted one.
        const auto loaded = SaveOnALoadOnB(suite, temp.path, 2, Without(BuildA(), {"s7"}));
        suite.Expect(loaded.resume.kind == SaveResumeKind::Label, "the save resumes at a label");
        suite.Expect(Shown(loaded) == "About the festival.",
                     "it continues from *talk, right where the deleted line was");

        // Without that label, the nearest one before the last line read.
        const auto noLabel = SaveOnALoadOnB(suite, temp.path, 2, Without(BuildA(), {"s6", "s7"}));
        suite.Expect(noLabel.resume.kind == SaveResumeKind::Label, "the save resumes at a label");
        suite.Expect(Shown(noLabel) == "Good morning.", "it replays from *morning");
    });

    suite.Run("DeletedSceneResumesAtTheNearestEarlierLabel", [&] {
        // The save is in the festival scene ("Lanterns everywhere."), which B
        // deletes with every line in it.
        const auto loaded = SaveOnALoadOnB(suite, temp.path, 5,
                                           Without(BuildA(), {"s10", "s11", "s12", "s13"}));
        suite.Expect(loaded.resume.kind == SaveResumeKind::Label, "the save resumes at a label");
        suite.Expect(Shown(loaded) == "Shall we talk?",
                     "it continues from the last label before the deleted scene");
        suite.Expect(MetIsTrue(loaded), "variables set before the save are kept");

        // A scene without labels: back to its start.
        const auto sceneStart = SaveOnALoadOnB(
            suite, temp.path, 5, Without(BuildA(), {"s3", "s6", "s10", "s11", "s12", "s13"}));
        suite.Expect(sceneStart.resume.kind == SaveResumeKind::SceneStart,
                     "the save resumes at a scene start");
        suite.Expect(Shown(sceneStart) == "Good morning.", "it replays the scene it left from");
        suite.Expect(sceneStart.build->session.VM().Chapter() == "Morning",
                     "the chapter title is that scene's");
    });

    suite.Run("RenamedLabelKeepsAPendingChoiceWorking", [&] {
        auto b = BuildA();
        b[15].arguments["target"] = "remain";        // s16 "Stay"
        b[17] = LabelOf("s18", "remain");             // *stay becomes *remain
        auto loaded = SaveOnALoadOnB(suite, temp.path, 7, b);
        suite.Expect(loaded.resume.kind == SaveResumeKind::Exact, "the choice still exists");
        suite.Require(loaded.build->session.VM().State() == px::vn::VMState::WaitingChoice,
                      "the save waits at its choice");
        loaded.build->session.SelectChoice(0);
        suite.Expect(Shown(loaded) == "Then stay a while.", "Stay leads to the renamed label");
    });

    suite.Run("RemovedImageDoesNotBlockTheSave", [&] {
        const auto loaded = SaveOnALoadOnB(suite, temp.path, 5, BuildA(), [](const fs::path& root) {
            fs::remove(root / "Content/Images/aoi.png");
        });
        suite.Expect(loaded.restored && loaded.resume.kind == SaveResumeKind::Exact,
                     "the save restores at its line");
        suite.Expect(loaded.build->session.CaptureState().stage.actors.empty(),
                     "the character whose image is gone is left out");
    });

    suite.Run("NothingReadSurvivesStartsTheStory", [&] {
        auto b = Without(BuildA(), {"s4"});
        const auto loaded = SaveOnALoadOnB(suite, temp.path, 0, b);
        suite.Expect(loaded.resume.kind == SaveResumeKind::StoryStart, "the save starts the story");
        suite.Expect(Shown(loaded) == "Nice weather.", "it shows the story's first line");
    });

    suite.Run("ReadFlagsAndBacklogSurvive", [&] {
        const auto loaded = SaveOnALoadOnB(suite, temp.path, 3, Without(BuildA(), {"s8"}));
        const auto backlog = loaded.build->session.CaptureState().backlog;
        std::string texts;
        for (const auto& entry : backlog) texts += entry.text + " | ";
        suite.Expect(std::ranges::any_of(backlog, [](const auto& entry) {
                         return entry.text == "About the festival.";
                     }),
                     "the backlog keeps a deleted line's text as read", texts);
    });

    suite.Run("OnlyAnotherGamesSaveIsRefused", [&] {
        const fs::path root = temp.path / "gate";
        WriteBuild(root, BuildA());
        savecompat::Headless a(root);
        suite.Require(savecompat::AdvanceTo(a.session, 4), "build A reaches the save point");
        const auto save = savecompat::Snapshot(a.session);  // fixture-v1 / 1, fingerprint c...c
        const auto admit = [&](const px::progress::SaveMigrationTarget& game,
                               const std::vector<px::progress::SaveMigrationDescriptor>& migrations = {},
                               const std::string& document = {}) {
            return px::progress::AdmitSave(save, game, migrations,
                                           [&](std::string_view) -> std::optional<std::string> {
                                               if (document.empty()) return std::nullopt;
                                               return document;
                                           });
        };
        const std::string other(64, 'e');
        suite.Expect(admit({"save-compatibility", other, "fixture-v1", 1}).IsOk(),
                     "a save from another build of the same version loads");
        const auto newer = admit({"save-compatibility", other, "fixture-v3", 4});
        suite.Expect(newer.IsOk() && newer.Value().contentVersion == "fixture-v1",
                     "a save of an older version without a declared migration loads as it is");
        const auto refused = admit({"another-game", other, "fixture-v1", 1});
        suite.Expect(!refused.IsOk() && !refused.Diagnostics().empty() &&
                         refused.Diagnostics().front().code == "PXSAVE6115",
                     "a save of another game is refused");
        const auto migrated = admit(
            {"save-compatibility", other, "fixture-v2", 2},
            {{"rename-met", "fixture-v1", 1, "fixture-v2", 2, "Content/Migrations/m.pxsave-migration"}},
            R"({"format":"PrismatiXSaveMigration","schemaRevision":1,"id":"rename-met",
"from":{"contentVersion":"fixture-v1","saveVersion":1},
"to":{"contentVersion":"fixture-v2","saveVersion":2},
"anchor":{"policy":"preserve"},
"operations":[{"op":"renameVariable","from":"met","to":"metAoi"}]})");
        suite.Expect(migrated.IsOk() && migrated.Value().contentVersion == "fixture-v2" &&
                         migrated.Value().typedVariables.contains("metAoi"),
                     "a declared migration from the save's version still runs");
    });

    return suite.Finish();
}
