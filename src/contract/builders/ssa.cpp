#include "contract/builders.hpp"
#include "contract/hir/operations.hpp"
#include "tools/dominators.hpp"

#include <algorithm>
#include <cstdint>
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

class SsaBuilder {
  public:
    SsaBuilder(TranslationUnit &unit, FunctionData &fn) :
        unit(unit), fn(fn), ops(fn.get_ops()) {}

    void run() {
        collect_vars();
        if (vars.empty()) return;

        CFG cfg;
        auto &cfg_fn = cfg.add_function(fn);

        dom_info_t info(cfg);
        info.rebuild(cfg_fn.start, cfg_fn.end);

        dom_tree_t tree(cfg, info);
        tree.rebuild(cfg_fn.start, cfg_fn.end);

        build_blocks(info);
        collect_def_blocks();

        {
            dom_frontier_t frontier(cfg, info);
            frontier.rebuild(cfg_fn.start, cfg_fn.end);
            place_phis(frontier);
        }

        prepare_phis();
        rename_node(cfg_fn.start, tree);
        insert_phis();
    }

  private:
    using node = CFG::node;
    using ndata = CFG::ndata;
    using dom_info_t = tools::DomInfo<ndata, CFG::edata>;
    using dom_tree_t = tools::DomTree<ndata, CFG::edata>;
    using dom_frontier_t = tools::DomFrontier<ndata, CFG::edata>;

    struct var_state;
    struct phi_info {
        var_state *var = nullptr;
        Value dst;
        std::vector<Value> operands;
    };
    struct block_state {
        node nd = {};
        std::vector<phi_info> phis;
    };
    struct var_state {
        unsigned id = 0;
        Value current;
        uint16_t version = 0;
        std::vector<block_state *> def_blocks;
    };

    static bool is_block(node nd) {
        return nd->get_data().kind == ::optimize::cfg::NodeKind::Block;
    }

    // Variables reachable through pointers are left in memory form: SSA is
    // built only for the directly addressed scalar locals.
    void collect_vars() {
        std::unordered_set<unsigned> address_taken;
        size_t assign_count = 0;
        for (const Operation &op : ops) {
            if (op.is<ops::PtrTo>()) {
                const auto &o = op.get<ops::PtrTo>();
                if (is_variable_kind(o.src.kind))
                    address_taken.insert(o.src.id);
            } else if (op.is<ops::PtrToEl>()) {
                const auto &o = op.get<ops::PtrToEl>();
                if (is_variable_kind(o.arr.kind)
                    && unit.value_type(o.arr).is_array(*unit.type_table)) {
                    address_taken.insert(o.arr.id);
                }
            } else if (op.is<ops::Assign>()) {
                ++assign_count;
            }
        }

        vars.reserve(assign_count);
        for (const Operation &op : ops) {
            if (!op.is<ops::Assign>()) continue;
            const auto &assign = op.get<ops::Assign>();
            if (!is_variable_kind(assign.dst.kind)) continue;
            if (address_taken.contains(assign.dst.id)) continue;
            if (unit.value_type(assign.dst).is_aggregate(*unit.type_table))
                continue;

            var_state state;
            state.id = assign.dst.id;
            state.current =
                Value{assign.dst.id, Value::no_version, assign.dst.kind};
            vars.emplace(assign.dst.id, std::move(state));
        }
    }

    void build_blocks(const dom_info_t &info) {
        blocks.reserve(info.nodes().size());
        for (node nd : info.nodes()) {
            if (is_block(nd)) blocks.push_back(block_state{.nd = nd});
        }

        std::ranges::sort(
            blocks, [](const block_state &a, const block_state &b) {
                return a.nd->get_data().start_pos < b.nd->get_data().start_pos;
            }
        );

        block_index.reserve(blocks.size());
        for (block_state &block : blocks)
            block_index.emplace(&block.nd->get_data(), &block);
    }

    block_state *find_block(node nd) {
        auto it = block_index.find(&nd->get_data());
        if (it == block_index.end()) return nullptr;
        return it->second;
    }

    // Definition blocks for every tracked variable.
    void collect_def_blocks() {
        for (block_state &block : blocks) {
            const auto &data = block.nd->get_data();
            for (unsigned pos = data.start_pos;
                 pos < data.end_pos && pos < ops.size();
                 ++pos) {
                const Operation &op = ops[pos];
                if (!op.is<ops::Assign>()) continue;
                const auto &assign = op.get<ops::Assign>();
                if (!is_variable_kind(assign.dst.kind)) continue;
                auto it = vars.find(assign.dst.id);
                if (it == vars.end()) continue;

                auto &defs = it->second.def_blocks;
                if (defs.empty() || defs.back() != &block)
                    defs.push_back(&block);
            }
        }
    }

    // Iterated dominance frontier: place phi nodes for every variable in
    // the dominance frontier of its definitions.
    void place_phis(const dom_frontier_t &frontier) {
        std::vector<std::pair<var_state *, block_state *>> work;
        for (auto &entry : vars) {
            var_state &var = entry.second;
            for (block_state *block : var.def_blocks)
                work.emplace_back(&var, block);
        }

        while (!work.empty()) {
            const auto [var, block] = work.back();
            work.pop_back();

            for (node fnode : frontier.frontier(block->nd)) {
                block_state *target = find_block(fnode);
                if (target == nullptr) continue;

                auto &phis = target->phis;
                auto pos = std::lower_bound(
                    phis.begin(),
                    phis.end(),
                    var->id,
                    [](const phi_info &phi, unsigned id) {
                        return phi.var->id < id;
                    }
                );
                if (pos != phis.end() && pos->var->id == var->id) continue;

                phis.insert(
                    pos,
                    phi_info{
                        .var = var,
                        .dst =
                            Value{var->id, Value::no_version, var->current.kind}
                    }
                );
                work.emplace_back(var, target);
            }
        }

        // The definition blocks are no longer needed after placing the phis.
        for (auto &entry : vars)
            std::vector<block_state *>().swap(entry.second.def_blocks);
    }

    void prepare_phis() {
        for (block_state &block : blocks) {
            if (block.phis.empty()) continue;

            const size_t preds = block.nd->backward_edges().size();
            for (phi_info &phi : block.phis)
                phi.operands.assign(preds, phi.var->current);
        }
    }

    Value next_version(var_state &var) {
        const uint16_t version = ++var.version;
        return Value{var.id, version, var.current.kind};
    }

    void set_current(var_state &var, Value value) {
        changes.emplace_back(&var, var.current);
        var.current = value;
    }

    void restore_changes(size_t mark) {
        while (changes.size() > mark) {
            auto [var, value] = changes.back();
            changes.pop_back();
            var->current = value;
        }
    }

    void rename_read(Value &v) {
        if (!is_variable_kind(v.kind)) return;

        auto it = vars.find(v.id);
        if (it == vars.end()) return;

        if (value_changed(v, it->second.current)) v = it->second.current;
    }

    void rename_operation(Operation &op) {
        std::visit(
            [this](auto &o) {
                using T = std::decay_t<decltype(o)>;

                if constexpr (std::is_same_v<T, ops::Return>) {
                    for (Value &v : o.varargs) rename_read(v);
                } else if constexpr (std::is_same_v<T, ops::Assign>) {
                    rename_read(o.src);
                    if (!is_variable_kind(o.dst.kind)) return;

                    auto it = vars.find(o.dst.id);
                    if (it == vars.end()) return;

                    Value dst = next_version(it->second);
                    o.dst = dst;
                    set_current(it->second, dst);
                } else {
                    o.for_each_arg([this](Value &v, access acc) {
                        if (acc == access::read) rename_read(v);
                    });
                    if constexpr (requires { o.varargs; }) {
                        for (Value &v : o.varargs) rename_read(v);
                    }
                }
            },
            op.value()
        );
    }

    // Fill operands of successor phis with the versions active at the end
    // of this node.
    void fill_successor_phis(node nd) {
        for (auto edge : nd->forward_edges()) {
            node succ = edge->target();
            block_state *block = find_block(succ);
            if (block == nullptr || block->phis.empty()) continue;

            size_t pred_index = 0;
            for (auto back : succ->backward_edges()) {
                if (back->source() == nd) {
                    for (phi_info &phi : block->phis)
                        phi.operands[pred_index] = phi.var->current;
                    break;
                }
                ++pred_index;
            }
        }
    }

    void rename_node(node nd, const dom_tree_t &tree) {
        const size_t mark = changes.size();

        if (block_state *block = find_block(nd)) {
            for (phi_info &phi : block->phis) {
                Value dst = next_version(*phi.var);
                phi.dst = dst;
                set_current(*phi.var, dst);
            }

            const auto &data = nd->get_data();
            for (unsigned pos = data.start_pos;
                 pos < data.end_pos && pos < ops.size();
                 ++pos) {
                rename_operation(ops[pos]);
            }
        }

        fill_successor_phis(nd);

        for (node child : tree.children(nd)) rename_node(child, tree);

        restore_changes(mark);
    }

    // Insert phi nodes right after the block label (or at the start of a
    // block without one).
    void insert_phis() {
        Diff diff;
        for (block_state &block : blocks) {
            if (block.phis.empty()) continue;

            unsigned pos = block.nd->get_data().start_pos;
            if (pos < ops.size() && ops[pos].is<ops::Label>()) ++pos;

            for (phi_info &phi : block.phis) {
                ops::Phi op;
                op.dst = phi.dst;
                op.varargs = std::move(phi.operands);
                diff.insert_op(pos, Operation{.op = std::move(op)});
            }
        }

        if (!diff.empty()) diff.apply(fn);
    }

    TranslationUnit &unit;
    FunctionData &fn;
    std::vector<Operation> &ops;

    std::unordered_map<unsigned, var_state> vars;
    std::vector<block_state> blocks;
    std::unordered_map<const ndata *, block_state *> block_index;
    std::vector<std::pair<var_state *, Value>> changes;
};

void transform_function(TranslationUnit &unit, FunctionData &fn) {
    SsaBuilder(unit, fn).run();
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
