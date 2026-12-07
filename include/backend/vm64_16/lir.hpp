#pragma once

#include <cstdint>
#include <ostream>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "backend/vm64_16/operations.hpp"

namespace backend::vm64_16::lir {

// clang-format off
using Operation = std::variant<
    ops::Lb, ops::Lh, ops::Lw, ops::Lbu, ops::Lhu, ops::Lwu, ops::Ld,
    ops::Sb, ops::Sh, ops::Sw, ops::Sd,
    ops::Add, ops::Sub, ops::Mul, ops::Div, ops::Divu, ops::Rem, ops::Remu,
    ops::And, ops::Or, ops::Xor, ops::Sll, ops::Srl, ops::Sra,
    ops::Addi, ops::Andi, ops::Ori, ops::Xori, ops::Slli, ops::Srli, ops::Srai,
    ops::Cmpeq, ops::Cmpne, ops::Cmplts, ops::Cmpltu,
    ops::Cmpeqi, ops::Cmpnei, ops::Cmpltsi, ops::Cmpltui,
    ops::Mv, ops::Mvi, ops::Mviu, ops::Lui,
    ops::Jmp, ops::Br, ops::Jalr,
    ops::Syscall,
    ops::Syscalli,
    ops::Halt,
    ops::Nop,
    ops::Jump,
    ops::CondJump,
    ops::Call,
    ops::Ret,
    ops::Label>;
// clang-format on

struct Instruction {
    Operation val;
    // Source-level operation this instruction was lowered from, for the
    // comments of the generated file.
    std::string note;

    template <typename Op>
    static Instruction make(Op op, std::string note = {}) {
        return Instruction{std::move(op), std::move(note)};
    }

    std::string repr() const;
};

// A global object of the target image.
struct GlobalObject {
    std::string name;
    unsigned size = 0;

    std::variant<std::monostate, uint64_t, std::string, std::vector<uint8_t>>
        initializer;
};

// A function of the target image. The ABI lowering is already complete: the
// instruction stream includes the prologue and the epilogue.
struct Function {
    std::string name;
    std::vector<Instruction> ops;
    unsigned frame_size = 0;
    unsigned locals_size = 0;

    std::string repr() const;
};

struct TranslationUnit {
    std::vector<Function> functions;
    std::vector<GlobalObject> globals;
};

// Resolves label operands into byte distances and writes the instruction
// stream in the syntax of the vm64_16 runtime.
void write_function(std::ostream &out, const Function &function);

std::string repr(const Instruction &instruction);
std::string repr(const Function &function);

}; // namespace backend::vm64_16::lir
