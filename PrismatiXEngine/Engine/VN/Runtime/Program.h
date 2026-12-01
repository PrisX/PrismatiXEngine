#pragma once

#include "Engine/VN/Commands/Command.h"
#include "Engine/VN/Runtime/Operands.h"

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace px::vn {

class CommandRegistry;
struct Expression;

// The linked form of one instruction: where its operands are in
// Program::operands.
struct Instruction {
    std::uint32_t firstOperand = 0;
    std::uint8_t operandCount = 0;
    // A [text] with inline text is a say; bare it is a speaker header.
    bool sayLike = false;
};

struct Program {
    std::string documentId;
    std::vector<Command> code;
    std::unordered_map<std::string, int> labels;
    std::vector<int> branch;
    std::vector<std::string> errors;

    // Filled by LinkProgram, parallel to `code`. A program whose `code` is
    // changed after linking must be linked again; the VM links any program
    // it is given that is not linked.
    std::vector<Instruction> instructions;
    std::vector<Operand> operands;
    std::vector<std::shared_ptr<const Expression>> expressions;
    std::vector<Variant> values;
    // Some expression calls random() or chance(): saves keep the generator
    // from the start (set by LinkProgram).
    bool usesRandom = false;

    [[nodiscard]] int LabelIndex(const std::string& name) const {
        if (!name.empty() && name.front() == '*') {
            const auto found = labels.find(name.substr(1));
            return found == labels.end() ? -1 : found->second;
        }
        const auto found = labels.find(name);
        return found == labels.end() ? -1 : found->second;
    }
    [[nodiscard]] bool Linked() const {
        return instructions.size() == code.size();
    }
    [[nodiscard]] Operands OperandsAt(const std::size_t index) const {
        const Instruction& instruction = instructions[index];
        return Operands(code[index],
                        std::span<const Operand>(operands).subspan(instruction.firstOperand,
                                                                   instruction.operandCount),
                        {&expressions, &values});
    }
};

// Validates every command `registry` describes (built-ins and its
// extensions) and resolves each command's opcode, the labels and the
// statement branches.
[[nodiscard]] Program CompileProgram(std::vector<Command> commands);
[[nodiscard]] Program CompileProgram(std::vector<Command> commands,
                                     const CommandRegistry& registry);

// Resolves opcodes (if CompileProgram did not) and parses every instruction's
// operands once. Run it on the final program: the Runtime asset resolver
// rewrites arguments after CompileProgram.
void LinkProgram(Program& program);

}  // namespace px::vn
