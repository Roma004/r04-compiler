#pragma once

#include "contract/hir/value.hpp"
#include "contract/type_info.hpp"

#include <variant>

namespace contract::hir {
class TranslationUnit;
}

namespace contract::hir::check {

struct skip {};
struct is_pointer_t {};
struct is_array_t {};
struct is_integer_t {};
struct is_void_t {};
struct is_struct_t {};
struct is_pointer_or_integer_t {};
struct is_array_or_pointer_t {};

struct is_same_as_t {
    Value other;
};
struct is_ptr_to_t {
    Value other;
};
struct is_ptr_to_elem_t {
    Value arr;
};

using any = std::variant<
    skip,
    is_pointer_t,
    is_array_t,
    is_integer_t,
    is_void_t,
    is_struct_t,
    is_pointer_or_integer_t,
    is_array_or_pointer_t,
    is_same_as_t,
    is_ptr_to_t,
    is_ptr_to_elem_t>;

// wildcard for arguments that may hold any kind of value, e.g. both an object
// and a function reference
struct any_kind {};

struct ArgCheck {
    Value v;
    std::variant<Value::Kind, any_kind> kind;
    any chk;
    std::string_view name;
};

bool types_equal(const object_type &a, const object_type &b);

void check_type(
    any chk,
    Value v,
    const TranslationUnit &tu,
    std::string_view top,
    std::string_view name
);
void check_all(
    std::initializer_list<ArgCheck> args,
    const TranslationUnit &tu,
    std::string_view top
);

} // namespace contract::hir::check

namespace contract::hir {

inline constexpr check::skip any{};
inline constexpr check::is_pointer_t is_pointer{};
inline constexpr check::is_array_t is_array{};
inline constexpr check::is_integer_t is_integer{};
inline constexpr check::is_struct_t is_struct{};
inline constexpr check::is_pointer_or_integer_t is_pointer_or_integer{};
inline constexpr check::is_array_or_pointer_t is_array_or_pointer{};
inline check::is_same_as_t same(Value v) { return {v}; }
inline check::is_ptr_to_t ptr_to(Value v) { return {v}; }
inline check::is_ptr_to_elem_t ptr_to_elem(Value v) { return {v}; }

enum class access : uint8_t { read, write };

} // namespace contract::hir