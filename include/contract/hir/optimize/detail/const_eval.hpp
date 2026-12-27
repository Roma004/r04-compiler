#pragma once

/**
 * @file
 * @brief Constant evaluation helpers for integer HIR operations.
 *
 * Does not change HIR by itself; provides typed integer arithmetic used by
 * constant propagation and constant branch folding.
 *
 * Uses:
 * - int_const — value, size, signedness, and HIR type of a constant;
 * - TranslationUnit/TypeTable — to read constants and destination types;
 * - type conversion/masking helpers — to emulate integer width and signedness;
 * - ops::Binary/Unary/Compare predicates — to evaluate the corresponding
 *   operations.
 */

#include <cstdint>
#include <optional>

#include "contract/hir/hir.hpp"

namespace contract::hir::optimize::detail {

struct int_const {
    object_type type;
    uint64_t value = 0;
    uint8_t size = 0;
    bool is_signed = false;
};

uint64_t mask_for_size(uint8_t size);
uint64_t sign_extend(uint64_t value, uint8_t size);
uint64_t convert_value(
    uint64_t value, uint8_t from_size, bool from_signed, uint8_t to_size
);

std::optional<int_const> make_int_const(
    const TranslationUnit &unit, const object_type &type, uint64_t value
);

std::optional<int_const>
constant_value_of(const TranslationUnit &unit, const Value &v);

bool same_const(const int_const &a, const int_const &b);

std::optional<int_const> eval_binary(
    ops::Binary::Pred pred,
    const int_const &lhs,
    const int_const &rhs,
    const object_type &result_type,
    const TranslationUnit &unit
);

std::optional<int_const> eval_unary(
    ops::Unary::Pred pred,
    const int_const &src,
    const object_type &result_type,
    const TranslationUnit &unit
);

std::optional<int_const> eval_compare(
    ops::Compare::Pred pred,
    const int_const &lhs,
    const int_const &rhs,
    const object_type &result_type,
    const TranslationUnit &unit
);

}; // namespace contract::hir::optimize::detail
