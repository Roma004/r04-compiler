#pragma once

#include "contract/hir/check.hpp"
#include "contract/hir/value.hpp"
#include "tools/macro_template.hpp"

// clang-format off

#define HIR_READ(name, chk)  (check::read_value{}, name, chk, access::read)
#define HIR_WRITE(name, chk) (check::write_value{}, name, chk, access::write)
#define HIR_OBJ(name)        (Value::Kind::obj, name, check::skip{}, access::no)
#define HIR_CONST(name)      (Value::Kind::cst, name, check::skip{}, access::no)
#define HIR_FUNC(name)       (Value::Kind::func, name, check::skip{}, access::no)
#define HIR_LABEL(name)      (Value::Kind::label, name, check::skip{}, access::no)

// clang-format on

#define HIR_ARG_DECL(x)                    HIR_ARG_DECL_IMPL x
#define HIR_ARG_DECL_IMPL(kind, name, ...) name

#define HIR_VALUE_NAME(x)                    HIR_VALUE_NAME_IMPL x
#define HIR_VALUE_NAME_IMPL(kind, name, ...) name

#define HIR_ARG_CHECK(x) HIR_ARG_CHECK_IMPL x
#define HIR_ARG_CHECK_IMPL(kind, name, chk, ...) \
    check::ArgCheck { name, kind, chk, #name }

#define HIR_ARG_ACCESS(x)                         HIR_ARG_ACCESS_IMPL x
#define HIR_ARG_ACCESS_IMPL(kind, name, chk, acc) visitor(name, acc)

#define HIR_ARGS(...)                                                    \
    Value FOR_EACH_CALL(HIR_ARG_DECL, __VA_ARGS__);                      \
    void check_args(std::string_view top, const TranslationUnit &unit) { \
        check::check_all(                                                \
            {FOR_EACH_CALL(HIR_ARG_CHECK, __VA_ARGS__)}, unit, top       \
        );                                                               \
    }                                                                    \
    /* visits the operands together with the access status of each */    \
    template <typename Visitor> void for_each_arg(Visitor &&visitor) {   \
        (void)(FOR_EACH_CALL(HIR_ARG_ACCESS, __VA_ARGS__));              \
    }

#define HIR_REPR(fmt, ...)                                                   \
    std::string repr() const {                                               \
        return std::format(fmt, FOR_EACH_CALL(HIR_VALUE_NAME, __VA_ARGS__)); \
    }

#define PRED_OPERAND(x) PRED_OPERAND_IMPL(x)
#define PRED_OPERAND_IMPL(name) \
    case Pred::name: return std::string(#name)

#define PREDICATE_REPR(...)                                                  \
    enum class Pred : uint8_t { __VA_ARGS__ };                               \
    std::string repr_pred(Pred p) const {                                    \
        switch (p) {                                                         \
            FOR_EACH_STMT(PRED_OPERAND, __VA_ARGS__) default : return "???"; \
        }                                                                    \
    }

#define PREDICATE_OPERATION(name, fmt, args, preds)         \
    struct name {                                           \
        PREDICATE_REPR(UNWRAP(preds))                       \
        Pred pr;                                            \
        HIR_ARGS(UNWRAP(args))                              \
        std::string repr() const {                          \
            return std::format(                             \
                fmt,                                        \
                repr_pred(pr),                              \
                FOR_EACH_CALL(HIR_VALUE_NAME, UNWRAP(args)) \
            );                                              \
        }                                                   \
    };

#define VARARGS_OPERATION(name, fmt, ...)                                      \
    struct name {                                                              \
        HIR_ARGS(__VA_ARGS__)                                                  \
        std::vector<Value> varargs;                                            \
        void check_varargs(std::string_view top, const TranslationUnit &unit); \
        std::string repr() const {                                             \
            return std::format(                                                \
                fmt,                                                           \
                FOR_EACH_CALL(HIR_VALUE_NAME, __VA_ARGS__),                    \
                join_values(varargs)                                           \
            );                                                                 \
        }                                                                      \
    };

#define OPERATION(name, fmt, ...)  \
    struct name {                  \
        HIR_ARGS(__VA_ARGS__)      \
        HIR_REPR(fmt, __VA_ARGS__) \
    };

// clang-format off

namespace contract::hir::ops {

// Materialize of Real Objects

OPERATION(Object, "object\t {}", HIR_OBJ(obj));
OPERATION(Const, "const\t {}", HIR_CONST(cst));

// Memory-manage prototypes

OPERATION(PtrTo, "ptrto\t {} <= {}",
    HIR_WRITE(dst, ptr_to(src)),
    HIR_READ(src, any)
);
OPERATION(PtrToEl, "ptrtoel\t {} <= {}[{}]",
    HIR_WRITE(dst, ptr_to_elem(arr)),
    HIR_READ(arr, is_array_or_pointer),
    HIR_READ(idx, is_integer)
);
OPERATION(PtrToFl, "ptrtofl\t {} <= {}.{}",
    HIR_WRITE(dst, is_pointer),
    HIR_READ(obj, is_pointer),
    HIR_CONST(idx)
);
OPERATION(Load, "load\t {} <= {}",
    HIR_WRITE(dst, any),
    HIR_READ(addr, is_pointer)
);
OPERATION(Store, "store\t {} => {}",
    HIR_READ(src, any),
    HIR_READ(addr, is_pointer)
);

// Value conversion

OPERATION(Cast,
    "cast\t {}, {}",
    HIR_WRITE(dst, any),
    HIR_READ(obj, any)
);
OPERATION(Assign,
    "assign\t {} <= {}",
    HIR_WRITE(dst, same(src)),
    HIR_READ(src, any)
);
PREDICATE_OPERATION(
    Binary,
    "alu.{}\t {} <= {}, {}",
    (HIR_WRITE(dst, is_integer),
     HIR_READ(lhs, is_integer),
     HIR_READ(rhs, is_integer)),
    (Add, Sub, Mul, Div, Mod, And, Or, Xor, Shl, Shr)
);
PREDICATE_OPERATION(
    Unary,
    "alu.{}\t {} <= {}",
    (HIR_WRITE(dst, is_integer), HIR_READ(src, is_integer)),
    (Neg, Not, Inv)
);
PREDICATE_OPERATION(
    Compare,
    "cmp.{}\t {} <= {}, {}",
    (HIR_WRITE(dst, is_integer),
     HIR_READ(lhs, is_pointer_or_integer),
     HIR_READ(rhs, is_pointer_or_integer)),
    (Eq, Ne, Lt, Le, Gt, Ge)
);
VARARGS_OPERATION(Phi,
    "{} <= phi({})", 
    HIR_WRITE(dst, any)
);
VARARGS_OPERATION(Syscall,
    "{} <= syscall({})", 
    HIR_WRITE(dst, is_integer)
);

// Control-flow adjusting

OPERATION(Branch,
    "br\t {} ? {} : {}",
    HIR_READ(cond, is_integer),
    HIR_LABEL(true_label),
    HIR_LABEL(false_label)
);
OPERATION(Label,
    "{}:",
    HIR_LABEL(label)
);
OPERATION(Jump,
    "jmp\t {}",
    HIR_LABEL(label)
);
VARARGS_OPERATION(Call,
    "call\t {} <= {}({})",
    HIR_WRITE(dst, any),
    HIR_READ(fn, is_function_pointer)
);

// clang-format on

struct Return {
    std::vector<Value> varargs;

    template <typename Visitor> void for_each_arg(Visitor &&visitor) {
        (void)visitor;
    }

    void check_args(std::string_view top, const TranslationUnit &unit) {
        (void)top;
        (void)unit;
    }

    void check_varargs(std::string_view top, const TranslationUnit &unit);

    std::string repr() const {
        if (varargs.empty()) return "ret";
        return std::format("ret\t {}", join_values(varargs));
    }
};

#define HIR_INSTRUCTION_TYPES                                                \
    ops::Binary, ops::Unary, ops::Compare, ops::Object, ops::Const,          \
        ops::PtrTo, ops::PtrToEl, ops::PtrToFl, ops::Cast, ops::Assign,      \
        ops::Load, ops::Store, ops::Phi, ops::Label, ops::Jump, ops::Branch, \
        ops::Call, ops::Return, ops::Syscall

#undef HIR_READ
#undef HIR_WRITE
#undef HIR_OBJ
#undef HIR_CONST
#undef HIR_FUNC
#undef HIR_LABEL
#undef HIR_ARG_DECL
#undef HIR_ARG_DECL_IMPL
#undef HIR_VALUE_NAME
#undef HIR_VALUE_NAME_IMPL
#undef HIR_ARG_CHECK
#undef HIR_ARG_CHECK_IMPL
#undef HIR_ARG_ACCESS
#undef HIR_ARG_ACCESS_IMPL
#undef HIR_ARGS
#undef HIR_REPR
#undef PRED_OPERAND
#undef PRED_OPERAND_IMPL
#undef PREDICATE_REPR
#undef PREDICATE_OPERATION
#undef VARARGS_OPERATION
#undef OPERATION

}; // namespace contract::hir::ops