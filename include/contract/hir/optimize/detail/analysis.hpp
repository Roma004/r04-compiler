#pragma once

/**
 * @file
 * @brief Shared SSA analysis helpers used by HIR optimizations.
 *
 * The helpers themselves do not modify HIR; passes use them to identify SSA
 * values, address-taken objects, definitions/uses, and dead local metadata.
 *
 * Uses:
 * - ssa_key/ssa_key_hash — value identity including kind and SSA version;
 * - Operation/Value visitors — to enumerate operands, definitions, and reads;
 * - unordered_set of address-taken ids — to guard memory-sensitive rewrites;
 * - live-bit vector — to rebuild `fn.locals` from surviving operations.
 */

#include <cstdint>
#include <optional>
#include <type_traits>
#include <unordered_set>
#include <variant>
#include <vector>

#include "contract/hir/content.hpp"
#include "contract/hir/operations.hpp"

namespace contract::hir::optimize::detail {

struct ssa_key {
    unsigned id = 0;
    uint16_t version = Value::no_version;
    Value::Kind kind = Value::Kind::tmp;

    bool operator==(const ssa_key &other) const noexcept {
        return id == other.id && version == other.version && kind == other.kind;
    }
};

struct ssa_key_hash {
    size_t operator()(const ssa_key &key) const noexcept {
        size_t h = std::hash<unsigned>{}(key.id);
        h ^= std::hash<uint16_t>{}(key.version) + 0x9e3779b9u + (h << 6)
           + (h >> 2);
        h ^= std::hash<uint8_t>{}(static_cast<uint8_t>(key.kind)) + 0x9e3779b9u
           + (h << 6) + (h >> 2);
        return h;
    }
};

ssa_key key_of(const Value &v);
bool value_changed(const Value &a, const Value &b);
bool is_propagated_kind(Value::Kind kind);

std::unordered_set<unsigned> collect_address_taken(const FunctionData &fn);

template <typename Visitor>
void for_each_operation_value(Operation &op, Visitor &&visitor) {
    std::visit(
        [&](auto &o) {
            using T = std::decay_t<decltype(o)>;
            if constexpr (std::is_same_v<T, ops::Return>) {
                for (Value &v : o.varargs) visitor(v);
            } else {
                o.for_each_arg([&](Value &v, access) { visitor(v); });
                if constexpr (requires { o.varargs; }) {
                    for (Value &v : o.varargs) visitor(v);
                }
            }
        },
        op.value()
    );
}

template <typename Visitor>
void for_each_operation_value(const Operation &op, Visitor &&visitor) {
    for_each_operation_value(
        const_cast<Operation &>(op), std::forward<Visitor>(visitor)
    );
}

template <typename Visitor>
void for_each_read_value(const Operation &op, Visitor &&visitor) {
    std::visit(
        [&](const auto &o) {
            using T = std::decay_t<decltype(o)>;
            if constexpr (std::is_same_v<T, ops::Assign>) {
                visitor(o.src);
            } else if constexpr (std::is_same_v<T, ops::Cast>) {
                visitor(o.obj);
            } else if constexpr (std::is_same_v<T, ops::Binary>) {
                visitor(o.lhs);
                visitor(o.rhs);
            } else if constexpr (std::is_same_v<T, ops::Unary>) {
                visitor(o.src);
            } else if constexpr (std::is_same_v<T, ops::Compare>) {
                visitor(o.lhs);
                visitor(o.rhs);
            } else if constexpr (std::is_same_v<T, ops::Phi>) {
                for (const Value &v : o.varargs) visitor(v);
            } else if constexpr (std::is_same_v<T, ops::PtrTo>) {
                visitor(o.src);
            } else if constexpr (std::is_same_v<T, ops::PtrToEl>) {
                visitor(o.arr);
                visitor(o.idx);
            } else if constexpr (std::is_same_v<T, ops::PtrToFl>) {
                visitor(o.obj);
            } else if constexpr (std::is_same_v<T, ops::Load>) {
                visitor(o.addr);
            } else if constexpr (std::is_same_v<T, ops::Store>) {
                visitor(o.src);
                visitor(o.addr);
            } else if constexpr (std::is_same_v<T, ops::Call>) {
                visitor(o.fn);
                for (const Value &v : o.varargs) visitor(v);
            } else if constexpr (std::is_same_v<T, ops::Syscall>) {
                for (const Value &v : o.varargs) visitor(v);
            } else if constexpr (std::is_same_v<T, ops::Return>) {
                for (const Value &v : o.varargs) visitor(v);
            } else if constexpr (std::is_same_v<T, ops::Branch>) {
                visitor(o.cond);
            }
        },
        op.value()
    );
}

void collect_uses(
    const Operation &op, std::unordered_set<ssa_key, ssa_key_hash> &used
);

std::optional<ssa_key> operation_def(const Operation &op);

bool is_root_operation(
    const Operation &op, const std::unordered_set<unsigned> &address_taken
);

// Remove references to dead values from the function's locals. When `live` is
// provided, only operations marked as live are inspected.
void recompute_locals(
    const TranslationUnit &unit,
    FunctionData &fn,
    const std::vector<bool> *live = nullptr
);

bool is_jump_operation(const Operation &op);

}; // namespace contract::hir::optimize::detail
