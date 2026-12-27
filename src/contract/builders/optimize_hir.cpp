#include "contract/builders.hpp"
#include "contract/hir/content.hpp"
#include "contract/hir/hir.hpp"
#include "contract/type_info.hpp"
#include "optimize/generic.hpp"
#include "tools/dominators.hpp"
#include "tools/loop_tree.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <optional>
#include <ranges>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <variant>
#include <vector>

namespace contract {

using namespace hir;

namespace {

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

ssa_key key_of(const Value &v) { return {v.id, v.version, v.kind}; }

bool value_changed(const Value &a, const Value &b) {
    return a.id != b.id || a.version != b.version || a.kind != b.kind;
}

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

struct int_const {
    object_type type;
    uint64_t value = 0;
    uint8_t size = 0;
    bool is_signed = false;
};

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

bool is_propagated_kind(Value::Kind kind) {
    return kind == Value::Kind::obj || kind == Value::Kind::tmp;
}

std::unordered_set<unsigned> collect_address_taken(const FunctionData &fn) {
    std::unordered_set<unsigned> address_taken;

    for (const Operation &op : fn.get_ops()) {
        if (op.is<ops::PtrTo>()) {
            const auto &o = op.get<ops::PtrTo>();
            if (is_propagated_kind(o.src.kind)) address_taken.insert(o.src.id);
        } else if (op.is<ops::PtrToEl>()) {
            const auto &o = op.get<ops::PtrToEl>();
            if (is_propagated_kind(o.arr.kind) && o.arr.kind == Value::Kind::obj
                && o.arr.id < std::numeric_limits<unsigned>::max())
                address_taken.insert(o.arr.id);
        }
    }

    return address_taken;
}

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

void collect_uses(
    const Operation &op, std::unordered_set<ssa_key, ssa_key_hash> &used
) {
    auto use = [&](const Value &v) {
        if (v.kind == Value::Kind::label) return;
        used.insert(key_of(v));
    };

    std::visit(
        [&](const auto &o) {
            using T = std::decay_t<decltype(o)>;
            if constexpr (
                std::is_same_v<T, ops::Object> || std::is_same_v<T, ops::Const>
            ) {
                return;
            } else if constexpr (std::is_same_v<T, ops::Return>) {
                for (const Value &v : o.varargs) use(v);
            } else if constexpr (std::is_same_v<T, ops::PtrToFl>) {
                use(o.obj);
                use(o.idx);
            } else {
                // `for_each_arg` is non-const; make a mutable shallow copy.
                Operation copy{op};
                copy.value() = op.value();
                std::visit(
                    [&](auto &mutable_o) {
                        using MT = std::decay_t<decltype(mutable_o)>;
                        if constexpr (!std::is_same_v<MT, ops::Return>) {
                            mutable_o.for_each_arg([&](Value &v, access acc) {
                                if (acc == access::read) use(v);
                            });
                            if constexpr (requires { mutable_o.varargs; }) {
                                for (Value &v : mutable_o.varargs) use(v);
                            }
                        }
                    },
                    copy.value()
                );
                (void)o;
            }
        },
        op.value()
    );
}

std::optional<ssa_key> operation_def(const Operation &op) {
    return std::visit(
        [](const auto &o) -> std::optional<ssa_key> {
            using T = std::decay_t<decltype(o)>;
            if constexpr (std::is_same_v<T, ops::Object>) return key_of(o.obj);
            else if constexpr (std::is_same_v<T, ops::Const>)
                return key_of(o.cst);
            else if constexpr (
                std::is_same_v<T, ops::Assign> || std::is_same_v<T, ops::Cast>
                || std::is_same_v<T, ops::Binary>
                || std::is_same_v<T, ops::Unary>
                || std::is_same_v<T, ops::Compare>
                || std::is_same_v<T, ops::Phi> || std::is_same_v<T, ops::PtrTo>
                || std::is_same_v<T, ops::PtrToEl>
                || std::is_same_v<T, ops::PtrToFl>
                || std::is_same_v<T, ops::Load> || std::is_same_v<T, ops::Call>
                || std::is_same_v<T, ops::Syscall>
            )
                return key_of(o.dst);
            else return std::nullopt;
        },
        op.value()
    );
}

bool is_root_operation(
    const Operation &op, const std::unordered_set<unsigned> &address_taken
) {
    return std::visit(
        [&](const auto &o) -> bool {
            using T = std::decay_t<decltype(o)>;
            if constexpr (
                std::is_same_v<T, ops::Branch> || std::is_same_v<T, ops::Jump>
                || std::is_same_v<T, ops::Label>
                || std::is_same_v<T, ops::Return>
                || std::is_same_v<T, ops::Call>
                || std::is_same_v<T, ops::Syscall>
                || std::is_same_v<T, ops::Store>
            ) {
                return true;
            } else if constexpr (std::is_same_v<T, ops::Assign>) {
                if (!is_propagated_kind(o.dst.kind)) return true;
                return address_taken.contains(o.dst.id);
            } else {
                return false;
            }
        },
        op.value()
    );
}

void recompute_locals(const TranslationUnit &unit, FunctionData &fn) {
    (void)unit;
    std::unordered_set<unsigned> referenced;

    for (const Operation &op : fn.get_ops()) {
        std::visit(
            [&](const auto &o) {
                using T = std::decay_t<decltype(o)>;
                if constexpr (std::is_same_v<T, ops::Return>) {
                    for (const Value &v : o.varargs)
                        if (v.kind != Value::Kind::label)
                            referenced.insert(v.id);
                } else {
                    Operation copy{op};
                    copy.value() = op.value();
                    std::visit(
                        [&](auto &mutable_o) {
                            using MT = std::decay_t<decltype(mutable_o)>;
                            if constexpr (!std::is_same_v<MT, ops::Return>) {
                                mutable_o.for_each_arg([&](Value &v, access) {
                                    if (v.kind != Value::Kind::label)
                                        referenced.insert(v.id);
                                });
                                if constexpr (requires { mutable_o.varargs; }) {
                                    for (Value &v : mutable_o.varargs)
                                        if (v.kind != Value::Kind::label)
                                            referenced.insert(v.id);
                                }
                            }
                        },
                        copy.value()
                    );
                }
            },
            op.value()
        );
    }

    std::vector<Value> locals;
    locals.reserve(fn.locals.size());
    for (Value v : fn.locals) {
        if (!is_propagated_kind(v.kind)) {
            locals.push_back(v);
            continue;
        }
        if (referenced.contains(v.id)) locals.push_back(v);
    }
    fn.locals = std::move(locals);
}

void compact_content(TranslationUnit &unit) {
    const size_t count = unit.content.size();
    if (count == 0) return;

    std::vector<bool> live(count, false);
    auto mark_value = [&](Value v) {
        if (v.kind == Value::Kind::label) return;
        if (v.id < count) live[v.id] = true;
    };

    for (auto &[name, val] : unit.globals) mark_value(val);
    for (const FunctionData &fn : unit.functions) {
        mark_value(fn.function_value);
        mark_value(fn.address);
        for (Value v : fn.params) mark_value(v);
        for (Value v : fn.locals) mark_value(v);
        for (const Operation &op : fn.get_ops())
            for_each_operation_value(op, mark_value);
    }
    for (size_t i = 0; i < count; ++i) {
        if (std::holds_alternative<Function>(unit.content[i])) live[i] = true;
    }

    bool changed = true;
    while (changed) {
        changed = false;
        for (size_t i = 0; i < count; ++i) {
            if (!live[i]) continue;
            if (auto *cst = std::get_if<Constant>(&unit.content[i])) {
                if (auto *g = std::get_if<Constant::GlobalAddr>(&cst->value)) {
                    if (g->global.kind != Value::Kind::label
                        && g->global.id < count && !live[g->global.id]) {
                        live[g->global.id] = true;
                        changed = true;
                    }
                }
            }
        }
    }

    const unsigned dead_marker = std::numeric_limits<unsigned>::max();
    std::vector<unsigned> remap(count, dead_marker);
    std::vector<
        std::variant<Object, Constant, Temporary, Function, GlobalObject>>
        new_content;
    new_content.reserve(count);

    for (size_t i = 0; i < count; ++i) {
        if (!live[i]) continue;
        const unsigned new_id = static_cast<unsigned>(new_content.size());
        remap[i] = new_id;
        new_content.push_back(std::move(unit.content[i]));
        std::visit([&](auto &obj) { obj.id = new_id; }, new_content.back());
    }

    auto remap_value = [&](Value v) {
        if (v.kind == Value::Kind::label) return v;
        DEBUG_ASSERT(v.id < count && remap[v.id] != dead_marker);
        v.id = remap[v.id];
        return v;
    };

    for (auto &c : new_content) {
        if (auto *cst = std::get_if<Constant>(&c)) {
            if (auto *g = std::get_if<Constant::GlobalAddr>(&cst->value))
                g->global = remap_value(g->global);
        }
    }

    for (FunctionData &fn : unit.functions) {
        fn.function_value = remap_value(fn.function_value);
        fn.address = remap_value(fn.address);
        for (Value &v : fn.params) v = remap_value(v);
        for (Value &v : fn.locals) v = remap_value(v);
        for (Operation &op : fn.ops)
            for_each_operation_value(op, [&](Value &v) { v = remap_value(v); });
    }

    for (auto &[name, val] : unit.globals) val = remap_value(val);

    for (auto it = unit.strings.begin(); it != unit.strings.end();) {
        Value v = it->second;
        if (v.kind == Value::Kind::label || v.id >= count || !live[v.id]) {
            it = unit.strings.erase(it);
            continue;
        }
        it->second = remap_value(v);
        ++it;
    }

    unit.content = std::move(new_content);
}

// Returns the destination of an operation that can be executed speculatively
// and moved out of a loop: it has no side effects, does not read or write
// memory, cannot trap and writes only a temporary.
std::optional<Value> hoistable_dst(
    const TranslationUnit &unit,
    const Operation &op,
    const std::unordered_set<unsigned> &address_taken
) {
    if (unit.type_table == nullptr) return std::nullopt;
    const TypeTable &tb = *unit.type_table;

    auto dst = std::visit(
        [&](const auto &o) -> std::optional<Value> {
            using T = std::decay_t<decltype(o)>;
            if constexpr (std::is_same_v<T, ops::Binary>) {
                if (o.pr == ops::Binary::Pred::Div
                    || o.pr == ops::Binary::Pred::Mod)
                    return std::nullopt;
                return o.dst;
            } else if constexpr (
                std::is_same_v<T, ops::Unary> || std::is_same_v<T, ops::Compare>
            ) {
                return o.dst;
            } else if constexpr (std::is_same_v<T, ops::Cast>) {
                if (unit.value_type(o.dst).is_aggregate(tb)
                    || unit.value_type(o.obj).is_aggregate(tb))
                    return std::nullopt;
                return o.dst;
            } else {
                return std::nullopt;
            }
        },
        op.value()
    );

    if (!dst || dst->kind != Value::Kind::tmp) return std::nullopt;
    if (address_taken.contains(dst->id)) return std::nullopt;
    if (unit.value_type(*dst).is_aggregate(tb)) return std::nullopt;
    return dst;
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

bool is_jump_operation(const Operation &op) {
    return op.is<ops::Jump>() || op.is<ops::Branch>();
}

struct operation_location {
    unsigned pos = 0;
    CFG::node node = {};
};

struct hoist_candidate {
    unsigned pos = 0;
    bool invariant = false;
    bool ordered = false;
};

class LoopInvariantHoister {
  public:
    LoopInvariantHoister(TranslationUnit &unit, FunctionData &fn) :
        unit(unit), fn(fn), address_taken(collect_address_taken(fn)) {}

    void run() {
        if (fn.get_ops().empty()) return;
        while (run_once()) {}
    }

  private:
    using node = CFG::node;
    using ndata = CFG::ndata;
    using dom_info_t = tools::DomInfo<ndata, CFG::edata>;
    using loop_tree_t = tools::LoopTree<ndata, CFG::edata>;
    using loop_t = loop_tree_t::loop_t;
    using def_map_t = std::
        unordered_map<ssa_key, std::vector<operation_location>, ssa_key_hash>;

    TranslationUnit &unit;
    FunctionData &fn;
    std::unordered_set<unsigned> address_taken;

    def_map_t build_def_map(const CFG::fn_t &cfg_fn) const {
        def_map_t defs;
        const auto &ops = fn.get_ops();

        for (node block : cfg_fn.gr_nodes) {
            const ndata &data = block->get_data();
            if (data.kind != optimize::cfg::NodeKind::Block) continue;
            for (unsigned pos = data.start_pos;
                 pos < data.end_pos && pos < ops.size();
                 ++pos) {
                if (auto def = operation_def(ops[pos]))
                    defs[*def].push_back(operation_location{pos, block});
            }
        }
        return defs;
    }

    unsigned next_label_id() const {
        unsigned max_id = 0;
        bool found = false;
        auto consider = [&](const Value &label) {
            if (!found || label.id > max_id) max_id = label.id;
            found = true;
        };

        for (const Operation &op : fn.get_ops()) {
            if (op.is<ops::Label>()) {
                consider(op.get<ops::Label>().label);
            } else if (op.is<ops::Jump>()) {
                consider(op.get<ops::Jump>().label);
            } else if (op.is<ops::Branch>()) {
                consider(op.get<ops::Branch>().true_label);
                consider(op.get<ops::Branch>().false_label);
            }
        }
        return found ? max_id + 1 : 0;
    }

    bool run_once() {
        CFG cfg;
        auto &cfg_fn = cfg.add_function(fn);

        dom_info_t info(cfg);
        info.rebuild(cfg_fn.start, cfg_fn.end);

        loop_tree_t tree(cfg, info);
        tree.rebuild(cfg_fn.start, cfg_fn.end);

        std::vector<loop_t> loops;
        tree.traverse<tools::graph::DFS_POST, tools::graph::FORWARD>(
            tree.get_root(),
            [&loops](
                loop_tree_t::tree_node_iter,
                loop_tree_t::tree_edge_iter,
                loop_tree_t::tree_node_iter node,
                bool visited
            ) {
                if (!visited) loops.push_back(node->get_data());
                return true;
            }
        );
        if (loops.empty()) return false;

        const def_map_t defs = build_def_map(cfg_fn);
        for (const loop_t &loop : loops) {
            if (hoist_from_loop(info, defs, loop)) return true;
        }
        return false;
    }

    using block_set_t = std::unordered_set<const ndata *>;

    enum class preheader_state { Invalid, Existing, Create };

    bool resolve_loop_header(
        const loop_t &loop, node &header, unsigned &header_label
    ) const {
        const auto &ops = fn.get_ops();
        if (loop.empty()) return false;

        header = loop[0];
        const ndata &data = header->get_data();
        if (data.kind != optimize::cfg::NodeKind::Block
            || data.start_pos >= ops.size()
            || !ops[data.start_pos].is<ops::Label>())
            return false;

        header_label = ops[data.start_pos].get<ops::Label>().label.id;
        return true;
    }

    block_set_t collect_loop_blocks(const loop_t &loop) const {
        block_set_t blocks;
        blocks.reserve(loop.size());
        for (node block : loop) blocks.insert(&block->get_data());
        return blocks;
    }

    bool collect_candidates(
        const loop_t &loop,
        std::vector<hoist_candidate> &candidates,
        std::unordered_map<unsigned, size_t> &pos_to_candidate
    ) const {
        const auto &ops = fn.get_ops();
        bool writes_memory = false;

        for (node block : loop) {
            const ndata &data = block->get_data();
            if (data.kind != optimize::cfg::NodeKind::Block) continue;
            for (unsigned pos = data.start_pos;
                 pos < data.end_pos && pos < ops.size();
                 ++pos) {
                const Operation &op = ops[pos];
                if (op.is<ops::Store>() || op.is<ops::Call>()
                    || op.is<ops::Syscall>())
                    writes_memory = true;

                if (!hoistable_dst(unit, op, address_taken)) continue;
                pos_to_candidate.emplace(pos, candidates.size());
                candidates.push_back(hoist_candidate{.pos = pos});
            }
        }

        return writes_memory;
    }

    void mark_invariants(
        const node &header,
        const block_set_t &loop_blocks,
        bool loop_writes_memory,
        const dom_info_t &info,
        const def_map_t &defs,
        std::vector<hoist_candidate> &candidates,
        const std::unordered_map<unsigned, size_t> &pos_to_candidate
    ) const {
        const auto &ops = fn.get_ops();

        auto operand_is_invariant = [&](const Value &v) -> bool {
            switch (v.kind) {
            case Value::Kind::cst:
            case Value::Kind::func: return true;
            case Value::Kind::label:
            case Value::Kind::global: return false;
            case Value::Kind::obj:
            case Value::Kind::tmp: break;
            }

            if (address_taken.contains(v.id) && loop_writes_memory)
                return false;

            auto it = defs.find(key_of(v));
            if (it == defs.end() || it->second.empty()) return false;

            const auto &locations = it->second;
            size_t inside = 0;
            for (const operation_location &loc : locations) {
                if (loop_blocks.contains(&loc.node->get_data())) {
                    ++inside;
                    auto cit = pos_to_candidate.find(loc.pos);
                    if (cit == pos_to_candidate.end()
                        || !candidates[cit->second].invariant)
                        return false;
                } else if (!info.dominates(loc.node, header)) {
                    return false;
                }
            }

            if (inside != 0 && (inside != locations.size() || inside != 1))
                return false;
            return true;
        };

        bool changed = true;
        while (changed) {
            changed = false;
            for (hoist_candidate &candidate : candidates) {
                if (candidate.invariant) continue;

                bool ok = true;
                for_each_read_value(ops[candidate.pos], [&](const Value &v) {
                    if (ok && v.kind != Value::Kind::label
                        && !operand_is_invariant(v))
                        ok = false;
                });
                if (ok) {
                    candidate.invariant = true;
                    changed = true;
                }
            }
        }
    }

    bool order_invariants(
        const block_set_t &loop_blocks,
        const def_map_t &defs,
        std::vector<hoist_candidate> &candidates,
        const std::unordered_map<unsigned, size_t> &pos_to_candidate,
        std::vector<size_t> &ordered
    ) const {
        const auto &ops = fn.get_ops();

        size_t invariant_count = 0;
        for (const hoist_candidate &candidate : candidates)
            if (candidate.invariant) ++invariant_count;
        if (invariant_count == 0) return false;

        // Hoisted instructions may depend on each other: order them so every
        // definition goes before its uses in the preheader.
        ordered.clear();
        ordered.reserve(invariant_count);

        for (size_t step = 0; step < invariant_count; ++step) {
            size_t best = candidates.size();
            for (size_t i = 0; i < candidates.size(); ++i) {
                const hoist_candidate &candidate = candidates[i];
                if (!candidate.invariant || candidate.ordered) continue;

                bool blocked = false;
                for_each_read_value(ops[candidate.pos], [&](const Value &v) {
                    if (blocked || v.kind == Value::Kind::label
                        || v.kind == Value::Kind::cst
                        || v.kind == Value::Kind::func)
                        return;

                    auto it = defs.find(key_of(v));
                    if (it == defs.end()) return;
                    for (const operation_location &loc : it->second) {
                        if (!loop_blocks.contains(&loc.node->get_data()))
                            continue;
                        auto cit = pos_to_candidate.find(loc.pos);
                        if (cit == pos_to_candidate.end()
                            || !candidates[cit->second].ordered) {
                            blocked = true;
                            return;
                        }
                    }
                });
                if (blocked) continue;

                if (best == candidates.size()
                    || candidate.pos < candidates[best].pos)
                    best = i;
            }
            if (best == candidates.size()) return false;

            candidates[best].ordered = true;
            ordered.push_back(best);
        }

        return true;
    }

    preheader_state classify_preheader(
        const node &header, const block_set_t &loop_blocks, node &preheader
    ) const {
        size_t outside_count = 0;
        for (auto edge : header->backward_edges()) {
            const node source = edge->source();
            if (loop_blocks.contains(&source->get_data())) continue;
            ++outside_count;
            if (outside_count == 1) preheader = source;
        }
        if (outside_count == 0) return preheader_state::Invalid;
        if (outside_count != 1) return preheader_state::Create;

        const ndata &data = preheader->get_data();
        if (data.kind == optimize::cfg::NodeKind::Block
            && preheader->forward_edges().size() == 1
            && preheader->forward_edges()[0]->target() == header)
            return preheader_state::Existing;
        return preheader_state::Create;
    }

    bool insert_into_existing_preheader(
        Diff &diff,
        const node &preheader,
        const std::vector<hoist_candidate> &candidates,
        const std::vector<size_t> &ordered
    ) const {
        const auto &ops = fn.get_ops();
        const ndata &data = preheader->get_data();
        if (data.end_pos > ops.size()) return false;

        unsigned insert_pos = data.end_pos;
        if (data.end_pos > data.start_pos
            && is_jump_operation(ops[data.end_pos - 1]))
            insert_pos = data.end_pos - 1;

        diff.insert_ops(
            insert_pos, ordered | std::views::transform([&](size_t index) {
                            return ops[candidates[index].pos];
                        })
        );
        return true;
    }

    bool redirect_outside_preds(
        Diff &diff,
        const node &header,
        const block_set_t &loop_blocks,
        unsigned header_label,
        unsigned new_label
    ) const {
        const auto &ops = fn.get_ops();
        const ndata &header_data = header->get_data();

        for (auto edge : header->backward_edges()) {
            const node p = edge->source();
            const ndata &data = p->get_data();
            if (loop_blocks.contains(&data)
                || data.kind == optimize::cfg::NodeKind::Start)
                continue;
            if (data.kind != optimize::cfg::NodeKind::Block || data.end_pos == 0
                || data.end_pos > ops.size())
                return false;

            const unsigned last_pos = data.end_pos - 1;
            const Operation &last = ops[last_pos];
            if (last.is<ops::Jump>()) {
                if (last.get<ops::Jump>().label.id != header_label)
                    return false;
                diff.replace_op(
                    last_pos,
                    Operation{ops::Jump{.label = Value::label(new_label)}}
                );
            } else if (last.is<ops::Branch>()) {
                ops::Branch branch = last.get<ops::Branch>();
                bool matched = false;
                if (branch.true_label.id == header_label) {
                    branch.true_label = Value::label(new_label);
                    matched = true;
                }
                if (branch.false_label.id == header_label) {
                    branch.false_label = Value::label(new_label);
                    matched = true;
                }
                if (!matched) return false;
                diff.replace_op(last_pos, Operation{std::move(branch)});
            } else if (data.end_pos != header_data.start_pos) {
                return false;
            }
        }

        return true;
    }

    bool insert_into_new_preheader(
        Diff &diff,
        const node &header,
        unsigned header_label,
        const block_set_t &loop_blocks,
        const std::vector<hoist_candidate> &candidates,
        const std::vector<size_t> &ordered
    ) const {
        const auto &ops = fn.get_ops();
        const unsigned new_label = next_label_id();

        std::vector<Operation> inserted;
        inserted.reserve(ordered.size() + 2);
        inserted.push_back(
            Operation{ops::Label{.label = Value::label(new_label)}}
        );
        for (size_t index : ordered)
            inserted.push_back(ops[candidates[index].pos]);
        inserted.push_back(
            Operation{ops::Jump{.label = Value::label(header_label)}}
        );

        if (!redirect_outside_preds(
                diff, header, loop_blocks, header_label, new_label
            ))
            return false;

        diff.insert_ops(
            header->get_data().start_pos,
            std::views::transform(inserted, [](Operation &op) {
                return std::move(op);
            })
        );
        return true;
    }

    bool hoist_from_loop(
        const dom_info_t &info, const def_map_t &defs, const loop_t &loop
    ) {
        node header = {};
        unsigned header_label = 0;
        if (!resolve_loop_header(loop, header, header_label)) return false;

        const block_set_t loop_blocks = collect_loop_blocks(loop);
        std::vector<hoist_candidate> candidates;
        std::unordered_map<unsigned, size_t> pos_to_candidate;
        const bool loop_writes_memory =
            collect_candidates(loop, candidates, pos_to_candidate);
        if (candidates.empty()) return false;

        mark_invariants(
            header,
            loop_blocks,
            loop_writes_memory,
            info,
            defs,
            candidates,
            pos_to_candidate
        );

        std::vector<size_t> ordered;
        if (!order_invariants(
                loop_blocks, defs, candidates, pos_to_candidate, ordered
            ))
            return false;

        node preheader = {};
        const preheader_state state =
            classify_preheader(header, loop_blocks, preheader);
        if (state == preheader_state::Invalid) return false;

        Diff diff;
        for (size_t index : ordered) {
            const unsigned pos = candidates[index].pos;
            diff.delete_ops(pos, pos + 1);
        }

        bool ok;
        if (state == preheader_state::Existing) {
            if (!insert_into_existing_preheader(
                    diff, preheader, candidates, ordered
                ))
                return false;
        } else {
            if (!insert_into_new_preheader(
                    diff, header, header_label, loop_blocks, candidates, ordered
                ))
                return false;
        }

        diff.apply(fn);
        return true;
    }
};

} // namespace

void propagate_const_ssa(TranslationUnit &unit) {
    const TypeTable &tb = *unit.type_table;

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

    for (auto &fn : unit.functions) {
        const auto address_taken = collect_address_taken(fn);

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
                            common->value,
                            common->size,
                            common->is_signed,
                            dst_size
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

        Diff diff;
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
                diff.replace_op(pos, std::move(new_op));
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

            if (changed_op) diff.replace_op(pos, std::move(new_op));
        }

        if (!diff.empty()) diff.apply(fn);
    }
}

void fold_const_branch_ssa(TranslationUnit &unit) {
    for (auto &fn : unit.functions) {
        Diff diff;
        const auto &ops = fn.get_ops();
        for (unsigned pos = 0; pos < ops.size(); ++pos) {
            if (!ops[pos].is<ops::Branch>()) continue;
            const auto &branch = ops[pos].get<ops::Branch>();
            auto c = constant_value_of(unit, branch.cond);
            if (!c) continue;

            const Value target =
                c->value != 0 ? branch.true_label : branch.false_label;
            diff.replace_op(pos, Operation{ops::Jump{.label = target}});
        }
        if (!diff.empty()) diff.apply(fn);
    }
}

void remove_unreachable_ssa(TranslationUnit &unit) {
    CFG cfg;
    for (auto &fn : unit.functions) {
        auto &cfg_fn = cfg.add_function(fn);
        Diff diff;
        optimize::generic::remove_unreachable(cfg_fn, diff);
        cfg.remove_function(fn.get_id());
        if (!diff.empty()) diff.apply(fn);
    }
}

void strip_const_obj_ssa(TranslationUnit &unit) {
    for (auto &fn : unit.functions) {
        auto &ops = fn.get_ops();
        const auto address_taken = collect_address_taken(fn);

        std::vector<bool> live(ops.size(), false);
        for (size_t i = 0; i < ops.size(); ++i)
            if (is_root_operation(ops[i], address_taken)) live[i] = true;

        bool changed = true;
        while (changed) {
            changed = false;

            // destroy_ssa removes phi nodes without materializing their
            // operands: assignments feeding a live merging variable are what
            // actually update the object at run time.
            std::unordered_set<unsigned> phi_vars;
            for (size_t i = 0; i < ops.size(); ++i) {
                if (!live[i] || !ops[i].is<ops::Phi>()) continue;
                const auto &phi = ops[i].get<ops::Phi>();
                if (is_propagated_kind(phi.dst.kind))
                    phi_vars.insert(phi.dst.id);
            }

            std::unordered_set<ssa_key, ssa_key_hash> used;
            for (size_t i = 0; i < ops.size(); ++i) {
                if (live[i]) collect_uses(ops[i], used);
            }
            for (size_t i = 0; i < ops.size(); ++i) {
                if (live[i]) continue;
                auto dst = operation_def(ops[i]);
                if (!dst) continue;
                bool needed = used.contains(*dst);
                if (ops[i].is<ops::Assign>()) {
                    const auto &assign = ops[i].get<ops::Assign>();
                    needed = needed
                          || (is_propagated_kind(assign.dst.kind)
                              && phi_vars.contains(assign.dst.id));
                }
                if (needed) {
                    live[i] = true;
                    changed = true;
                }
            }
        }

        Diff diff;
        size_t i = 0;
        while (i < ops.size()) {
            if (live[i]) {
                ++i;
                continue;
            }
            const size_t start = i;
            while (i < ops.size() && !live[i]) ++i;
            diff.delete_ops(
                static_cast<unsigned>(start), static_cast<unsigned>(i)
            );
        }
        if (!diff.empty()) diff.apply(fn);

        recompute_locals(unit, fn);
    }

    compact_content(unit);
}

void hoist_loop_invariants(TranslationUnit &unit) {
    for (auto &fn : unit.functions) LoopInvariantHoister(unit, fn).run();
}

void optimize_hir_ssa(TranslationUnit &unit) {
    hoist_loop_invariants(unit);
    propagate_const_ssa(unit);
    fold_const_branch_ssa(unit);
    remove_unreachable_ssa(unit);
    strip_const_obj_ssa(unit);
}

void optimize_hir(TranslationUnit &unit) {
    CFG cfg;
    for (auto &fn : unit.functions) {
        auto &cfg_fn = cfg.add_function(fn);
        Diff diff;

        optimize::generic::remove_unreachable(cfg_fn, diff);
        optimize::generic::strip_labels(cfg_fn, diff);

        diff.apply(fn);
    }
}

}; // namespace contract
