#pragma once

#include "contract/lir/operations.hpp"

#include <concepts>
#include <cstdint>
#include <string>
#include <variant>
#include <vector>

namespace contract::lir {

struct Instruction {

    template <typename InsT, typename... Args>
        requires std::constructible_from<InsT, Args...>
    static Instruction make(Args &&...args) {
        return Instruction(InsT{std::forward<Args>(args)...});
    }

    template <typename InsT> constexpr bool is() const {
        return std::holds_alternative<InsT>(val);
    }

    std::string repr() const;

    // clang-format off
    std::variant<
        ops::Assign, ops::Load, ops::Store,
        ops::Add, ops::Sub, ops::Mul, ops::Div, ops::Mod,
        ops::And, ops::Or,  ops::Xor, ops::Shl, ops::Shr,
        ops::Neg, ops::Not, ops::Inv,
        ops::Cmp,
        ops::Label, ops::Jmp, ops::Branch,
        ops::Call, ops::Ret,
        ops::Syscall
    > val;
    // clang-format on
};

// A parameter of a function
struct Param {
    // the register that holds the value, or the memory object the body
    // receives it into
    std::variant<Reg, Mem> value;

    uint32_t size = 0;
};

struct Function {
    std::string name;
    unsigned id = 0;

    // where the body of the function expects its arguments
    std::vector<Param> params;

    // function body (set of instructions)
    std::vector<Instruction> ops;

    // size of the value the function returns
    uint32_t ret_size = 0;

    // size of the area occupied by the local objects of the function
    // according to the LIR-level analysis
    unsigned locals_size = 0;

    std::string repr() const;
};

// A memory-resident global object
struct GlobalObject {
    unsigned size;

    // offset of the object inside the section it belongs to
    unsigned offset = 0;

    std::variant<std::monostate, uint64_t, std::string, std::vector<uint8_t>>
        initializer;

    unsigned id = 0;
};

class TranslationUnit {
  public:
    std::vector<Function> functions;
    std::vector<GlobalObject> globals;

    unsigned add_global(GlobalObject g);
    unsigned add_function(Function f);

    Function &get_function(unsigned id) noexcept { return functions[id]; }
    const Function &get_function(unsigned id) const noexcept {
        return functions[id];
    }
    GlobalObject &get_global(unsigned id) noexcept { return globals[id]; }
    const GlobalObject &get_global(unsigned id) const noexcept {
        return globals[id];
    }
};

}; // namespace contract::lir
