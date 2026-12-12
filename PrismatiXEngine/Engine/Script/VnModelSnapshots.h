#pragma once

#include "Engine/Core/Variant.h"
#include "Engine/VN/Runtime/Backlog.h"
#include "Engine/VN/Runtime/Dialogue.h"
#include "Engine/VN/Runtime/VM.h"

#include <algorithm>
#include <cstdint>
#include <limits>

namespace px::script {

inline Variant BuildDialogueModel(const vn::Dialogue& dialogue) {
    const vn::DialogueState& state = dialogue.State();
    const auto color = [](const Color value) {
        return Variant(VariantObject{
            {"r", Variant(static_cast<std::int64_t>(value.r))},
            {"g", Variant(static_cast<std::int64_t>(value.g))},
            {"b", Variant(static_cast<std::int64_t>(value.b))},
            {"a", Variant(static_cast<std::int64_t>(value.a))}});
    };
    const double progress = state.totalChars > 0
                                ? std::clamp(
                                      static_cast<double>(state.currentChar) /
                                          state.totalChars,
                                      0.0, 1.0)
                                : 0.0;
    return Variant(VariantObject{
        {"active", Variant(!state.fullText.empty())},
        {"speaker", Variant(state.speaker)},
        {"fullText", Variant(state.fullText)},
        {"displayText", Variant(state.displayText)},
        {"voice", Variant(state.voice)},
        {"currentChar", Variant(state.currentChar)},
        {"totalChars", Variant(state.totalChars)},
        {"progress", Variant(progress)},
        {"finished", Variant(state.finished)},
        {"textColor", color(state.textColor)},
        {"outlineColor", color(state.outlineColor)},
        {"effect", Variant(state.effect)},
        {"effectProgress", Variant(state.effectProgress)}});
}

// The label a choice option goes to as its author wrote it ("school" for
// `- 學校 -> school`), from the label's alias in the program: a project
// build renames labels (pxscene.label.<hash>). Empty for an option without
// a jump or a label no author named.
inline std::string AuthoredChoiceLabel(const vn::VM& vm, const std::string& target) {
    if (target.empty()) return {};
    const auto& program = vm.CurrentProgram();
    int index = program.LabelIndex(target);
    if (index < 0 && target.front() == '@') index = program.LabelIndex(target.substr(1));
    if (index < 0 && target.front() != '@') index = program.LabelIndex("@" + target);
    std::string name;
    if (index >= 0 && static_cast<std::size_t>(index) < program.code.size()) {
        name = program.code[static_cast<std::size_t>(index)].Get("alias");
        if (name.empty()) name = program.code[static_cast<std::size_t>(index)].Get("name");
    }
    if (name.empty()) name = target;
    if (const auto space = name.find_first_of(" \t"); space != std::string::npos) name.erase(space);
    if (const auto colon = name.rfind(':'); colon != std::string::npos) name.erase(0, colon + 1);
    while (!name.empty() && (name.front() == '@' || name.front() == '*')) name.erase(0, 1);
    return name.starts_with("pxscene.") || name.starts_with("pxchoice.") ? std::string{} : name;
}

inline Variant BuildChoiceModels(const vn::VM& vm) {
    VariantArray values;
    const auto& choices = vm.Choices();
    values.reserve(choices.size());
    // A timed choice's countdown, the same on every option of it.
    const auto& timer = vm.ChoiceTimer();
    const bool timed = timer.has_value() && vm.ChoiceTimeoutsEnabled();
    for (std::size_t index = 0; index < choices.size(); ++index) {
        const auto& choice = choices[index];
        values.emplace_back(VariantObject{
            {"index", Variant(static_cast<std::int64_t>(index))},
            {"text", Variant(choice.text)},
            {"target", Variant(choice.target)},
            {"label", Variant(AuthoredChoiceLabel(vm, choice.target))},
            {"sourceId", Variant(choice.sourceId)},
            {"operationId", Variant(choice.operationId)},
            {"disabled", Variant(choice.disabled)},
            {"reason", Variant(choice.reason)},
            {"timed", Variant(timed)},
            {"timeLeftMs", Variant(static_cast<std::int64_t>(timed ? timer->remainingMs : 0))},
            {"timeTotalMs", Variant(static_cast<std::int64_t>(timed ? timer->totalMs : 0))}});
    }
    return Variant(std::move(values));
}

inline Variant BuildBacklogModels(const vn::Backlog& backlog) {
    VariantArray values;
    const auto& entries = backlog.Entries();
    values.reserve(entries.size());
    for (const auto& entry : entries) {
        values.emplace_back(VariantObject{
            {"sequence", Variant(static_cast<std::int64_t>(
                 std::min<std::uint64_t>(
                     entry.sequence, static_cast<std::uint64_t>(
                                         (std::numeric_limits<std::int64_t>::max)()))))},
            {"speaker", Variant(entry.speaker)},
            {"text", Variant(entry.text)},
            {"voice", Variant(entry.voice)},
            {"isChoice", Variant(entry.isChoice)},
            {"sourceId", Variant(entry.sourceId)},
            {"operationId", Variant(entry.operationId)}});
    }
    return Variant(std::move(values));
}

}  // namespace px::script
