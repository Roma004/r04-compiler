#pragma once

#include "contract/mir/operations.hpp"
#include "tools/macro_template.hpp"

#include <concepts>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace contract::mir {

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

    // Calls `fn(reg, role)` with every register operand of the instruction
    template <typename F> void visit_operands(F &&fn) const {
        std::visit([&fn](const auto &op) { op.visit_operands(fn); }, val);
    }

    // clang-format off
    std::variant<
        ops::Assign,
        ops::Add, ops::Sub, ops::Mul, ops::Div, ops::Mod,
        ops::And, ops::Or,  ops::Xor, ops::Shl, ops::Shr,
        ops::Neg, ops::Not, ops::Inv,
        ops::Cmp,
        ops::Label, ops::Jmp, ops::Branch,
        ops::Call, ops::Ret,
        ops::Syscall,
        ops::MemCpy, ops::MemMove, ops::MemSet
    > val;
    // clang-format on
};

// A parameter of a function
struct Param {
    // the register that holds the value, or the memory object the body
    // receives it into
    LVal value;

    uint32_t size = 0;
};

struct Function {
    std::string name;
    unsigned id = 0;

    // symbol referring to the code of the function
    SymbolAddr address{0};

    // where the body of the function expects its arguments
    std::vector<Param> params;

    // function body (set of instructions)
    std::vector<Instruction> ops;

    // size of the value the function returns
    uint32_t ret_size = 0;

    // size of the area occupied by the local objects of the function
    // according to the MIR-level analysis
    unsigned locals_size = 0;

    std::vector<Reg> collect_used_registers() const;

    std::string repr() const;
};

// A memory-resident global object
struct GlobalObject {
    // name may be nullopt for global-resident unnamed automatic objects like
    // string literals
    std::optional<std::string> name;
    unsigned id = 0;
    unsigned size;

    std::variant<std::monostate, uint64_t, std::string, std::vector<uint8_t>>
        initializer;

    // symbol referring to the storage of the object
    SymbolAddr address{0};
};

class TranslationUnit {
  public:
    std::vector<std::variant<Function, GlobalObject>> symbols;

    template <typename SymT> SymbolAddr add_symbol(SymT &&s) {
        // unnamed symbols (string literals, for example) are distinguished by
        // their id, not by their name
        auto unnamed = [](const auto &symbol) {
            if constexpr (requires { symbol.name.has_value(); })
                return !symbol.name.has_value();
            else return symbol.name.empty();
        };

        for (const auto &existing : symbols) {
            std::visit(
                [&s, &unnamed](const auto &symbol) {
                    DEBUG_ASSERT(
                        unnamed(symbol) || unnamed(s) || symbol.name != s.name
                    );
                },
                existing
            );
        }

        SymbolAddr addr{(unsigned)symbols.size()};
        s.id = (unsigned)symbols.size();
        s.address = addr;
        symbols.push_back(std::move(s));
        return addr;
    }

    template <typename SymT>
    SymT &get_symbol(SymbolAddr addr) noexcept(!DEBUG_MODE) {
        DEBUG_ASSERT(std::holds_alternative<SymT>(symbols[addr.id]));
        return std::get<SymT>(symbols[addr.id]);
    }

    template <typename SymT>
    const SymT &get_symbol(SymbolAddr addr) const noexcept(!DEBUG_MODE) {
        DEBUG_ASSERT(std::holds_alternative<SymT>(symbols[addr.id]));
        return std::get<SymT>(symbols[addr.id]);
    }
};

}; // namespace contract::mir
