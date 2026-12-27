#include "contract/hir/optimize/detail/const_eval.hpp"

#include <algorithm>
#include <variant>

#include "contract/hir/hir.hpp"

namespace contract::hir::optimize::detail {

uint64_t mask_for_size(uint8_t size) {
    if (size >= 8) return ~uint64_t{0};
    return (uint64_t{1} << (size * 8)) - 1;
}

uint64_t sign_extend(uint64_t value, uint8_t size) {
    if (size >= 8) return value;
    const uint64_t mask = mask_for_size(size);
    value &= mask;
    const uint64_t sign_bit = uint64_t{1} << (size * 8 - 1);
    return (value & sign_bit) != 0 ? (value | ~mask) : value;
}

uint64_t convert_value(
    uint64_t value, uint8_t from_size, bool from_signed, uint8_t to_size
) {
    value &= mask_for_size(from_size);
    if (from_size < to_size && from_signed)
        value = sign_extend(value, from_size);
    return value & mask_for_size(to_size);
}

std::optional<int_const> make_int_const(
    const TranslationUnit &unit, const object_type &type, uint64_t value
) {
    if (!type.is_integer(*unit.type_table)) return std::nullopt;
    const type_info &ti = unit.type_table->get(type.type_id);
    const uint8_t size = static_cast<uint8_t>(ti.size);
    value &= mask_for_size(size);
    return int_const{type, value, size, ti.is_signed};
}

std::optional<int_const>
constant_value_of(const TranslationUnit &unit, const Value &v) {
    if (!unit.value_is<hir::Constant>(v)) return std::nullopt;
    const auto &cst = unit.get<hir::Constant>(v);
    const auto *value = std::get_if<uint64_t>(&cst.value);
    if (value == nullptr) return std::nullopt;
    return make_int_const(unit, cst.type, *value);
}

bool same_const(const int_const &a, const int_const &b) {
    return a.value == b.value && a.size == b.size && a.is_signed == b.is_signed
        && a.type.type_id == b.type.type_id;
}

std::optional<int_const> eval_binary(
    ops::Binary::Pred pred,
    const int_const &lhs,
    const int_const &rhs,
    const object_type &result_type,
    const TranslationUnit &unit
) {
    auto result = make_int_const(unit, result_type, 0);
    if (!result) return std::nullopt;

    const uint8_t size = result->size;
    const bool is_signed = result->is_signed;
    const uint64_t mask = mask_for_size(size);

    // Arithmetic and bitwise operators use the type of their result; the
    // shift operators use the type of the left operand (which is also the
    // result type).
    uint64_t l = convert_value(lhs.value, lhs.size, lhs.is_signed, size);
    uint64_t r = convert_value(rhs.value, rhs.size, rhs.is_signed, size);

    uint64_t value = 0;
    switch (pred) {
    case ops::Binary::Pred::Add: value = (l + r) & mask; break;
    case ops::Binary::Pred::Sub: value = (l - r) & mask; break;
    case ops::Binary::Pred::Mul: value = (l * r) & mask; break;
    case ops::Binary::Pred::And: value = (l & r) & mask; break;
    case ops::Binary::Pred::Or: value = (l | r) & mask; break;
    case ops::Binary::Pred::Xor: value = (l ^ r) & mask; break;
    case ops::Binary::Pred::Div:
    case ops::Binary::Pred::Mod: {
        uint64_t rr = convert_value(rhs.value, rhs.size, rhs.is_signed, size);
        if (rr == 0) return std::nullopt;

        if (is_signed) {
            const int64_t ls = static_cast<int64_t>(sign_extend(l, size));
            const int64_t rs = static_cast<int64_t>(sign_extend(rr, size));
            const int64_t min_value = static_cast<int64_t>(
                sign_extend(uint64_t{1} << (size * 8 - 1), size)
            );
            if (ls == min_value && rs == -1) return std::nullopt;
            value = pred == ops::Binary::Pred::Div
                      ? static_cast<uint64_t>(ls / rs)
                      : static_cast<uint64_t>(ls % rs);
        } else {
            value = pred == ops::Binary::Pred::Div ? l / rr : l % rr;
        }
        value &= mask;
        break;
    }
    case ops::Binary::Pred::Shl:
    case ops::Binary::Pred::Shr: {
        const uint64_t shift = rhs.value & mask_for_size(rhs.size);
        const uint8_t width = static_cast<uint8_t>(size * 8);
        if (shift >= width) {
            if (is_signed) {
                const bool negative =
                    (sign_extend(l, size) & (uint64_t{1} << (width - 1))) != 0;
                value = negative ? mask : 0;
            } else {
                value = 0;
            }
            break;
        }
        if (pred == ops::Binary::Pred::Shl) {
            value = (l << shift) & mask;
        } else if (is_signed) {
            const int64_t ls = static_cast<int64_t>(sign_extend(l, size));
            value = static_cast<uint64_t>(ls >> shift) & mask;
        } else {
            value = (l >> shift) & mask;
        }
        break;
    }
    }

    result->value = value & mask;
    return result;
}

std::optional<int_const> eval_unary(
    ops::Unary::Pred pred,
    const int_const &src,
    const object_type &result_type,
    const TranslationUnit &unit
) {
    if (pred == ops::Unary::Pred::Not)
        return make_int_const(unit, result_type, src.value == 0 ? 1 : 0);

    auto result = make_int_const(unit, result_type, 0);
    if (!result) return std::nullopt;
    const uint64_t mask = mask_for_size(result->size);
    const uint64_t v =
        convert_value(src.value, src.size, src.is_signed, result->size);
    switch (pred) {
    case ops::Unary::Pred::Neg: result->value = (0 - v) & mask; break;
    case ops::Unary::Pred::Inv: result->value = (~v) & mask; break;
    case ops::Unary::Pred::Not: break; // handled above
    }
    return result;
}

std::optional<int_const> eval_compare(
    ops::Compare::Pred pred,
    const int_const &lhs,
    const int_const &rhs,
    const object_type &result_type,
    const TranslationUnit &unit
) {
    const uint8_t common_size = std::max(lhs.size, rhs.size);
    bool common_signed = false;
    if (lhs.size == rhs.size) common_signed = lhs.is_signed && rhs.is_signed;
    else if (lhs.size > rhs.size) common_signed = lhs.is_signed;
    else common_signed = rhs.is_signed;

    const uint64_t l =
        convert_value(lhs.value, lhs.size, lhs.is_signed, common_size);
    const uint64_t r =
        convert_value(rhs.value, rhs.size, rhs.is_signed, common_size);
    const int64_t ls = static_cast<int64_t>(sign_extend(l, common_size));
    const int64_t rs = static_cast<int64_t>(sign_extend(r, common_size));

    bool value = false;
    switch (pred) {
    case ops::Compare::Pred::Eq: value = l == r; break;
    case ops::Compare::Pred::Ne: value = l != r; break;
    case ops::Compare::Pred::Lt: value = common_signed ? ls < rs : l < r; break;
    case ops::Compare::Pred::Le:
        value = common_signed ? ls <= rs : l <= r;
        break;
    case ops::Compare::Pred::Gt: value = common_signed ? ls > rs : l > r; break;
    case ops::Compare::Pred::Ge:
        value = common_signed ? ls >= rs : l >= r;
        break;
    }

    return make_int_const(unit, result_type, value ? 1 : 0);
}

}; // namespace contract::hir::optimize::detail
