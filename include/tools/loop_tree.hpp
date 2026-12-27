#pragma once

#include <cstddef>
#include <unordered_map>
#include <utility>
#include <vector>

#include "tools/dominators.hpp"
#include "tools/graph.hpp"
#include "tools/macro_template.hpp"
#include "tools/tree.hpp"

namespace tools {

namespace loop_tree_detail {

inline constexpr size_t no_header = static_cast<size_t>(-1);

template <NodeCtx node_data, EdgeCtx edge_data>
using node_iter_t = typename orgraph_t<node_data, edge_data>::node_iter;

template <NodeCtx node_data, EdgeCtx edge_data>
using region_nodes_t = std::vector<node_iter_t<node_data, edge_data>>;

template <NodeCtx node_data, EdgeCtx edge_data>
using index_t = std::unordered_map<node_data *, size_t>;

template <NodeCtx node_data, EdgeCtx edge_data> struct natural_loop {
    size_t header;
    size_t size;
    std::vector<bool> mask;
};

} // namespace loop_tree_detail

/**
 * @brief Loop tree of the region between two nodes of an arbitrary graph.
 *
 * The tree is built from natural loops of the region. A loop is a child of
 * the smallest loop that contains it; top-level loops are children of the
 * artificial root. The root node has empty data.
 *
 * Every node of the tree stores the nodes of its loop:
 * - `data[0]` is always the loop header, i.e. the entry point of the loop;
 * - the remaining elements are the other nodes of the loop.
 *
 * Tree edges do not carry any information (`empty`).
 *
 * The region is defined by `start` and `end` the same way as for DomInfo:
 * `start` is the entry of the region, `end` is its exit. Dominators are not
 * calculated by this class: a DomInfo from `tools/dominators.hpp`, already
 * rebuilt for the same region, is accepted by reference. The graph is assumed
 * to be reducible: all its loops are natural and do not overlap, otherwise
 * the behavior is the caller's problem.
 *
 * @tparam node_data  Type of the node payload of the source graph
 * @tparam edge_data  Type of the edge payload of the source graph
 */
template <NodeCtx node_data, EdgeCtx edge_data>
class LoopTree :
    public tree_t<
        std::vector<typename orgraph_t<node_data, edge_data>::node_iter>,
        empty> {
  public:
    using graph_t = orgraph_t<node_data, edge_data>;
    using graph_node_iter = typename graph_t::node_iter;
    using graph_edge_iter = typename graph_t::edge_iter;
    using graph_const_node_iter = typename graph_t::const_node_iter;
    using graph_const_edge_iter = typename graph_t::const_edge_iter;

    using info_t = DomInfo<node_data, edge_data>;

    /// Data stored in a node of the loop tree: the nodes of the loop
    using loop_t = std::vector<graph_node_iter>;

    using base_t = tree_t<loop_t, empty>;
    using tree_node_iter = typename base_t::node_iter;
    using tree_edge_iter = typename base_t::edge_iter;
    using tree_const_node_iter = typename base_t::const_node_iter;
    using tree_const_edge_iter = typename base_t::const_edge_iter;

    /**
     * @brief Creates an empty loop tree bound to @p graph and @p info
     *
     * Neither @p graph nor @p info is owned; both must outlive the tree.
     * @p info must already be rebuilt for the region being processed.
     */
    LoopTree(graph_t &graph, const info_t &info) noexcept :
        graph(graph), info(info) {}

    /**
     * @brief Creates the loop tree and builds it for the region `start`..`end`
     *
     * @p info must already be rebuilt for the same region.
     */
    LoopTree(
        graph_t &graph,
        const info_t &info,
        graph_node_iter start,
        graph_node_iter end
    ) : graph(graph), info(info) {
        rebuild(start, end);
    }

    /**
     * @brief Rebuilds the loop tree for the region `start`..`end`
     *
     * The previous contents of the tree are discarded. Dominators are taken
     * from the external DomInfo, it is not rebuilt here. The graph is assumed
     * to be reducible: all its loops are natural and do not overlap.
     */
    void rebuild(graph_node_iter start, graph_node_iter end);

    /** @brief Clears the tree */
    void clear() noexcept;

    graph_t &get_graph() noexcept { return graph; }
    const graph_t &get_graph() const noexcept { return graph; }

  private:
    static node_data *key_of(graph_node_iter node) noexcept {
        return &node->get_data();
    }

    graph_t &graph;
    const info_t &info;
};

namespace loop_tree_detail {

/**
 * @brief Maps every node of the region to its position in the region list
 */
template <NodeCtx node_data, EdgeCtx edge_data>
index_t<node_data, edge_data>
build_index(const region_nodes_t<node_data, edge_data> &nodes) {
    index_t<node_data, edge_data> index;
    index.reserve(nodes.size());
    for (size_t i = 0; i < nodes.size(); ++i) {
        index.emplace(&nodes[i]->get_data(), i);
    }
    return index;
}

/**
 * @brief Collects natural loops of the region
 *
 * The loops are returned in the order their back edges are found. Back edges
 * with the same header are merged into one loop.
 */
template <NodeCtx node_data, EdgeCtx edge_data>
std::vector<natural_loop<node_data, edge_data>> find_natural_loops(
    const region_nodes_t<node_data, edge_data> &nodes,
    const index_t<node_data, edge_data> &index,
    const DomInfo<node_data, edge_data> &info
) {
    using natural_loop_t = natural_loop<node_data, edge_data>;

    const size_t n = nodes.size();

    std::vector<natural_loop_t> loops;
    std::vector<size_t> header_to_loop(n, no_header);
    std::vector<size_t> stack;

    for (size_t u = 0; u < n; ++u) {
        for (auto edge : nodes[u]->forward_edges()) {
            auto target = index.find(&edge->target()->get_data());
            if (target == index.end()) continue;

            const size_t v = target->second;
            // Back edge: the target dominates the source
            if (!info.dominates(nodes[v], nodes[u])) continue;

            size_t loop_idx = header_to_loop[v];
            if (loop_idx == no_header) {
                loop_idx = loops.size();
                header_to_loop[v] = loop_idx;
                loops.push_back({v, 1, std::vector<bool>(n, false)});
                loops[loop_idx].mask[v] = true;
            }

            natural_loop_t &loop = loops[loop_idx];
            // The node is already in the loop, so all the nodes that can
            // reach it without passing the header were collected already
            if (loop.mask[u]) continue;
            if (u != v) {
                loop.mask[u] = true;
                ++loop.size;
            }

            stack.clear();
            stack.push_back(u);
            while (!stack.empty()) {
                const size_t cur = stack.back();
                stack.pop_back();

                for (auto back : nodes[cur]->backward_edges()) {
                    auto pred = index.find(&back->source()->get_data());
                    if (pred == index.end()) continue;
                    const size_t p = pred->second;
                    if (p == v || loop.mask[p]) continue;
                    loop.mask[p] = true;
                    ++loop.size;
                    stack.push_back(p);
                }
            }
        }
    }

    return loops;
}

/**
 * @brief Finds the parent loop of every loop
 *
 * The parent of a loop is the smallest loop that strictly contains it.
 * Loops without a parent have @ref no_header as their parent.
 */
template <NodeCtx node_data, EdgeCtx edge_data>
std::vector<size_t> find_loop_parents(
    const std::vector<natural_loop<node_data, edge_data>> &loops
) {
    std::vector<size_t> parent(loops.size(), no_header);

    for (size_t i = 0; i < loops.size(); ++i) {
        size_t best_size = 0;
        for (size_t j = 0; j < loops.size(); ++j) {
            if (i == j) continue;
            if (!loops[j].mask[loops[i].header]) continue;

            if (parent[i] == no_header || loops[j].size < best_size) {
                parent[i] = j;
                best_size = loops[j].size;
            }
        }
    }

    return parent;
}

/**
 * @brief Builds the tree node data of a loop
 *
 * The header goes first, the rest of the nodes keep the region order. The
 * loop mask is released right after the data is built.
 */
template <NodeCtx node_data, EdgeCtx edge_data>
region_nodes_t<node_data, edge_data> make_loop_data(
    const region_nodes_t<node_data, edge_data> &nodes,
    natural_loop<node_data, edge_data> &loop
) {
    region_nodes_t<node_data, edge_data> data;
    data.reserve(loop.size);
    data.push_back(nodes[loop.header]);

    for (size_t k = 0; k < nodes.size(); ++k) {
        if (k != loop.header && loop.mask[k]) data.push_back(nodes[k]);
    }

    std::vector<bool>().swap(loop.mask);
    return data;
}

} // namespace loop_tree_detail

template <NodeCtx node_data, EdgeCtx edge_data>
void LoopTree<node_data, edge_data>::clear() noexcept {
    if (this->size() != 0) this->erase_subtree(this->get_root());
}

template <NodeCtx node_data, EdgeCtx edge_data>
void LoopTree<node_data, edge_data>::rebuild(
    graph_node_iter start, graph_node_iter end
) {
    clear();

    const std::vector<graph_node_iter> &nodes = info.nodes();
    const size_t n = nodes.size();

    DEBUG_ASSERT_FORMAT(
        !nodes.empty() && nodes.front() == start,
        "the dominator info was not built for the requested start node {}",
        *start
    );
    if (n == 0) return;

    auto index = loop_tree_detail::build_index<node_data, edge_data>(nodes);

    DEBUG_ASSERT_FORMAT(
        index.count(key_of(end)) != 0,
        "end node {} is not in the region of start node {}",
        *end,
        *start
    );

    auto loops = loop_tree_detail::find_natural_loops<node_data, edge_data>(
        nodes, index, info
    );
    auto parent =
        loop_tree_detail::find_loop_parents<node_data, edge_data>(loops);

    // The artificial root only links the top-level loops
    tree_node_iter root = this->emplace_node(loop_t{});
    this->set_root(root);

    std::vector<tree_node_iter> loop_nodes(loops.size());
    for (size_t i = 0; i < loops.size(); ++i) {
        loop_t data = loop_tree_detail::make_loop_data<node_data, edge_data>(
            nodes, loops[i]
        );
        loop_nodes[i] = this->emplace_node(std::move(data));
    }

    for (size_t i = 0; i < loops.size(); ++i) {
        tree_node_iter parent_node = parent[i] != loop_tree_detail::no_header
                                       ? loop_nodes[parent[i]]
                                       : root;
        this->emplace_edge(parent_node, loop_nodes[i]);
    }
}

} // namespace tools
