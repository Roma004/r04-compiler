#include "contract/hir/operations.hpp"
#include "contract/hir/hir.hpp"

namespace contract::hir::ops {

namespace {

bool is_readable(Value v) {
    return v.kind == Value::Kind::obj || v.kind == Value::Kind::cst
        || v.kind == Value::Kind::tmp || v.kind == Value::Kind::global
        || v.kind == Value::Kind::func;
}

void check_readable(
    Value v, const TranslationUnit &unit, std::string_view pre
) {
    (void)unit;
    DEBUG_ASSERT_FORMAT(
        is_readable(v), "{} value `{}` is not readable", pre, v
    );
}

} // namespace

void Call::check_varargs(std::string_view top, const TranslationUnit &unit) {
    const object_type fn_type = unit.denoted_type(fn);
    const type_info &signature = unit.type_table->get(fn_type.type_id);

    DEBUG_ASSERT_FORMAT(
        fn_type.is_pointer(*unit.type_table)
            && fn_type.pointee_type(*unit.type_table)
                   .is_function(*unit.type_table),
        "{}: callee is not a pointer to a function",
        top
    );
    DEBUG_ASSERT_FORMAT(
        varargs.size() == signature.fields.size(),
        "{}: function expects {} argument(s), got {}",
        top,
        signature.fields.size(),
        varargs.size()
    );

    for (std::size_t i = 0; i < varargs.size(); ++i) {
        const std::string pre =
            std::string(top) + ": vararg[" + std::to_string(i) + "] ";
        check_readable(varargs[i], unit, pre);

        const object_type t = unit.denoted_type(varargs[i]);
        const auto &arg_type = signature.fields[i].type;
        const auto &tt = *unit.type_table;

        DEBUG_ASSERT_FORMAT(
            check::types_equal(t, arg_type),
            "{} type `{}` can not be passed to argument {} of function `{}`",
            pre,
            t.repr(tt),
            i,
            arg_type.repr(tt)
        );
    }
}

void Syscall::check_varargs(std::string_view top, const TranslationUnit &unit) {
    const object_type uint64_type{
        .type_id = unit.type_table->get_id("uint64_t")
    };
    for (std::size_t i = 0; i < varargs.size(); ++i) {
        const std::string pre =
            std::string(top) + ": vararg[" + std::to_string(i) + "] ";
        check_readable(varargs[i], unit, pre);
        DEBUG_ASSERT_FORMAT(
            check::types_equal(unit.denoted_type(varargs[i]), uint64_type),
            "{} type `{}` is not `uint64_t`",
            pre,
            unit.denoted_type(varargs[i]).repr(*unit.type_table)
        );
    }
}

void Return::check_varargs(std::string_view top, const TranslationUnit &unit) {
    if (varargs.size() > 1)
        throw std::logic_error(
            std::string(top) + ": return takes 0 or 1 argument"
        );
    for (std::size_t i = 0; i < varargs.size(); ++i)
        check_readable(varargs[i], unit, std::string(top) + ": return value ");
}

void Phi::check_varargs(std::string_view top, const TranslationUnit &unit) {
    for (std::size_t i = 0; i < varargs.size(); ++i) {
        const std::string pre =
            std::string(top) + ": vararg[" + std::to_string(i) + "] ";
        check_readable(varargs[i], unit, pre);
    }
}

}; // namespace contract::hir::ops