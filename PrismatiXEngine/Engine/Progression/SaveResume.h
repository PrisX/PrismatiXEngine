#pragma once

#include "Engine/Progression/SaveSystem.h"
#include "Engine/VN/Runtime/Program.h"

#include <functional>
#include <string>
#include <string_view>

namespace px::progress {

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
// Exact: the saved anchor is found; the VM resumes there as it was, with a
// pending choice's options and the fragment call stack checked against the
// current program. Otherwise, or when those no longer fit, the save resumes
// at an earlier safe point (see SaveResumeKind): `snapshot` is changed to
// start running from there with no line on screen, no pending choice, timer,
// voice, call stack or extension await. Variables, read flags, the Stage,
// audio and the backlog stay as saved.
//
// Never fails: a game update cannot make a save of the same game unloadable.
[[nodiscard]] SaveResume PlaceSaveInProgram(const vn::Program& program,
                                            SaveSnapshot& snapshot);

// Forgets the Stage images and audio a save shows or plays that the game no
// longer ships (an update removed or renamed them), so the save still
// restores: a missing background or rule transition is cleared, a missing
// character or layer removed, a missing track stopped. Returns how many
// references were dropped.
std::size_t ForgetMissingMedia(SaveSnapshot& snapshot,
                               const std::function<bool(std::string_view)>& exists);

// The scene title that is current at instruction `pc`: the last [chapter]
// (Story scene) before it, or empty.
[[nodiscard]] std::string SceneTitleAt(const vn::Program& program, int pc);

}  // namespace px::progress
