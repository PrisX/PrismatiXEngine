#include "Engine/VN/Runtime/VM.h"

#include <string_view>

// What a save inside an option's lines records about them, so that a load
// after a game update removed the saved line goes on without running again
// what already ran (progress::PlaceSaveInProgram).

namespace px::vn {
namespace {

// The Story compiler's markers of an option's lines (story-choice-body.ts):
// a label `<option>/choice-body` before them and a jump `<option>/choice-body-end`
// after them, both carrying the option's identity with that suffix.
constexpr std::string_view kBodySuffix = "/choice-body";
constexpr std::string_view kBodyEndSuffix = "/choice-body-end";

bool EndsWith(const std::string_view text, const std::string_view suffix) {
    return text.size() >= suffix.size() && text.substr(text.size() - suffix.size()) == suffix;
}

bool IsBodyStart(const Command& command) {
    return command.opcode == CommandOpcode::Label && EndsWith(command.sourceId, kBodySuffix);
}

bool IsBodyEnd(const Command& command) {
    return command.opcode == CommandOpcode::Jump && EndsWith(command.sourceId, kBodyEndSuffix);
}

// Commands that may change a variable or other saved state when they run.
bool MayHaveEffects(const CommandOpcode opcode) {
    switch (opcode) {
        case CommandOpcode::None: case CommandOpcode::Var: case CommandOpcode::Call:
        case CommandOpcode::Return: case CommandOpcode::Choice: case CommandOpcode::Route:
        case CommandOpcode::TextInput: case CommandOpcode::Unlock: case CommandOpcode::AutoMode:
        case CommandOpcode::SkipControl:
            return true;
        default:
            return false;
    }
}

}  // namespace

std::optional<OptionBodyResume> OptionBodyResumeAt(const Program& program, const int anchor) {
    const auto& code = program.code;
    const int count = static_cast<int>(code.size());
    if (anchor < 0 || anchor >= count) return std::nullopt;
    // Back to the label of the option's lines the anchor is in; the lines of
    // a choice nested in them are passed over whole.
    int start = -1;
    int depth = 0;
    for (int index = anchor; index >= 0 && start < 0; --index) {
        const Command& command = code[static_cast<std::size_t>(index)];
        if (index < anchor && IsBodyEnd(command)) ++depth;
        else if (IsBodyStart(command)) {
            if (depth == 0) start = index;
            else --depth;
        }
    }
    if (start < 0) return std::nullopt;
    OptionBodyResume resume;
    const std::string& label = code[static_cast<std::size_t>(start)].sourceId;
    resume.optionSourceId = label.substr(0, label.size() - kBodySuffix.size());
    resume.effectsBefore = false;
    for (int index = start + 1; index < anchor; ++index)
        if (MayHaveEffects(code[static_cast<std::size_t>(index)].opcode)) resume.effectsBefore = true;
    // On to the jump that ends them, collecting the lines after the anchor.
    constexpr std::size_t kMaxFollowing = 64;
    depth = 0;
    for (int index = anchor + 1; index < count; ++index) {
        const Command& command = code[static_cast<std::size_t>(index)];
        if (IsBodyStart(command)) ++depth;
        else if (IsBodyEnd(command)) {
            if (depth == 0) {
                resume.after = command.Get("target");
                break;
            }
            --depth;
        }
        if (!command.sourceId.empty() && command.opcode != CommandOpcode::Label &&
            !IsBodyEnd(command) && resume.following.size() < kMaxFollowing)
            resume.following.push_back({command.sourceId, command.operationId});
    }
    return resume;
}

}  // namespace px::vn
