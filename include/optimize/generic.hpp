#pragma once

#include "optimize/cfg.hpp"
#include "optimize/common.hpp"
#include "optimize/diff.hpp"
#include "tools/graph.hpp"
#include <unordered_map>
#include <unordered_set>

/** Implementation of generic optimizations, applicable for every IR */

#define FUNC_TEMPLATE                                         \
    template <typename FuncT, typename OpT, typename... InsT> \
        requires FuncionType<FuncT, OpT, InsT...>
#define TARGS  FuncT, OpT, InsT...
#define OPARGS OpT, InsT...

namespace optimize::generic {

/** goes throw function nodes and remove the ones unreachable fron the start */
FUNC_TEMPLATE
void remove_unreachable(cfg::Function<TARGS> &fn, Diff<OPARGS> &diff) {
    using ndata = cfg::Function<TARGS>::ndata;
    using edata = cfg::Function<TARGS>::edata;

    std::unordered_set<void *> visited;

    fn.gr.template traverse<tools::graph::DFS, tools::graph::FORWARD>(
        fn.start, [&visited](ndata &, edata &, ndata &nd, bool vis) {
            if (!vis) visited.insert((void *)&nd);
            return true;
        }
    );

    for (auto &nd : fn.gr_nodes) {
        if (!visited.contains(&nd->get_data())) fn.snap_delete_node(nd, diff);
    }
}

/** goes throw the nodes:
 * - remove label if block starts from it and has the only fallthrow input edge
 * - for node which consists from a single label:
 *   - in terms of construction such block may only have a fallthrow edge to the
 *     block starting with another label. Gather the ID of that
 *   - incomming jumps are changed to that ID
 *   - incomming fallthrow are left untouched
 *   - remove the node
 * - for the node, which consists of just label and unconditional jump to
 *   another label
 *   - gather ID of jump label
 *   - for every incomming jumps replace label ID to the gathered one
 *   - if has incomming fallthrow, remove the label. Otherwise remove the node
 * - if node ends with unconditional jump to the label that is right after the
 *   jump, remove this jump and change to fallthrow
 */
FUNC_TEMPLATE
void strip_labels(cfg::Function<TARGS> &fn, Diff<OPARGS> &diff) {
    using ndata = cfg::Function<TARGS>::ndata;
    using edata = cfg::Function<TARGS>::edata;
    using node = cfg::Function<TARGS>::node;
    using edge = cfg::Function<TARGS>::edge;

    std::unordered_map<LabelId, LabelId> aliases;

    auto optimize_single_label = [&fn, &diff, &aliases](node n) -> void {
        auto view = fn.itearte_node(n);

        // search for blocks of just one label
        if (view.size() != 1 || !is_label<OPARGS>(view[0])) return;
        LabelId cur_label = label_id<OPARGS>(view[0]);

        // if points to the end, skip this label
        node next_node = n->forward_edges()[0]->target();
        if (next_node->get_data().kind != cfg::NodeKind::Block) return;

        // if the block is a single label and CFG is valid, then the only
        // case is to fallthrow into the block starting from another label
        auto next_view = fn.itearte_node(next_node);
        if (!is_label<OPARGS>(next_view[0])) return;

        // get the label to change the jumps to
        LabelId new_label = label_id<OPARGS>(next_view[0]);
        if (auto it = aliases.find(new_label); it != aliases.end())
            new_label = it->second;

        // for each incomming connected nodes, if connected via jump replace
        // the label
        for (const edge &e : n->backward_edges()) {
            node prev_node = e->source();
            auto prev_view = fn.itearte_node(prev_node);

            OpT replace_op = prev_view[-1];

            if (!is_jump<OPARGS>(replace_op)) continue;

            switch (e->get_data().kind) {
            case edata::Always:
            case edata::True:
                set_jump<OPARGS>(replace_op, new_label, true);
                break;
            case edata::False:
                set_jump<OPARGS>(replace_op, new_label, false);
                break;
            default: continue;
            }

            diff.replace_op(
                prev_node->get_data().end_pos - 1, std::move(replace_op)
            );
        }

        aliases[cur_label] = new_label;
        fn.snap_delete_node(n, diff);
    };

    auto optimize_label_and_jump = [&fn, &diff, &aliases](node n) -> void {
        auto view = fn.itearte_node(n);

        ndata &data = n->get_data();

        // search for blocks with first label and second jump
        if (view.size() != 2) return;
        if (!is_label<OPARGS>(view[0]) || !is_uncond_jump<OPARGS>(view[1]))
            return;
        LabelId cur_label = label_id<OPARGS>(view[0]);

        // the only option is to jump to the block with label as first
        // instruction
        auto next_view = fn.itearte_node(n->forward_edges()[0]->target());
        if (!is_label<OPARGS>(next_view[0])) return;

        // get the label to change the jumps to
        LabelId new_label = label_id<OPARGS>(next_view[0]);
        if (auto it = aliases.find(new_label); it != aliases.end())
            new_label = it->second;

        // remember if block has incoming fallthrow. In this case only the label
        // of the block is to be removed
        bool has_fallthrow = false;

        // for each incomming connected nodes, if connected via jump replace
        // the label
        for (const edge &e : n->backward_edges()) {
            node prev_node = e->source();
            auto prev_view = fn.itearte_node(prev_node);

            OpT replace_op = prev_view[-1];

            if (!is_jump<OPARGS>(replace_op)) continue;

            switch (e->get_data().kind) {
            case edata::Always:
            case edata::True:
                set_jump<OPARGS>(replace_op, new_label, true);
                break;
            case edata::False:
                set_jump<OPARGS>(replace_op, new_label, false);
                break;
            case edata::FallThrow: has_fallthrow = true; break;
            default: continue;
            }

            diff.replace_op(
                prev_node->get_data().end_pos - 1, std::move(replace_op)
            );
        }

        aliases[cur_label] = new_label;
        if (!has_fallthrow) fn.snap_delete_node(n, diff);
        else diff.delete_ops(data.start_pos, data.start_pos + 1);
    };

    fn.gr.template traverse<tools::graph::DFS, tools::graph::BACKWARD>(
        fn.end,
        [&optimize_label_and_jump,
         &optimize_single_label](node, edge, node n, bool visited) {
            if (visited) return true;

            optimize_single_label(n);
            optimize_label_and_jump(n);

            return true;
        }
    );
}

}; // namespace optimize::generic

#undef FUNC_TEMPLATE