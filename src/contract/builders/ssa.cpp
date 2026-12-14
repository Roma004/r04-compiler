#include "contract/builders.hpp"
#include "contract/hir/operations.hpp"
#include "tools/dom_frontier.hpp"
#include "tools/graph.hpp"

#include <algorithm>
#include <cstdint>
#include <deque>
#include <functional>
#include <set>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace contract {

namespace {

using namespace hir;

bool is_variable_kind(Value::Kind kind) {
    return kind == Value::Kind::obj || kind == Value::Kind::tmp;
}

bool value_changed(const Value &old_value, const Value &new_value) {
    return old_value.id != new_value.id || old_value.kind != new_value.kind
        || old_value.version != new_value.version;
}

bool strip_op_versions(Operation &op) {
    bool changed = false;

    auto strip = [&](Value &v) {
        if (v.version != Value::no_version) {
            v.version = Value::no_version;
            changed = true;
        }
    };

    std::visit(
        [&](auto &o) {
            using T = std::decay_t<decltype(o)>;

            if constexpr (std::is_same_v<T, ops::Return>) {
                for (Value &v : o.varargs) strip(v);
            } else {
                o.for_each_arg([&](Value &v, access) { strip(v); });
                if constexpr (requires { o.varargs; }) {
                    for (Value &v : o.varargs) strip(v);
                }
            }
        },
        op.value()
    );

    return changed;
}

void transform_function(TranslationUnit &unit, FunctionData &fn) {
    const auto &ops = fn.get_ops();

    // Variables reachable through pointers are left in memory form: SSA is
    // built only for the directly addressed scalar locals.
    std::unordered_set<unsigned> address_taken;
    for (const Operation &op : ops) {
        if (op.is<ops::PtrTo>()) {
            const auto &o = op.get<ops::PtrTo>();
            if (is_variable_kind(o.src.kind)) address_taken.insert(o.src.id);
        } else if (op.is<ops::PtrToEl>()) {
            const auto &o = op.get<ops::PtrToEl>();
            if (is_variable_kind(o.arr.kind)
                && unit.value_type(o.arr).is_array(*unit.type_table)) {
                address_taken.insert(o.arr.id);
            }
        }
    }

    std::unordered_map<unsigned, Value::Kind> tracked;
    for (const Operation &op : ops) {
        if (!op.is<ops::Assign>()) continue;
        const auto &assign = op.get<ops::Assign>();
        if (!is_variable_kind(assign.dst.kind)) continue;
        if (address_taken.contains(assign.dst.id)) continue;
        if (unit.value_type(assign.dst).is_aggregate(*unit.type_table))
            continue;

        tracked.emplace(assign.dst.id, assign.dst.kind);
    }

    if (tracked.empty()) return;

    Diff diff;
    CFG cfg;
    auto &cfg_fn = cfg.add_function(fn);

    using node = CFG::node;
    using ndata = CFG::ndata;

    const auto &gr_nodes = cfg_fn.gr_nodes;
    const size_t n = gr_nodes.size() + 2;

    auto node_at = [&](size_t i) -> node {
        if (i == 0) return cfg_fn.start;
        if (i + 1 == n) return cfg_fn.end;
        return gr_nodes[i - 1];
    };

    std::unordered_map<const ndata *, size_t> index;
    index.reserve(n);
    for (size_t i = 0; i < n; ++i) index.emplace(&node_at(i)->get_data(), i);

    std::vector<bool> is_block(n, false);
    std::vector<unsigned> start_pos(n, 0);
    std::vector<unsigned> end_pos(n, 0);

    for (size_t i = 0; i < n; ++i) {
        const auto &data = node_at(i)->get_data();
        if (data.kind != optimize::cfg::NodeKind::Block) continue;
        is_block[i] = true;
        start_pos[i] = data.start_pos;
        end_pos[i] = data.end_pos;
    }

    tools::DominatiorFrontier<CFG::ndata, CFG::edata> frontier(cfg);
    frontier.rebuild(cfg_fn.start, cfg_fn.end);

    // Map every operation position to its CFG block.
    std::vector<int> block_of_pos(ops.size(), -1);
    for (size_t i = 0; i < n; ++i) {
        if (!is_block[i]) continue;
        for (unsigned pos = start_pos[i]; pos < end_pos[i]; ++pos) {
            if (pos < ops.size()) block_of_pos[pos] = static_cast<int>(i);
        }
    }

    // Definition blocks for every tracked variable.
    std::unordered_map<unsigned, std::vector<size_t>> def_blocks;
    for (unsigned pos = 0; pos < ops.size(); ++pos) {
        const Operation &op = ops[pos];
        if (!op.is<ops::Assign>()) continue;
        const auto &assign = op.get<ops::Assign>();
        if (!is_variable_kind(assign.dst.kind)) continue;
        if (!tracked.contains(assign.dst.id)) continue;
        const int block = block_of_pos[pos];
        if (block >= 0)
            def_blocks[assign.dst.id].push_back(static_cast<size_t>(block));
    }

    // Iterated dominance frontier: place phi nodes for every variable in
    // the dominance frontier of its definitions.
    std::vector<std::vector<unsigned>> phi_vars(n);
    std::vector<std::unordered_set<unsigned>> phi_set(n);
    std::deque<std::pair<unsigned, size_t>> work;
    std::set<std::pair<unsigned, size_t>> queued;

    auto push_work = [&](unsigned id, size_t block) {
        if (queued.emplace(id, block).second) work.emplace_back(id, block);
    };

    for (const auto &[id, blocks] : def_blocks) {
        for (size_t block : blocks) push_work(id, block);
    }

    while (!work.empty()) {
        const auto [id, block] = work.front();
        work.pop_front();

        const auto &df = frontier.get(node_at(block));
        for (node fnode : df) {
            auto it = index.find(&fnode->get_data());
            if (it == index.end()) continue;
            const size_t fblock = it->second;
            if (!is_block[fblock]) continue;

            if (phi_set[fblock].insert(id).second) {
                auto phi_it = std::ranges::upper_bound(phi_vars[fblock], id);
                if (phi_it == phi_vars[fblock].end() || *phi_it != id) {
                    phi_vars[fblock].insert(phi_it, id);
                    push_work(id, fblock);
                }
            }
        }
    }

    struct phi_info {
        unsigned var_id = 0;
        Value dst;
        std::vector<Value> operands;
    };

    std::vector<std::vector<phi_info>> phis(n);
    for (size_t i = 0; i < n; ++i) {
        if (!is_block[i]) continue;
        for (unsigned id : phi_vars[i]) {
            phi_info info;
            info.var_id = id;
            info.dst = Value{id, Value::no_version, tracked.at(id)};

            const size_t preds = node_at(i)->backward_edges().size();
            info.operands.assign(
                preds, Value{id, Value::no_version, tracked.at(id)}
            );
            phis[i].push_back(std::move(info));
        }
    }

    std::unordered_map<unsigned, Value> current;
    for (const auto &[id, kind] : tracked)
        current.emplace(id, Value{id, Value::no_version, kind});

    std::unordered_map<unsigned, uint16_t> versions;
    auto next_version = [&](unsigned id) {
        const uint16_t version = ++versions[id];
        return Value{id, version, tracked.at(id)};
    };

    auto rename_read = [&](Value &v) {
        if (!is_variable_kind(v.kind)) return false;
        if (!tracked.contains(v.id)) return false;

        const Value replacement = current.at(v.id);
        const bool result = value_changed(v, replacement);
        v = replacement;
        return result;
    };

    std::function<void(size_t)> rename_block;
    rename_block = [&](size_t block) {
        node nd = node_at(block);

        // Changes to `current` that must be undone on leaving this block.
        std::vector<std::pair<unsigned, Value>> changes;
        auto set_current = [&](unsigned id, Value value) {
            changes.emplace_back(id, current.at(id));
            current[id] = value;
        };

        for (auto &phi : phis[block]) {
            Value dst = next_version(phi.var_id);
            phi.dst = dst;
            set_current(phi.var_id, dst);
        }

        if (is_block[block]) {
            for (unsigned pos = start_pos[block]; pos < end_pos[block]; ++pos) {
                Operation op = ops[pos];
                bool op_changed = false;

                std::visit(
                    [&](auto &o) {
                        using T = std::decay_t<decltype(o)>;

                        if constexpr (std::is_same_v<T, ops::Return>) {
                            for (Value &v : o.varargs)
                                op_changed |= rename_read(v);
                        } else if constexpr (std::is_same_v<T, ops::Assign>) {
                            const bool dst_tracked =
                                is_variable_kind(o.dst.kind)
                                && tracked.contains(o.dst.id);

                            op_changed |= rename_read(o.src);
                            if (dst_tracked) {
                                const unsigned id = o.dst.id;
                                Value dst = next_version(id);
                                o.dst = dst;
                                set_current(id, dst);
                                op_changed = true;
                            }
                        } else {
                            o.for_each_arg([&](Value &v, access acc) {
                                if (acc == access::read)
                                    op_changed |= rename_read(v);
                            });
                            if constexpr (requires { o.varargs; }) {
                                for (Value &v : o.varargs)
                                    op_changed |= rename_read(v);
                            }
                        }
                    },
                    op.value()
                );

                if (op_changed) diff.replace_op(pos, std::move(op));
            }
        }

        // Fill operands of successor phis with the versions active at the
        // end of this block.
        for (auto e : nd->forward_edges()) {
            node succ = e->target();
            auto it = index.find(&succ->get_data());
            if (it == index.end()) continue;
            const size_t succ_block = it->second;
            if (!is_block[succ_block]) continue;

            size_t pred_index = 0;
            for (auto be : succ->backward_edges()) {
                if (be->source() == nd) {
                    for (auto &phi : phis[succ_block])
                        phi.operands[pred_index] = current.at(phi.var_id);
                }
                ++pred_index;
            }
        }

        for (node child : frontier.get_children(nd)) {
            auto it = index.find(&child->get_data());
            if (it != index.end()) rename_block(it->second);
        }

        for (auto it = changes.rbegin(); it != changes.rend(); ++it)
            current[it->first] = it->second;
    };

    rename_block(0);

    // Insert phi nodes right after the block label (or at the start of a
    // block without one).
    for (size_t i = 0; i < n; ++i) {
        if (!is_block[i] || phis[i].empty()) continue;

        unsigned pos = start_pos[i];
        if (pos < ops.size() && ops[pos].is<ops::Label>()) ++pos;

        for (auto &phi : phis[i]) {
            ops::Phi op;
            op.dst = phi.dst;
            op.varargs = std::move(phi.operands);
            diff.insert_op(pos, Operation{.op = std::move(op)});
        }
    }

    if (!diff.empty()) diff.apply(fn);
}

} // namespace

void transform_ssa(TranslationUnit &unit) {
    for (auto &fn : unit.functions) transform_function(unit, fn);
}

void destroy_ssa(TranslationUnit &unit) {
    for (auto &fn : unit.functions) {
        Diff diff;
        const auto &ops = fn.get_ops();

        for (unsigned pos = 0; pos < ops.size(); ++pos) {
            if (ops[pos].is<ops::Phi>()) {
                diff.delete_ops(pos, pos + 1);
                continue;
            }

            Operation op = ops[pos];
            if (strip_op_versions(op)) diff.replace_op(pos, std::move(op));
        }

        if (!diff.empty()) diff.apply(fn);
    }
}

} // namespace contract
