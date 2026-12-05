#pragma once

#include "Engine/Progression/SaveSystem.h"
#include "Engine/VN/Runtime/Program.h"

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace px::progress {

// Whether a save may load into the running game, and in what form. A save
// loads unless it belongs to another game (PXSAVE6115); a save format revision
// newer than this runtime reads never gets this far (SaveSystem refuses it).
// The build that wrote it does not matter. When `game` has a different
// content/save version and the package declares a migration from the save's
// version, the migration chain runs (and its failure refuses the save: the
// author said how state must change); without one the save loads as it is.
[[nodiscard]] Result<SaveSnapshot> AdmitSave(SaveSnapshot save, const SaveMigrationTarget& game,
                                             const std::vector<SaveMigrationDescriptor>& migrations,
                                             const SaveMigrationReadText& readText);

// Where a loaded save continues in the game's current Runtime IR program.
enum class SaveResumeKind {
    // The saved line (its stable source and operation IDs) still exists.
    Exact,
    // It does not. The newest line in the save's backlog that still exists
    // marks how far the save got; it continues at the nearest authored label
    // before the saved line: the target of a choice read last, a label passed
    // right after the last line read, or else the label before that line...
    Label,
    // ...or at the start of that line's scene, when no label is nearer...
    SceneStart,
    // ...or, when no line it read still exists, at the start of the story.
    StoryStart,
    // Saved inside a subroutine whose saved line or [call] frames are gone:
    // the outermost [call] runs again, with fresh parameters and locals.
    CallStart,
    // Saved inside an option's lines and that line is gone: the nearest
    // following line of the option's lines that is still there...
    NextLine,
    // ...or the menu itself, when nothing before the saved line in the
    // option's lines changed a variable...
    Menu,
    // ...or where the option's lines go on (after the choice).
    AfterChoice,
};

struct SaveResume {
    SaveResumeKind kind = SaveResumeKind::Exact;
    // The instruction the restored VM continues at (snapshot.vm.pc).
    int pc = 0;
};

// Places a save's execution state in `program`, the Runtime IR the game
// ships now, by the save's stable line identity instead of its instruction
// index (an update moves every index after an edit).
//
// Exact: the saved anchor is found; the VM resumes there as it was, with each
// call frame placed after its [call] by the [call]'s stable identity. A frame
// whose [call] is in another script file is placed in that script as the game
// ships it now, from `scriptProgram` (VM::CompileScript); without it, or when
// that script cannot be compiled, such a frame cannot be placed. A pending choice
// resumes at the start of its block; restoring it (RuntimeSession, or
// VM::RefreshPendingChoice) asks its options again from the current program. Otherwise, or when those no longer fit, the save resumes
// at an earlier safe point (see SaveResumeKind): `snapshot` is changed to
// start running from there with no line on screen, no pending choice, timer,
// voice, call stack or extension await. Variables, read flags, the Stage,
// audio and the backlog stay as saved.
//
// Never fails: a game update cannot make a save of the same game unloadable.
using ScriptProgramLookup = std::function<std::shared_ptr<const vn::Program>(const std::string& scriptPath)>;
[[nodiscard]] SaveResume PlaceSaveInProgram(const vn::Program& program,
                                            SaveSnapshot& snapshot,
                                            const ScriptProgramLookup& scriptProgram = {});

// Forgets the Stage images and audio a save shows or plays that the game no
// longer ships (an update removed or renamed them), so the save still
// restores: a missing background or rule transition is cleared, a missing
// character or layer removed, a missing track stopped. Returns how many
// references were dropped.
std::size_t ForgetMissingMedia(SaveSnapshot& snapshot,
                               const std::function<bool(std::string_view)>& exists);

// Whether two compiled programs have the same lines in the same places (the
// same stable identities at every instruction): rollback steps recorded in
// one restore into the other. A quick-load of the save this run of the Player
// just made keeps its rollback steps only then; rollback never crosses a load
// from disk otherwise.
[[nodiscard]] bool SameProgramLines(const vn::Program& left, const vn::Program& right);

// The scene title that is current at instruction `pc`: the last [chapter]
// (Story scene) before it, or empty.
[[nodiscard]] std::string SceneTitleAt(const vn::Program& program, int pc);

}  // namespace px::progress
