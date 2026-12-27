#include "contract/hir/optimize/algo/hoist_loop_invariants.hpp"

#include <optional>
#include <ranges>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <variant>
#include <vector>

#include "contract/hir/hir.hpp"
#include "contract/hir/optimize/detail/analysis.hpp"
#include "contract/type_info.hpp"

namespace contract::hir::optimize {

namespace {

using namespace detail;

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
    LoopInvariantHoister(OptimizeContext &ctx, FunctionData &fn) :
        ctx(ctx), unit(ctx.unit), fn(fn), address_taken(ctx.address_taken(fn)) {
    }

    bool run_once();

  private:
    using node = CFG::node;
    using ndata = CFG::ndata;
    using dom_info_t = OptimizeContext::DomInfo;
    using loop_tree_t = OptimizeContext::LoopTree;
    using loop_t = loop_tree_t::loop_t;
    using def_map_t = std::
        unordered_map<ssa_key, std::vector<operation_location>, ssa_key_hash>;

    OptimizeContext &ctx;
    TranslationUnit &unit;
    FunctionData &fn;
    const std::unordered_set<unsigned> &address_taken;

    def_map_t build_def_map(const CFG::fn_t &cfg_fn) const {
        def_map_t defs;
        const auto &ops = fn.get_ops();

        for (node block : cfg_fn.gr_nodes) {
            const ndata &data = block->get_data();
            if (data.kind != ::optimize::cfg::NodeKind::Block) continue;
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

    using block_set_t = std::unordered_set<const ndata *>;

    enum class preheader_state { Invalid, Existing, Create };

    bool resolve_loop_header(
        const loop_t &loop, node &header, unsigned &header_label
    ) const {
        const auto &ops = fn.get_ops();
        if (loop.empty()) return false;

        header = loop[0];
        const ndata &data = header->get_data();
        if (data.kind != ::optimize::cfg::NodeKind::Block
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
            if (data.kind != ::optimize::cfg::NodeKind::Block) continue;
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
        if (data.kind == ::optimize::cfg::NodeKind::Block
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
                || data.kind == ::optimize::cfg::NodeKind::Start)
                continue;
            if (data.kind != ::optimize::cfg::NodeKind::Block
                || data.end_pos == 0 || data.end_pos > ops.size())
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

        ctx.diff = std::move(diff);
        return true;
    }
};

bool LoopInvariantHoister::run_once() {
    auto &cfg_fn = ctx.cfg_for(fn);
    auto &info = ctx.dom_info(fn);
    auto &tree = ctx.loop_tree(fn);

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

} // namespace

bool HoistLoopInvariants::compute_diff(FunctionData &fn) {
    if (fn.get_ops().empty()) return false;
    return LoopInvariantHoister(ctx, fn).run_once();
}

}; // namespace contract::hir::optimize
