#include "contract/hir/operations.hpp"
#include "contract/hir/hir.hpp"

namespace contract::hir::ops {
void Call::check_varargs(std::string_view top, const TranslationUnit &unit) {
    for (std::size_t i = 0; i < varargs.size(); ++i) {
        const std::string pre =
            std::string(top) + ": vararg[" + std::to_string(i) + "] ";
        const object_type t = unit.denoted_type(varargs[i]);
        const auto &arg_type =
            unit.type_table->get(unit.denoted_type(fn).type_id).fields[i].type;
        const auto &tt = *unit.type_table;

        varargs[i].check_is(Value::Kind::object, pre);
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
        varargs[i].check_is(Value::Kind::object, pre);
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
        varargs[i].check_is(
            Value::Kind::object, std::string(top) + ": return value "
        );
}

}; // namespace contract::hir::ops