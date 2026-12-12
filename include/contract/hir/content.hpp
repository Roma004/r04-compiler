#pragma once

#include "contract/hir/operations.hpp"
#include "contract/hir/value.hpp"
#include "optimize/cfg.hpp"
#include "optimize/common.hpp"

namespace contract::hir::ops {

inline optimize::LabelId label_id(const Label &ins) { return ins.label.id; }

inline std::array<optimize::LabelId, 2> jump_to(const Jump &ins) {
    return {ins.label.id, ins.label.id};
}

inline std::array<optimize::LabelId, 2> jump_to(const Branch &ins) {
    return {ins.true_label.id, ins.false_label.id};
}

inline void set_jump(Branch &ins, optimize::LabelId label, bool cond) {
    if (cond == true) ins.true_label = Value::lbl(label);
    else ins.false_label = Value::lbl(label);
}

inline void set_jump(Jump &ins, optimize::LabelId label, bool cond) {
    ins.label = Value::lbl(label);
}

inline std::optional<optimize::FunctionId> call_of(const Call &) {
    return std::nullopt;
}

inline bool ret_of(const Return &) { return true; }

}; // namespace contract::hir::ops

namespace contract::hir {

#define HIR_INSTRUCTION_TYPES                                                 \
    ops::Add, ops::Sub, ops::Mul, ops::Div, ops::Mod, ops::And, ops::Or,      \
        ops::Xor, ops::Shl, ops::Shr, ops::Neg, ops::Not, ops::Inv, ops::Eq,  \
        ops::Ne, ops::Lt, ops::Le, ops::Gt, ops::Ge, ops::Const, ops::Assign, \
        ops::AddrOf, ops::ElemPtr, ops::FieldPtr, ops::Cast, ops::Label,      \
        ops::Jump, ops::Branch, ops::Call, ops::Return, ops::Syscall

// clang-format off
using OpVariant = std::variant<HIR_INSTRUCTION_TYPES>;
// clang-format on

struct Operation {
    OpVariant op;

    void check(std::string_view top, const TranslationUnit &unit);

    template <typename OpT> constexpr bool is() const {
        return std::holds_alternative<OpT>(op);
    }

    template <typename OpT> const OpT &get() const {
        DEBUG_ASSERT(is<OpT>());
        return std::get<OpT>(op);
    }

    std::string repr() const {
        return std::visit([](const auto &o) { return o.repr(); }, op);
    }

    OpVariant &value() noexcept { return op; }
    const OpVariant &value() const noexcept { return op; }
};

struct FunctionData {
    std::string name;
    object_type return_type;
    std::vector<Value> params;
    std::vector<Value> locals;
    std::vector<Operation> ops;
    Value function_value; // function
    Value address;        // constant
    unsigned id = 0;

    std::string repr() const {
        std::string result = '<' + name + ">:\n";
        for (std::size_t i = 0; i < ops.size(); ++i) {
            if (i) result += '\n';
            result += "  " + ops[i].repr();
        }
        return result;
    }

    constexpr optimize::FunctionId get_id() const noexcept { return id; }
    constexpr const std::string &get_name() const noexcept { return name; }
    constexpr const std::vector<Operation> &get_ops() const noexcept {
        return ops;
    }
    constexpr std::vector<Operation> &get_ops() noexcept { return ops; }
};

using CFG_Func =
    optimize::cfg::Function<FunctionData, Operation, HIR_INSTRUCTION_TYPES>;

using CFG = optimize::cfg::CFG<FunctionData, Operation, HIR_INSTRUCTION_TYPES>;

using Diff = optimize::Diff<Operation, HIR_INSTRUCTION_TYPES>;

}; // namespace contract::hir