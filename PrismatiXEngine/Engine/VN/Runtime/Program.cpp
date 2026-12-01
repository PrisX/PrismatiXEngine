#include "Engine/VN/Runtime/Program.h"

#include "Engine/VN/Expression/Expression.h"

#include <algorithm>

#include "Engine/Diagnostics/Diagnostic.h"
#include "Engine/VN/Commands/CommandRegistry.h"

namespace px::vn {
namespace {

void ResolveOpcodes(std::vector<Command>& code) {
    for (auto& command : code) command.opcode = CommandRegistry::BuiltinOpcode(command.type);
}

}  // namespace

Program CompileProgram(std::vector<Command> commands) {
    return CompileProgram(std::move(commands), CommandRegistry::Global());
}

Program CompileProgram(std::vector<Command> commands, const CommandRegistry& registry) {
    Program program;
    program.code = std::move(commands);
    program.branch.assign(program.code.size(), -1);
    ResolveOpcodes(program.code);
    for (const auto& command : program.code) {
        // A built-in is always described; only an extension needs a lookup.
        if (command.opcode == CommandOpcode::None && !registry.Find(command.type)) continue;
        const Status validation = registry.Validate(command);
        for (const auto& diagnostic : validation.Diagnostics())
            program.errors.push_back(diag::Describe(diagnostic) + " at statement " + std::to_string(command.line));
    }
    for (int i = 0; i < static_cast<int>(program.code.size()); ++i) {
        const auto& command = program.code[static_cast<std::size_t>(i)];
        if (command.opcode != CommandOpcode::Label) continue;
        const std::string name = command.Get("name");
        if (name.empty()) continue;
        if (program.labels.contains(name)) program.errors.push_back("duplicate label '" + name + "'");
        else program.labels[name] = i;
        const std::string alias = command.Get("alias");
        if (alias.empty() || alias == name) continue;
        if (program.labels.contains(alias))
            program.errors.push_back("duplicate label alias '" + alias + "'");
        else
            program.labels[alias] = i;
    }
    for (int i = 0; i < static_cast<int>(program.code.size()); ++i) {
        const auto& command = program.code[static_cast<std::size_t>(i)];
        if (command.opcode == CommandOpcode::Jump || command.opcode == CommandOpcode::Call) {
            const std::string target = command.Get("target");
            if (!target.empty() && target.front() == '@') {
                const int destination = program.LabelIndex(target);
                if (destination < 0) program.errors.push_back("unknown statement target '" + target + "'");
                program.branch[i] = destination;
            }
        }
    }
    return program;
}

void LinkProgram(Program& program) {
    // Programs assembled by hand (tests, tools) skip CompileProgram; their
    // branch table is then empty and every target resolves at run time.
    if (program.branch.size() != program.code.size())
        program.branch.resize(program.code.size(), -1);
    ResolveOpcodes(program.code);
    program.instructions.clear();
    program.operands.clear();
    program.expressions.clear();
    program.values.clear();
    program.instructions.reserve(program.code.size());
    // Roughly the arguments of a dialogue line: one reservation instead of
    // repeated growth on a 100k-line story.
    program.operands.reserve(program.code.size() * 4);
    for (const auto& command : program.code) {
        Instruction instruction;
        instruction.firstOperand = static_cast<std::uint32_t>(program.operands.size());
        LinkCommandOperands(command, &program, program.operands, program.expressions,
                            program.values);
        instruction.operandCount =
            static_cast<std::uint8_t>(program.operands.size() - instruction.firstOperand);
        instruction.sayLike =
            command.opcode == CommandOpcode::Say ||
            (command.opcode == CommandOpcode::Text &&
             (command.Has("value") || command.Has("text")));
        program.instructions.push_back(instruction);
    }
    program.operands.shrink_to_fit();
    const auto draws = [](const auto& self, const Expression& expression) -> bool {
        if (expression.kind == ExpressionKind::Call &&
            (expression.variable == "random" || expression.variable == "chance" ||
             expression.variable == "pick"))
            return true;
        for (const auto& child : {expression.left, expression.right})
            if (child && self(self, *child)) return true;
        for (const auto& argument : expression.arguments)
            if (argument && self(self, *argument)) return true;
        return false;
    };
    program.usesRandom = std::ranges::any_of(program.expressions, [&draws](const auto& expression) {
        return expression && draws(draws, *expression);
    });
}

}  // namespace px::vn
