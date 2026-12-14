#include "contract/hir/hir.hpp"

namespace contract::hir {

void Operation::check(std::string_view top, const TranslationUnit &unit) {
    std::visit(
        [&](auto &o) {
            o.check_args(top, unit);
            if constexpr (requires { o.check_varargs(top, unit); })
                o.check_varargs(top, unit);
        },
        op
    );
}

} // namespace contract::hir

namespace contract::hir::check {

bool types_equal(const object_type &a, const object_type &b) {
    if (a.type_id != b.type_id) return false;
    if (a.mods.size() != b.mods.size()) return false;
    for (size_t i = 0; i < a.mods.size(); ++i) {
        if (a.mods[i].kind != b.mods[i].kind) return false;
    }
    return true;
}

void check_type(
    any chk,
    Value v,
    const TranslationUnit &unit,
    std::string_view top,
    std::string_view name
) {
    std::visit(
        [&](const auto &c) {
            using T = std::decay_t<decltype(c)>;
            if constexpr (std::is_same_v<T, skip>) {
                return;
            } else {
                const object_type t = unit.denoted_type(v);
                const auto &tt = *unit.type_table;
                const std::string pre =
                    std::string(top) + ": `" + std::string(name) + "` ";

                if constexpr (std::is_same_v<T, is_pointer_t>) {
                    DEBUG_ASSERT_FORMAT(
                        t.is_pointer(tt),
                        "{} type `{}` expected to be a pointer type",
                        pre,
                        t.repr(tt)
                    );
                } else if constexpr (std::is_same_v<T, is_function_pointer_t>) {
                    DEBUG_ASSERT_FORMAT(
                        t.is_pointer(tt) && t.pointee_type(tt).is_function(tt),
                        "{} type `{}` expected to be a pointer to a function",
                        pre,
                        t.repr(tt)
                    );
                } else if constexpr (std::is_same_v<T, is_array_t>) {
                    DEBUG_ASSERT_FORMAT(
                        t.is_array(tt),
                        "{} type `{}` expected to be an array type",
                        pre,
                        t.repr(tt)
                    );
                } else if constexpr (std::is_same_v<T, is_integer_t>) {
                    DEBUG_ASSERT_FORMAT(
                        t.is_integer(tt),
                        "{} type `{}` expected to be an integer type",
                        pre,
                        t.repr(tt)
                    );
                } else if constexpr (std::is_same_v<T, is_struct_t>) {
                    DEBUG_ASSERT_FORMAT(
                        t.is_struct(tt),
                        "{} type `{}` expected to be a struct",
                        pre,
                        t.repr(tt)
                    );
                } else if constexpr (
                    std::is_same_v<T, is_pointer_or_integer_t>
                ) {
                    DEBUG_ASSERT_FORMAT(
                        t.is_pointer(tt) || t.is_integer(tt),
                        "{} type `{}` expected to be a pointer or an integer "
                        "type",
                        pre,
                        t.repr(tt)
                    );
                } else if constexpr (std::is_same_v<T, is_array_or_pointer_t>) {
                    DEBUG_ASSERT_FORMAT(
                        t.is_array(tt) || t.is_pointer(tt),
                        "{} type `{}` expected to be an array or a pointer "
                        "type",
                        pre,
                        t.repr(tt)
                    );
                } else if constexpr (std::is_same_v<T, is_same_as_t>) {
                    const object_type other_type = unit.denoted_type(c.other);
                    DEBUG_ASSERT_FORMAT(
                        types_equal(t, other_type),
                        "{} type `{}` is not the same with `{}` expected",
                        pre,
                        t.repr(tt),
                        other_type.repr(tt)
                    );
                } else if constexpr (std::is_same_v<T, is_ptr_to_t>) {
                    const object_type other_type = unit.denoted_type(c.other);
                    DEBUG_ASSERT_FORMAT(
                        t.is_pointer(tt)
                            && types_equal(t.pointee_type(tt), other_type),
                        "{} type `{}` is not the same with `{}` expected",
                        pre,
                        t.repr(tt),
                        other_type.repr(tt)
                    );
                } else if constexpr (std::is_same_v<T, is_ptr_to_elem_t>) {
                    const object_type array_type = unit.denoted_type(c.arr);
                    DEBUG_ASSERT_FORMAT(
                        t.is_pointer(tt)
                            && types_equal(
                                t.pointee_type(tt), array_type.pointee_type(tt)
                            ),
                        "{} type `{}` may not be an element of array-type `{}`",
                        pre,
                        t.repr(tt),
                        array_type.repr(tt)
                    );
                }
            }
        },
        chk
    );
}

void check_all(
    std::initializer_list<ArgCheck> args,
    const TranslationUnit &unit,
    std::string_view top
) {
    for (auto &a : args) {
        const std::string pre =
            std::string(top) + ": `" + std::string(a.name) + "` ";
        if (const auto *kind = std::get_if<Value::Kind>(&a.kind)) {
            a.v.check_is(*kind, pre);
        } else if (std::holds_alternative<read_value>(a.kind)) {
            const bool readable = a.v.kind == Value::Kind::obj
                               || a.v.kind == Value::Kind::cst
                               || a.v.kind == Value::Kind::tmp
                               || a.v.kind == Value::Kind::global
                               || a.v.kind == Value::Kind::func;
            DEBUG_ASSERT_FORMAT(
                readable, "{} value `{}` is not readable", pre, a.v
            );
        } else if (std::holds_alternative<write_value>(a.kind)) {
            const bool writable = a.v.kind == Value::Kind::obj
                               || a.v.kind == Value::Kind::tmp
                               || a.v.kind == Value::Kind::global;
            DEBUG_ASSERT_FORMAT(
                writable, "{} value `{}` is not writable", pre, a.v
            );
        }
        check_type(a.chk, a.v, unit, top, a.name);
    }
}

} // namespace contract::hir::check
