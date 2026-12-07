#pragma once

#include "contract/hir/check.hpp"
#include "contract/hir/value.hpp"
#include "tools/macro_template.hpp"

// clang-format off

#define HIR_OBJECT(name, chk)       (Value::Kind::object, name, chk, access::read)
#define HIR_OBJECT_WRITE(name, chk) (Value::Kind::object, name, chk, access::write)
#define HIR_CONSTANT(name)          (Value::Kind::constant, name, check::skip{}, access::read)
#define HIR_FUNCTION(name)          (Value::Kind::function, name, check::skip{}, access::read)
#define HIR_LABEL(name)             (Value::Kind::label, name, check::skip{}, access::read)
#define HIR_VALUE(name, chk)        (check::any_kind{}, name, chk, access::write)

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

#define BINOP_ARGS                                                  \
    HIR_OBJECT_WRITE(dst, is_integer), HIR_OBJECT(lhs, is_integer), \
        HIR_OBJECT(rhs, is_integer)

#define CMPOP_ARGS                                                             \
    HIR_OBJECT_WRITE(dst, is_integer), HIR_OBJECT(lhs, is_pointer_or_integer), \
        HIR_OBJECT(rhs, is_pointer_or_integer)

#define UNOP_ARGS HIR_OBJECT_WRITE(dst, is_integer), HIR_OBJECT(src, is_integer)

#define OPERATION(name, fmt, ...)  \
    struct name {                  \
        HIR_ARGS(__VA_ARGS__)      \
        HIR_REPR(fmt, __VA_ARGS__) \
    };

namespace contract::hir::ops {

// clang-format off
OPERATION(Add, "add\t {} <= {}, {}", BINOP_ARGS);
OPERATION(Sub, "sub\t {} <= {}, {}", BINOP_ARGS);
OPERATION(Mul, "mul\t {} <= {}, {}", BINOP_ARGS);
OPERATION(Div, "div\t {} <= {}, {}", BINOP_ARGS);
OPERATION(Mod, "mod\t {} <= {}, {}", BINOP_ARGS);
OPERATION(And, "and\t {} <= {}, {}", BINOP_ARGS);
OPERATION(Or ,  "or\t {} <= {}, {}", BINOP_ARGS);
OPERATION(Xor, "xor\t {} <= {}, {}", BINOP_ARGS);
OPERATION(Shl, "shl\t {} <= {}, {}", BINOP_ARGS);
OPERATION(Shr, "shr\t {} <= {}, {}", BINOP_ARGS);

OPERATION(Neg, "neg\t {} <= {}", UNOP_ARGS);
OPERATION(Not, "not\t {} <= {}", UNOP_ARGS);
OPERATION(Inv, "inv\t {} <= {}", UNOP_ARGS);

OPERATION(Eq, "eq\t {} <= {}, {}", CMPOP_ARGS);
OPERATION(Ne, "ne\t {} <= {}, {}", CMPOP_ARGS);
OPERATION(Lt, "lt\t {} <= {}, {}", CMPOP_ARGS);
OPERATION(Le, "le\t {} <= {}, {}", CMPOP_ARGS);
OPERATION(Gt, "gt\t {} <= {}, {}", CMPOP_ARGS);
OPERATION(Ge, "ge\t {} <= {}, {}", CMPOP_ARGS);

OPERATION(Const, "loadc\t {} <= {}",
    // a constant may be an integer or a string literal
    HIR_OBJECT_WRITE(dst, any),
    HIR_CONSTANT(value)
);
OPERATION(AddrOf, "addr\t {} <= {}",
    HIR_OBJECT_WRITE(dst, ptr_to(src)),
    // the address is taken both of objects and of functions; an operand that
    // reaches its object through a pointer already is the address, so it is
    // passed as it is
    HIR_VALUE(src, any)
);
OPERATION(ElemPtr, "eladdr\t {} <= {}[{}]",
    HIR_OBJECT_WRITE(dst, ptr_to_elem(arr)),
    // subscripting is defined both for arrays and for pointers
    HIR_OBJECT(arr, is_array_or_pointer),
    HIR_OBJECT(idx, is_integer)
);
OPERATION(FieldPtr, "fladdr\t {} <= {}.{}",
    // `obj` is the address of the struct: the address of a field of a struct
    // value, obtained by loading it, would point into the loaded copy
    HIR_OBJECT_WRITE(dst, is_pointer),
    HIR_OBJECT(obj, is_pointer),
    HIR_CONSTANT(idx)
);
OPERATION(Cast, "cast\t {}, {}",
    HIR_OBJECT_WRITE(dst, any),
    HIR_OBJECT(obj, any)
);
// `dst = obj`: the only operation that moves a value between places, so both of
// its operands may reach their object through a pointer
OPERATION(Assign, "assign\t {}, {}",
    HIR_OBJECT_WRITE(dst, any),
    HIR_OBJECT(obj, any)
);
OPERATION(Branch, "br\t {} ? {} : {}",
    HIR_OBJECT(cond, is_integer),
    HIR_LABEL(true_label),
    HIR_LABEL(false_label)
);
OPERATION(Label, ">>> {}:",
    HIR_LABEL(label)
);
OPERATION(Jump,  "jmp\t {}",
    HIR_LABEL(label)
);

// clang-format on

struct Call {
    // the callee is always a pointer to a function
    HIR_ARGS(HIR_OBJECT(fn, is_pointer), HIR_OBJECT_WRITE(dst, any))
    std::vector<Value> varargs;

    void check_varargs(std::string_view top, const TranslationUnit &unit);

    std::string repr() const {
        return std::format(
            "call\t {}({}) => {}", fn, join_values(varargs), dst
        );
    }
};

struct Syscall {
    // `dst` receives the value the operation returns
    HIR_ARGS(HIR_OBJECT_WRITE(dst, is_integer))

    // every argument is a 64-bit integer
    std::vector<Value> varargs;

    void check_varargs(std::string_view top, const TranslationUnit &unit);

    std::string repr() const {
        return std::format("syscall\t {} <= ({})", dst, join_values(varargs));
    }
};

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

#undef BINOP_ARGS
#undef CMPOP_ARGS
#undef UNOP_ARGS
#undef OPERATION
#undef HIR_OBJECT
#undef HIR_OBJECT_WRITE
#undef HIR_CONSTANT
#undef HIR_LABEL
#undef HIR_FUNCTION
#undef HIR_VALUE
#undef HIR_ARG_DECL
#undef HIR_ARG_DECL_IMPL
#undef HIR_ARG_CHECK
#undef HIR_ARG_CHECK_IMPL
#undef HIR_ARG_ACCESS
#undef HIR_ARG_ACCESS_IMPL
#undef HIR_ARGS

}; // namespace contract::hir::ops