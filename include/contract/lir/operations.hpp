#pragma once

#include <cstdint>
#include <optional>
#include <variant>
#include <vector>

namespace contract::lir {

// Reference to any virtual register.
// SP, BP, DATA, BSS and TEXT are identifiers of the special registers.
struct Reg {
    enum { SP, BP, DATA, BSS, TEXT, VIRTUAL0 };
    unsigned id;

    // identifiers of the special registers occupy the range below this one,
    // so virtual registers are allocated after them
    static constexpr Reg virt(unsigned id = 0) noexcept {
        return {Reg::VIRTUAL0 + id};
    }

    // register storing stack top
    static constexpr Reg sp() { return {SP}; }

    // register storing base of current stack frame
    static constexpr Reg bp() { return {BP}; }

    // virtual register, storing base address of data section
    static constexpr Reg data() { return {DATA}; }

    // virtual register, storing base address of bss section
    static constexpr Reg bss() { return {BSS}; }

    // virtual register, storing base address of text section
    static constexpr Reg text() { return {TEXT}; }
};

// A reference to the code of a function. The lir treats it as a constant, and
// the backend resolves it into the address of the function.
struct FunctionAddr {
    unsigned id;
};

// Immediate value: a literal or the address of a function.
struct Imm {
    // a value the lir computes with
    static Imm of(int64_t value) noexcept { return Imm{{value}}; }

    // the address of the code of the function with the given id
    static Imm of_function(unsigned id) noexcept {
        return Imm{{FunctionAddr{id}}};
    }

    std::variant<int64_t, FunctionAddr> value;
};

// A location in memory relative to a base address in register.
// a zero-sized Mem are thus could not be derefernced
struct Mem {
    Reg base_ptr;
    int32_t offset;
    uint32_t size = 0;
};

using rval = std::variant<Reg, Imm>;
using lval = Reg;

using AnyPlace = std::variant<Reg, Imm, Mem>;

// Size of a machine word, in bytes.
constexpr uint32_t word_size = 8;

}; // namespace contract::lir

namespace contract::lir::ops {

// clang-format off

struct Assign { Reg dst; rval src; };
struct Load { Reg dst; Mem src; };
struct Store { Mem dst; Reg src; };

struct Add { Reg dst; Reg lhs; rval rhs; };
struct Sub { Reg dst; Reg lhs; rval rhs; };
struct Mul { Reg dst; Reg lhs; rval rhs; };
struct Div { Reg dst; Reg lhs; rval rhs; };
struct Mod { Reg dst; Reg lhs; rval rhs; };
struct And { Reg dst; Reg lhs; rval rhs; };
struct Or  { Reg dst; Reg lhs; rval rhs; };
struct Xor { Reg dst; Reg lhs; rval rhs; };
struct Shl { Reg dst; Reg lhs; rval rhs; };
struct Shr { Reg dst; Reg lhs; rval rhs; };

struct Neg { Reg dst; Reg src; };
struct Not { Reg dst; Reg src; };
struct Inv { Reg dst; Reg src; };

struct Cmp {
    enum class Pred : uint8_t { eq, ne, lt, le, gt, ge };
    Pred pred;
    Reg dst;
    Reg lhs;
    rval rhs;
};

struct Label  { unsigned id; };
struct Jmp    { unsigned label; };
struct Branch { rval cond; unsigned label; };

// result <- callee(args...).
struct Call {
    rval                     callee;
    std::vector<AnyPlace>    args;
    std::optional<AnyPlace>  result;
};

struct Syscall {
    Reg               dst;
    std::vector<Reg> args;
};

struct Ret { std::optional<AnyPlace> value; };

// clang-format on

}; // namespace contract::lir::ops
