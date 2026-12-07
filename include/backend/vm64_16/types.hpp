#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <variant>

namespace backend::vm64_16::lir {

// A physical register of the target machine. The ids below 16 name the
// registers the ABI fixes; higher ids are virtual registers a later pass may
// assign.
struct Reg {
    unsigned id;

    static constexpr Reg physical(unsigned id) noexcept { return {id}; }
    constexpr bool is_virtual() const noexcept { return id >= 16; }
};

// A memory location: [base + offset]. The width is determined by the opcode.
struct Mem {
    Reg base;
    int32_t offset = 0;
};

// A symbol the linker resolves. `part` selects the whole address or one of its
// halves, which the target loads with `lui` and `ori`.
struct Symbol {
    enum class Part : uint8_t { Full, Hi, Lo };
    std::string name;
    Part part = Part::Full;
};

// An immediate operand: an integer or a symbol the linker resolves.
struct Imm {
    static Imm of(int64_t value) noexcept { return Imm{{value}}; }
    static Imm of_symbol(std::string name) {
        return Imm{{Symbol{std::move(name), Symbol::Part::Full}}};
    }
    static Imm of_hi(std::string name) {
        return Imm{{Symbol{std::move(name), Symbol::Part::Hi}}};
    }
    static Imm of_lo(std::string name) {
        return Imm{{Symbol{std::move(name), Symbol::Part::Lo}}};
    }

    std::variant<int64_t, Symbol> value;
};

// A position in the instruction stream. The printer replaces a label operand
// with the distance, in bytes, from the referring instruction.
struct Label {
    std::string name;
};

}; // namespace backend::vm64_16::lir
