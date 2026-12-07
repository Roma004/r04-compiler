#pragma once

#include <string_view>

#include "backend/vm64_16/types.hpp"
#include "tools/macro_template.hpp"

namespace backend::vm64_16::lir::ops {

#define LIR_FIELD(x)               LIR_FIELD_IMPL x
#define LIR_FIELD_IMPL(type, name) type name;
#define LIR_VISIT(x)               LIR_VISIT_IMPL x
#define LIR_VISIT_IMPL(type, name) fn(name);

// Every LIR operation is one class with typed fields and the spelling of the
// target instruction it lowers to one-to-one.
#define LIR_OPERATION(name, spelling, ...)                      \
    struct name {                                               \
        FOR_EACH_STMT(LIR_FIELD, __VA_ARGS__)                   \
        template <typename F> void visit_fields(F &&fn) const { \
            FOR_EACH_STMT(LIR_VISIT, __VA_ARGS__)               \
        }                                                       \
        static constexpr std::string_view mnemonic = spelling;  \
    };

#define LIR_NULLARY_OPERATION(name, spelling)                  \
    struct name {                                              \
        template <typename F> void visit_fields(F &&) const {} \
        static constexpr std::string_view mnemonic = spelling; \
    };

// clang-format off

LIR_OPERATION(Lb, "lb", (Reg, dst), (Mem, src))
LIR_OPERATION(Lh, "lh", (Reg, dst), (Mem, src))
LIR_OPERATION(Lw, "lw", (Reg, dst), (Mem, src))
LIR_OPERATION(Lbu, "lbu", (Reg, dst), (Mem, src))
LIR_OPERATION(Lhu, "lhu", (Reg, dst), (Mem, src))
LIR_OPERATION(Lwu, "lwu", (Reg, dst), (Mem, src))
LIR_OPERATION(Ld, "ld", (Reg, dst), (Mem, src))

LIR_OPERATION(Sb, "sb", (Mem, dst), (Reg, src))
LIR_OPERATION(Sh, "sh", (Mem, dst), (Reg, src))
LIR_OPERATION(Sw, "sw", (Mem, dst), (Reg, src))
LIR_OPERATION(Sd, "sd", (Mem, dst), (Reg, src))

LIR_OPERATION(Add, "add", (Reg, dst), (Reg, lhs), (Reg, rhs))
LIR_OPERATION(Sub, "sub", (Reg, dst), (Reg, lhs), (Reg, rhs))
LIR_OPERATION(Mul, "mul", (Reg, dst), (Reg, lhs), (Reg, rhs))
LIR_OPERATION(Div, "div", (Reg, dst), (Reg, lhs), (Reg, rhs))
LIR_OPERATION(Divu, "divu", (Reg, dst), (Reg, lhs), (Reg, rhs))
LIR_OPERATION(Rem, "rem", (Reg, dst), (Reg, lhs), (Reg, rhs))
LIR_OPERATION(Remu, "remu", (Reg, dst), (Reg, lhs), (Reg, rhs))
LIR_OPERATION(And, "and", (Reg, dst), (Reg, lhs), (Reg, rhs))
LIR_OPERATION(Or, "or", (Reg, dst), (Reg, lhs), (Reg, rhs))
LIR_OPERATION(Xor, "xor", (Reg, dst), (Reg, lhs), (Reg, rhs))
LIR_OPERATION(Sll, "sll", (Reg, dst), (Reg, lhs), (Reg, rhs))
LIR_OPERATION(Srl, "srl", (Reg, dst), (Reg, lhs), (Reg, rhs))
LIR_OPERATION(Sra, "sra", (Reg, dst), (Reg, lhs), (Reg, rhs))
LIR_OPERATION(Cmpeq, "cmpeq", (Reg, dst), (Reg, lhs), (Reg, rhs))
LIR_OPERATION(Cmpne, "cmpne", (Reg, dst), (Reg, lhs), (Reg, rhs))
LIR_OPERATION(Cmplts, "cmplts", (Reg, dst), (Reg, lhs), (Reg, rhs))
LIR_OPERATION(Cmpltu, "cmpltu", (Reg, dst), (Reg, lhs), (Reg, rhs))

LIR_OPERATION(Addi, "addi", (Reg, dst), (Reg, lhs), (Imm, rhs))
LIR_OPERATION(Andi, "andi", (Reg, dst), (Reg, lhs), (Imm, rhs))
LIR_OPERATION(Ori, "ori", (Reg, dst), (Reg, lhs), (Imm, rhs))
LIR_OPERATION(Xori, "xori", (Reg, dst), (Reg, lhs), (Imm, rhs))
LIR_OPERATION(Slli, "slli", (Reg, dst), (Reg, lhs), (Imm, rhs))
LIR_OPERATION(Srli, "srli", (Reg, dst), (Reg, lhs), (Imm, rhs))
LIR_OPERATION(Srai, "srai", (Reg, dst), (Reg, lhs), (Imm, rhs))
LIR_OPERATION(Cmpeqi, "cmpeqi", (Reg, dst), (Reg, lhs), (Imm, rhs))
LIR_OPERATION(Cmpnei, "cmpnei", (Reg, dst), (Reg, lhs), (Imm, rhs))
LIR_OPERATION(Cmpltsi, "cmpltsi", (Reg, dst), (Reg, lhs), (Imm, rhs))
LIR_OPERATION(Cmpltui, "cmpltui", (Reg, dst), (Reg, lhs), (Imm, rhs))

LIR_OPERATION(Mv, "mv", (Reg, dst), (Reg, src))
LIR_OPERATION(Mvi, "mvi", (Reg, dst), (Imm, src))
LIR_OPERATION(Mviu, "mviu", (Reg, dst), (Imm, src))
LIR_OPERATION(Lui, "lui", (Reg, dst), (Imm, src))
LIR_OPERATION(Jmp, "jmp", (Reg, target))
LIR_OPERATION(Br, "br", (Reg, cond), (Reg, target))
LIR_OPERATION(Jalr, "jalr", (Reg, dst), (Reg, base), (Imm, offset))
LIR_OPERATION(Syscall, "syscall", (Reg, number))
LIR_OPERATION(Syscalli, "syscalli", (Imm, number))

LIR_OPERATION(Jump, "jal", (Label, target))
LIR_OPERATION(CondJump, "bnez", (Reg, cond), (Label, target))
LIR_OPERATION(Call, "jalr", (Reg, target))
LIR_OPERATION(Label, "label", (std::string, name))

// clang-format on

LIR_NULLARY_OPERATION(Halt, "halt")
LIR_NULLARY_OPERATION(Nop, "nop")
LIR_NULLARY_OPERATION(Ret, "jalr")

#undef LIR_NULLARY_OPERATION
#undef LIR_OPERATION
#undef LIR_VISIT
#undef LIR_VISIT_IMPL
#undef LIR_FIELD
#undef LIR_FIELD_IMPL

}; // namespace backend::vm64_16::lir::ops
