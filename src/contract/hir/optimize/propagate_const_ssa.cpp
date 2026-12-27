#include "contract/hir/optimize/algo/propagate_const_ssa.hpp"

#include <cstdint>
#include <optional>
#include <type_traits>
#include <unordered_map>
#include <variant>

#include "contract/hir/hir.hpp"
#include "contract/hir/optimize/detail/analysis.hpp"
#include "contract/hir/optimize/detail/const_eval.hpp"
#include "contract/type_info.hpp"

namespace contract::hir::optimize {

namespace {

using namespace detail;

struct const_key {
    unsigned type_id = 0;
    bool is_const = false;
    uint64_t value = 0;

    bool operator==(const const_key &other) const noexcept {
        return type_id == other.type_id && is_const == other.is_const
            && value == other.value;
    }
};

struct const_key_hash {
    size_t operator()(const const_key &key) const noexcept {
        size_t h = std::hash<unsigned>{}(key.type_id);
        h ^=
            std::hash<bool>{}(key.is_const) + 0x9e3779b9u + (h << 6) + (h >> 2);
        h ^= std::hash<uint64_t>{}(key.value) + 0x9e3779b9u + (h << 6)
           + (h >> 2);
        return h;
    }
};

} // namespace

bool PropagateConstSsa::compute_diff(FunctionData &fn) {
    TranslationUnit &unit = ctx.unit;
    const TypeTable &tb = *unit.type_table;

    // Build the cache from the unit content on each call: constants emitted
    // for previously processed functions are present there already, so
    // identical constants are reused across the whole unit.
    std::unordered_map<const_key, Value, const_key_hash> constant_cache;
    constant_cache.reserve(unit.content.size());
    for (size_t i = 0; i < unit.content.size(); ++i) {
        const auto *cst = std::get_if<hir::Constant>(&unit.content[i]);
        if (cst == nullptr) continue;
        const auto *val = std::get_if<uint64_t>(&cst->value);
        if (val == nullptr || !cst->type.is_integer(tb)) continue;
        const uint8_t size =
            static_cast<uint8_t>(tb.get(cst->type.type_id).size);
        const_key key{
            .type_id = cst->type.type_id,
            .is_const = cst->type._is_const,
            .value = *val & mask_for_size(size),
        };
        constant_cache.emplace(key, Value::cst(static_cast<unsigned>(i)));
    }

    auto get_constant = [&](const int_const &c) {
        const_key key{
            .type_id = c.type.type_id,
            .is_const = c.type._is_const,
            .value = c.value,
        };
        if (auto it = constant_cache.find(key); it != constant_cache.end())
            return it->second;

        Value res = unit.add<hir::Constant>({
            .type = c.type,
            .value = c.value,
        });
        constant_cache.emplace(key, res);
        return res;
    };

    const auto &address_taken = ctx.address_taken(fn);

    auto is_candidate = [&](Value v) {
        return is_propagated_kind(v.kind) && !address_taken.contains(v.id)
            && unit.value_type(v).is_integer(tb);
    };

    std::unordered_map<ssa_key, Value, ssa_key_hash> constants;
    auto resolve = [&](const Value &v) -> std::optional<int_const> {
        if (auto c = constant_value_of(unit, v)) return c;
        auto it = constants.find(key_of(v));
        if (it == constants.end()) return std::nullopt;
        return constant_value_of(unit, it->second);
    };

    auto eval_op = [&](const Operation &op) -> std::optional<int_const> {
        return std::visit(
            [&](const auto &o) -> std::optional<int_const> {
                using T = std::decay_t<decltype(o)>;
                if constexpr (std::is_same_v<T, ops::Assign>) {
                    auto src = resolve(o.src);
                    if (!src) return std::nullopt;
                    const object_type &dst_type = unit.value_type(o.dst);
                    if (!dst_type.is_integer(tb)) return std::nullopt;
                    const type_info &ti = tb.get(dst_type.type_id);
                    const auto dst_size = static_cast<uint8_t>(ti.size);
                    const uint64_t value = convert_value(
                        src->value, src->size, src->is_signed, dst_size
                    );
                    return make_int_const(unit, dst_type, value);
                } else if constexpr (std::is_same_v<T, ops::Cast>) {
                    auto src = resolve(o.obj);
                    if (!src) return std::nullopt;
                    const object_type &dst_type = unit.value_type(o.dst);
                    if (!dst_type.is_integer(tb)) return std::nullopt;
                    const type_info &ti = tb.get(dst_type.type_id);
                    const auto dst_size = static_cast<uint8_t>(ti.size);
                    const uint64_t value = convert_value(
                        src->value, src->size, src->is_signed, dst_size
                    );
                    return make_int_const(unit, dst_type, value);
                } else if constexpr (std::is_same_v<T, ops::Binary>) {
                    auto lhs = resolve(o.lhs);
                    auto rhs = resolve(o.rhs);
                    if (!lhs || !rhs) return std::nullopt;
                    const object_type &dst_type = unit.value_type(o.dst);
                    if (!dst_type.is_integer(tb)) return std::nullopt;
                    return eval_binary(o.pr, *lhs, *rhs, dst_type, unit);
                } else if constexpr (std::is_same_v<T, ops::Unary>) {
                    auto src = resolve(o.src);
                    if (!src) return std::nullopt;
                    const object_type &dst_type = unit.value_type(o.dst);
                    if (!dst_type.is_integer(tb)) return std::nullopt;
                    return eval_unary(o.pr, *src, dst_type, unit);
                } else if constexpr (std::is_same_v<T, ops::Compare>) {
                    auto lhs = resolve(o.lhs);
                    auto rhs = resolve(o.rhs);
                    if (!lhs || !rhs) return std::nullopt;
                    const object_type &dst_type = unit.value_type(o.dst);
                    if (!dst_type.is_integer(tb)) return std::nullopt;
                    return eval_compare(o.pr, *lhs, *rhs, dst_type, unit);
                } else if constexpr (std::is_same_v<T, ops::Phi>) {
                    if (o.varargs.empty()) return std::nullopt;
                    const object_type &dst_type = unit.value_type(o.dst);
                    if (!dst_type.is_integer(tb)) return std::nullopt;
                    std::optional<int_const> common;
                    for (const Value &arg : o.varargs) {
                        auto c = resolve(arg);
                        if (!c) return std::nullopt;
                        if (!common) {
                            common = c;
                            continue;
                        }
                        if (!same_const(*common, *c)) return std::nullopt;
                    }
                    if (!common) return std::nullopt;
                    const type_info &ti = tb.get(dst_type.type_id);
                    const auto dst_size = static_cast<uint8_t>(ti.size);
                    const uint64_t value = convert_value(
                        common->value, common->size, common->is_signed, dst_size
                    );
                    return make_int_const(unit, dst_type, value);
                } else {
                    return std::nullopt;
                }
            },
            op.value()
        );
    };

    auto get_dst = [](const Operation &op) -> std::optional<Value> {
        return std::visit(
            [](const auto &o) -> std::optional<Value> {
                using T = std::decay_t<decltype(o)>;
                if constexpr (
                    std::is_same_v<T, ops::Assign>
                    || std::is_same_v<T, ops::Cast>
                    || std::is_same_v<T, ops::Binary>
                    || std::is_same_v<T, ops::Unary>
                    || std::is_same_v<T, ops::Compare>
                    || std::is_same_v<T, ops::Phi>
                )
                    return o.dst;
                else return std::nullopt;
            },
            op.value()
        );
    };

    bool changed = true;
    while (changed) {
        changed = false;
        for (const Operation &op : fn.get_ops()) {
            auto dst = get_dst(op);
            if (!dst || !is_candidate(*dst)) continue;
            const ssa_key key = key_of(*dst);
            if (constants.contains(key)) continue;
            auto value = eval_op(op);
            if (!value) continue;
            constants.emplace(key, get_constant(*value));
            changed = true;
        }
    }

    const auto &ops = fn.get_ops();
    for (unsigned pos = 0; pos < ops.size(); ++pos) {
        Operation new_op = ops[pos];
        bool changed_op = false;

        std::visit(
            [&](auto &o) {
                using T = std::decay_t<decltype(o)>;
                if constexpr (
                    std::is_same_v<T, ops::Binary>
                    || std::is_same_v<T, ops::Unary>
                    || std::is_same_v<T, ops::Compare>
                    || std::is_same_v<T, ops::Cast>
                ) {
                    auto it = constants.find(key_of(o.dst));
                    if (it != constants.end()) {
                        if (o.dst.kind == Value::Kind::obj) {
                            new_op = Operation{ops::Assign{
                                .dst = o.dst,
                                .src = it->second,
                            }};
                        } else {
                            new_op = Operation{ops::Const{
                                .cst = it->second,
                            }};
                        }
                        changed_op = true;
                    }
                }
            },
            new_op.value()
        );
        if (changed_op) {
            ctx.diff.replace_op(pos, std::move(new_op));
            continue;
        }

        auto substitute = [&](Value &v) {
            auto it = constants.find(key_of(v));
            if (it != constants.end() && value_changed(v, it->second)) {
                v = it->second;
                changed_op = true;
            }
        };

        std::visit(
            [&](auto &o) {
                using T = std::decay_t<decltype(o)>;
                if constexpr (std::is_same_v<T, ops::Return>) {
                    for (Value &v : o.varargs) substitute(v);
                } else {
                    o.for_each_arg([&](Value &v, access acc) {
                        if (acc == access::read) substitute(v);
                    });
                    if constexpr (requires { o.varargs; }) {
                        for (Value &v : o.varargs) substitute(v);
                    }
                }
            },
            new_op.value()
        );

        if (changed_op) ctx.diff.replace_op(pos, std::move(new_op));
    }

    return !ctx.diff.empty();
}

}; // namespace contract::hir::optimize
