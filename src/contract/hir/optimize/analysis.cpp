#include "contract/hir/optimize/detail/analysis.hpp"

#include <limits>
#include <type_traits>
#include <variant>

namespace contract::hir::optimize::detail {

ssa_key key_of(const Value &v) { return {v.id, v.version, v.kind}; }

bool value_changed(const Value &a, const Value &b) {
    return a.id != b.id || a.version != b.version || a.kind != b.kind;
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

void recompute_locals(
    const TranslationUnit &unit, FunctionData &fn, const std::vector<bool> *live
) {
    (void)unit;
    std::unordered_set<unsigned> referenced;

    const auto &ops = fn.get_ops();
    for (size_t i = 0; i < ops.size(); ++i) {
        if (live != nullptr && !(*live)[i]) continue;
        const Operation &op = ops[i];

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

bool is_jump_operation(const Operation &op) {
    return op.is<ops::Jump>() || op.is<ops::Branch>();
}

}; // namespace contract::hir::optimize::detail
