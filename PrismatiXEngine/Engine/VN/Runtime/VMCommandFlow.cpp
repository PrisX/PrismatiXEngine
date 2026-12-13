#include "Engine/VN/Runtime/VM.h"

#include "Engine/Diagnostics/Diagnostic.h"
#include "Engine/VN/Expression/Expression.h"
#include "Engine/VN/Runtime/VariableStore.h"

#include <string>
#include <utility>

// Story flow an extension command asks for: ctx.session.jump/call when the
// command ends, and its result for `[command ... -> name]`.

namespace px::vn {

bool VM::HasStoryLabel(const std::string_view label) const {
    if (label.empty()) return false;
    const std::string target = label.front() == '@' ? std::string(label) : '@' + std::string(label);
    if (m_program->LabelIndex(target) >= 0 || m_program->LabelIndex(std::string(label)) >= 0)
        return true;
    // Another file's label: checked when the Story goes there.
    return label.find('#') != std::string_view::npos;
}

bool VM::ApplyCommandRedirect(const CommandRedirect& redirect, const int returnPc) {
    std::string target = redirect.label;
    if (!target.empty() && target.front() != '@' && target.find('#') == std::string::npos &&
        m_program->LabelIndex(target) < 0)
        target.insert(target.begin(), '@');
    if (redirect.call) {
        if (m_callStack.size() >= kMaxCallDepth) {
            diag::Emit({.severity = diag::Severity::Error, .code = "PXVM7604",
                        .category = "VN.Runtime",
                        .message = "Subroutine calls nest more than " +
                                   std::to_string(kMaxCallDepth) + " deep",
                        .details = "ctx.session.call from [" + redirect.command + "]"});
            return false;
        }
        m_callStack.push_back(CallFrame{m_scriptPath, returnPc, {}, {}, {},
                                        redirect.sourceId, redirect.operationId});
        m_vars.PushLocals({});
    }
    const int previousPc = m_pc;
    m_pc = returnPc;
    if (JumpToTarget(target)) return true;
    m_pc = previousPc;
    if (redirect.call) {
        m_callStack.pop_back();
        m_vars.PopLocals();
    }
    diag::Emit({.severity = diag::Severity::Error, .code = "PXVM7606",
                .category = "VN.Runtime",
                .message = "[" + redirect.command + "] asked to " +
                           (redirect.call ? "call " : "jump to ") + redirect.label +
                           ", which the Story does not have",
                .details = "The Story goes on after the command."});
    return false;
}

Status VM::RedirectFromCommand(const Command& command, const bool call, std::string label) {
    CommandRedirect redirect{.call = call, .label = std::move(label), .command = command.type,
                             .sourceId = command.sourceId, .operationId = command.operationId};
    if (m_state == VMState::WaitingExternal) {
        // The command held the Story: the pc is already past it.
        if (!ApplyCommandRedirect(redirect, m_pc))
            return Status::Fail(diag::Diagnostic{
                .severity = diag::Severity::Error, .code = "PXVM7606",
                .category = "VN.Runtime", .message = "unknown label " + redirect.label});
        return Status::Ok();
    }
    m_commandRedirect = std::move(redirect);
    return Status::Ok();
}

Status VM::AssignCommandResult(const Command& command, const Variant& value) {
    const std::string name = command.Get("$result");
    if (name.empty()) return Status::Ok();
    VariantObject assignment{{"name", Variant(name)}, {"value", value.Clone()},
                             {"scope", Variant(command.Get("$resultScope"))}};
    if (const std::string type = command.Get("$resultType"); !type.empty()) {
        // Checked like [set]: the variable keeps its type.
        assignment.erase("value");
        assignment["expression"] = ExpressionToValue(Expression::Literal(value.Clone()));
        assignment["type"] = Variant(type);
    }
    Assign(assignment, command);
    return Status::Ok();
}

}  // namespace px::vn
