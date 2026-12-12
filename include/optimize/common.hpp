#pragma once

#include <array>
#include <concepts>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "tools/macro_template.hpp"

namespace optimize {

/**
 * template implementation of ControlFlowGraph.
 *
 * Expects 3 types of objects:
 *   FuncT       (function) a container for operations
 *   OpT         (operation) a variant of any instructions
 *   InsT        (instruction) concrete instruction
 *
 * Function is any type defines:
 *   get_id()    return unique integer identifier of function
 *   get_name()  return human-redable name of function
 *   get_ops()   return vector of OpT
 *
 * Operation is any type defines:
 *   repr()      human-readable representation of instruction
 *
 * Instruction is any type for which defined overload of:
 *   label_id<InsT>()  returns the id of label (defined only for labels)
 *   jump_to<InsT>()   returns struct containes true and false label ids
 *                     (defined only for jump instructions)
 *   call_of<InsT>()   returns function id to call (defined only for calls).
 *                     returns nullopt, if function id is not known
 *   ret_of<InsT>()    returns whether the instruction returns from function
 *                     (defined only for return instructions)
 */

using LabelId = unsigned;
using FunctionId = unsigned;

template <typename InsT> LabelId label_id(const InsT &ins) = delete;

template <typename InsT>
std::array<LabelId, 2> jump_to(const InsT &ins) = delete;

template <typename InsT>
std::optional<FunctionId> call_of(const InsT &ins) = delete;

template <typename InsT> bool ret_of(const InsT &ins) = delete;

template <typename InsT>
void set_jump(InsT &ins, LabelId label, bool cond) = delete;

template <typename InsT>
constexpr static bool is_label_v = requires(const InsT &ins) {
    { label_id(ins) } -> std::same_as<LabelId>;
};

template <typename InsT>
constexpr static bool is_jump_v = requires(const InsT &ins) {
    { jump_to(ins) } -> std::same_as<std::array<LabelId, 2>>;
};

template <typename InsT>
constexpr static bool is_call_v = requires(const InsT &ins) {
    { call_of(ins) } -> std::same_as<std::optional<FunctionId>>;
};

template <typename InsT>
constexpr static bool is_ret_v = requires(const InsT &ins) {
    { ret_of(ins) } -> std::same_as<bool>;
};

template <typename InsT>
constexpr static bool may_set_label = requires(const InsT &ins) {
    { set_jump(ins, 0, true) } -> std::same_as<void>;
};

template <typename InsT> constexpr inline unsigned ticks_delay = 0;

template <typename InsT>
concept InstructionType = requires {
    { ticks_delay<InsT> } -> std::convertible_to<unsigned>;
};

template <typename OpT, typename... InsT>
concept OperationType = requires(const OpT &op) {
    { op.repr() } -> std::convertible_to<std::string>;
    { op.value() } -> std::same_as<const std::variant<InsT...> &>;
    (InstructionType<InsT> && ...);
};

template <typename T, typename OpT, typename... InsT>
concept FuncionType = requires(T &fn, const T &cfn) {
    requires OperationType<OpT, InsT...>;
    { cfn.get_id() } -> std::convertible_to<FunctionId>;
    { cfn.get_name() } -> std::convertible_to<std::string>;
    { cfn.get_ops() } -> std::same_as<const std::vector<OpT> &>;
    { fn.get_ops() } -> std::same_as<std::vector<OpT> &>;
};

template <typename OpT, typename... InsT>
    requires OperationType<OpT, InsT...>
LabelId label_id(const OpT &op) {
    return std::visit(
        [](const auto &i) -> LabelId {
            if constexpr (is_label_v<TYPEOF(i)>) {
                return label_id(i);
            } else DEBUG_ASSERT(is_label_v<TYPEOF(i)>);
        },
        op.value()
    );
}

template <typename OpT, typename... InsT>
    requires OperationType<OpT, InsT...>
std::array<LabelId, 2> jump_to(const OpT &op) {
    return std::visit(
        [](const auto &i) -> std::array<LabelId, 2> {
            if constexpr (is_jump_v<TYPEOF(i)>) {
                return jump_to(i);
            } else DEBUG_ASSERT(is_jump_v<TYPEOF(i)>);
        },
        op.value()
    );
}

template <typename OpT, typename... InsT>
    requires OperationType<OpT, InsT...>
FunctionId call_of(const OpT &op) {
    return std::visit(
        [](const auto &i) -> FunctionId {
            if constexpr (is_call_v<TYPEOF(i)>) {
                return call_of(i);
            } else DEBUG_ASSERT(is_call_v<TYPEOF(i)>);
        },
        op.value()
    );
}

template <typename OpT, typename... InsT>
    requires OperationType<OpT, InsT...>
bool ret_of(const OpT &op) {
    return std::visit(
        [](const auto &i) -> bool {
            if constexpr (is_ret_v<TYPEOF(i)>) {
                return ret_of(i);
            } else DEBUG_ASSERT(is_ret_v<TYPEOF(i)>);
        },
        op.value()
    );
}

template <typename OpT, typename... InsT>
    requires OperationType<OpT, InsT...>
void set_jump(OpT &op, LabelId label, bool cond) {
    std::visit(
        [label, cond](auto &i) {
            using T = TYPEOF(i);
            if constexpr (is_jump_v<T>) { set_jump(i, label, cond); }
        },
        op.value()
    );
}

template <typename OpT, typename... InsT>
    requires OperationType<OpT, InsT...>
constexpr bool is_jump(const OpT &op) {
    return std::visit(
        [](const auto &i) constexpr { return is_jump_v<TYPEOF(i)>; }, op.value()
    );
}

template <typename OpT, typename... InsT>
    requires OperationType<OpT, InsT...>
constexpr bool is_label(const OpT &op) {
    return std::visit(
        [](const auto &i) constexpr { return is_label_v<TYPEOF(i)>; },
        op.value()
    );
}

template <typename OpT, typename... InsT>
    requires OperationType<OpT, InsT...>
constexpr bool is_call(const OpT &op) {
    return std::visit(
        [](const auto &i) constexpr { return is_call_v<TYPEOF(i)>; }, op.value()
    );
}

template <typename OpT, typename... InsT>
    requires OperationType<OpT, InsT...>
constexpr bool is_ret(const OpT &op) {
    return std::visit(
        [](const auto &i) constexpr { return is_ret_v<TYPEOF(i)>; }, op.value()
    );
}

template <typename OpT, typename... InsT>
    requires OperationType<OpT, InsT...>
bool is_uncond_jump(const OpT &op) {
    if (is_jump<OpT, InsT...>(op)) {
        auto targets = jump_to<OpT, InsT...>(op);
        return targets[0] == targets[1];
    }
    return false;
}

}; // namespace optimize