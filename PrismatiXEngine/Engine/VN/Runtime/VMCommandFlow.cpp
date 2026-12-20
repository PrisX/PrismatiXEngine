#include "Engine/VN/Runtime/VM.h"

#include "Engine/Diagnostics/Diagnostic.h"
#include "Engine/VN/Expression/Expression.h"
#include "Engine/Support/Logger.h"
#include "Engine/VN/Runtime/VariableStore.h"

#include <string>
#include <utility>

// Running an extension command (its native executor or the host's handler)
// and the Story flow it asks for: ctx.session.jump/call when the command
// ends, and its result for `[command ... -> name]`.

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

VM::Step VM::Delegate(const Command& cmd) {
    // The hook may replace the running program (a host restarting the Story
    // from a command); keep the one `cmd` lives in until it returns.
    const auto running = m_program;
    // A host-run command (an extension's JavaScript handler) may say a line
    // before its first await, as ExecuteExtension's executor may.
    m_inExtensionCommand = true;
    const bool handled = m_commandHook && m_commandHook(cmd);
    m_inExtensionCommand = false;
    if (handled) return Step::Next;
    PX_LOG_WARN("VM: unhandled command '{}' (line {})", cmd.type, cmd.line);
    return Step::Next;
}

VM::Step VM::ExecuteExtension(const Command& cmd) {
    const CommandDescriptor* descriptor = nullptr;
    if (m_registry->Generation() != m_extensionGeneration) {
        m_extensionDescriptors.clear();
        m_extensionGeneration = m_registry->Generation();
    }
    if (const auto found = m_extensionDescriptors.find(m_pc); found != m_extensionDescriptors.end()) {
        descriptor = found->second;
    } else {
        descriptor = m_registry->Find(cmd.type);
        m_extensionDescriptors.emplace(m_pc, descriptor);
    }
    if (!descriptor || !descriptor->executor) return Delegate(cmd);
    const auto running = m_program;
    CommandExecutionContext context = m_executionContext;
    m_inExtensionCommand = true;  // until its first await, the handler is this command (VM::PresentScriptSay)
    const CommandExecutionResult result = descriptor->executor(context, cmd);
    m_inExtensionCommand = false;
    if (result.state == CommandExecutionState::Suspended) {
        m_state = VMState::WaitingExternal;
    } else if (result.state == CommandExecutionState::Error) {
        for (auto diagnostic : result.status.Diagnostics()) {
            ApplyDiagnosticSource(diagnostic, cmd);
            diag::Emit(std::move(diagnostic));
        }
    }
    return Step::Next;
}

}  // namespace px::vn
