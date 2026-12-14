#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "tools/graph.hpp"
#include "tools/macro_template.hpp"

namespace tools {

/**
 * @brief Calculates dominance frontiers for a region of an oriented graph.
 *
 * The region is defined by two nodes: `start` (entry) and `end` (exit).
 * `start` must not have incoming edges, `end` must not have outgoing edges,
 * and every node reachable from `start` must be able to reach `end`.
 *
 * For every reachable node the frontier is stored in a table keyed by the
 * pointer to the node's data. Since `blocklist` never moves its elements,
 * such pointers remain stable for the lifetime of the node.
 *
 * @tparam node_data  Type of the node payload
 * @tparam edge_data  Type of the edge payload
 */
template <NodeCtx node_data, EdgeCtx edge_data> class DominatiorFrontier {
  public:
    using graph_t = orgraph_t<node_data, edge_data>;
    using node_iter = typename graph_t::node_iter;
    using edge_iter = typename graph_t::edge_iter;
    using const_node_iter = typename graph_t::const_node_iter;
    using const_edge_iter = typename graph_t::const_edge_iter;
    using frontier_t = std::vector<node_iter>;

    /**
     * @brief Creates a dominance frontier calculator bound to @p graph
     */
    explicit DominatiorFrontier(graph_t &graph) noexcept;

    /**
     * @brief Recomputes dominance frontiers for the region `start`..`end`
     *
     * The previous table contents are discarded. Nodes not reachable from
     * `start` do not participate in the calculation.
     *
     * In debug builds verifies that:
     * - `start` has no incoming edges;
     * - `end` has no outgoing edges;
     * - `end` is reachable from `start`;
     * - every node reachable from `start` can reach `end`.
     */
    void rebuild(node_iter start, node_iter end);

    /** @brief Clears the whole dominance frontier table */
    void clear() noexcept;

    /**
     * @brief Clears the table only for nodes lying between @p start and
     *        @p end (reachable from @p start and able to reach @p end)
     */
    void clear(node_iter start, node_iter end);

    /**
     * @brief Returns the dominance frontier of the node
     *
     * If the node is absent from the table, an empty frontier is returned.
     */
    const frontier_t &get(node_iter node) const noexcept;
    const frontier_t &get(const_node_iter node) const noexcept;

    /** @brief Alias of get() */
    const frontier_t &frontier(node_iter node) const noexcept {
        return get(node);
    }

    /** @brief Alias of get() */
    const frontier_t &frontier(const_node_iter node) const noexcept {
        return get(node);
    }

    /** @brief Alias of get() */
    const frontier_t &get_frontier(node_iter node) const noexcept {
        return get(node);
    }

    /** @brief Alias of get() */
    const frontier_t &get_frontier(const_node_iter node) const noexcept {
        return get(node);
    }

    /**
     * @brief Returns the children of the node in the dominator tree
     *
     * If the node is absent from the table, an empty list is returned.
     */
    const frontier_t &get_children(node_iter node) const noexcept;
    const frontier_t &get_children(const_node_iter node) const noexcept;

    /**
     * @brief Returns the immediate dominator of the node
     *
     * Returns std::nullopt for the start node and for nodes that do not
     * participate in the calculation.
     */
    std::optional<node_iter> get_idom(node_iter node) const noexcept;

  private:
    static node_data *key_of(node_iter node) noexcept {
        return &node->get_data();
    }

    static node_data *key_of(const_node_iter node) noexcept {
        return const_cast<node_data *>(&node->get_data());
    }

    static const frontier_t &empty_frontier() noexcept {
        static const frontier_t empty{};
        return empty;
    }

    graph_t &graph;
    std::unordered_map<node_data *, frontier_t> table;
    std::unordered_map<node_data *, frontier_t> children_table;
    std::unordered_map<node_data *, node_iter> idom_table;
};

#define DOM_FRONTIER_TEMPLATE template <NodeCtx node_data, EdgeCtx edge_data>
#define DOM_FRONTIER          DominatiorFrontier<node_data, edge_data>

DOM_FRONTIER_TEMPLATE
DOM_FRONTIER::DominatiorFrontier(graph_t &graph) noexcept : graph(graph) {}

DOM_FRONTIER_TEMPLATE
void DOM_FRONTIER::clear() noexcept {
    table.clear();
    children_table.clear();
    idom_table.clear();
}

DOM_FRONTIER_TEMPLATE
void DOM_FRONTIER::clear(node_iter start, node_iter end) {
    if (table.empty()) return;

    std::unordered_set<node_data *> from_start;
    from_start.insert(key_of(start));
    graph.template traverse<graph::DFS, graph::FORWARD>(
        start,
        [&from_start](node_iter, edge_iter, node_iter target, bool is_visited) {
            if (!is_visited) from_start.insert(key_of(target));
            return true;
        }
    );

    std::unordered_set<node_data *> to_end;
    to_end.insert(key_of(end));
    graph.template traverse<graph::DFS, graph::BACKWARD>(
        end,
        [&to_end](node_iter, edge_iter, node_iter source, bool is_visited) {
            if (!is_visited) to_end.insert(key_of(source));
            return true;
        }
    );

    for (node_data *key : from_start) {
        if (to_end.find(key) == to_end.end()) continue;
        table.erase(key);
        children_table.erase(key);
        idom_table.erase(key);
    }
}

DOM_FRONTIER_TEMPLATE
const typename DOM_FRONTIER::frontier_t &
DOM_FRONTIER::get(node_iter node) const noexcept {
    auto it = table.find(key_of(node));
    if (it == table.end()) return empty_frontier();
    return it->second;
}

DOM_FRONTIER_TEMPLATE
const typename DOM_FRONTIER::frontier_t &
DOM_FRONTIER::get(const_node_iter node) const noexcept {
    auto it = table.find(key_of(node));
    if (it == table.end()) return empty_frontier();
    return it->second;
}

DOM_FRONTIER_TEMPLATE
const typename DOM_FRONTIER::frontier_t &
DOM_FRONTIER::get_children(node_iter node) const noexcept {
    auto it = children_table.find(key_of(node));
    if (it == children_table.end()) return empty_frontier();
    return it->second;
}

DOM_FRONTIER_TEMPLATE
const typename DOM_FRONTIER::frontier_t &
DOM_FRONTIER::get_children(const_node_iter node) const noexcept {
    auto it = children_table.find(key_of(node));
    if (it == children_table.end()) return empty_frontier();
    return it->second;
}

DOM_FRONTIER_TEMPLATE
std::optional<typename DOM_FRONTIER::node_iter>
DOM_FRONTIER::get_idom(node_iter node) const noexcept {
    auto it = idom_table.find(key_of(node));
    if (it == idom_table.end()) return std::nullopt;
    return it->second;
}

DOM_FRONTIER_TEMPLATE
void DOM_FRONTIER::rebuild(node_iter start, node_iter end) {
    clear();

    DEBUG_ASSERT_FORMAT(
        start->backward_edges().empty(),
        "start node {} has incoming edges",
        *start
    );
    DEBUG_ASSERT_FORMAT(
        end->forward_edges().empty(), "end node {} has outgoing edges", *end
    );

    // Collect all nodes reachable from `start` and map each node to its
    // position in the collected list.
    std::vector<node_iter> nodes;
    std::unordered_map<node_data *, size_t> index;

    nodes.push_back(start);
    index.emplace(key_of(start), 0);
    graph.template traverse<graph::BFS, graph::FORWARD>(
        start,
        [&nodes,
         &index](node_iter, edge_iter, node_iter target, bool is_visited) {
            if (!is_visited) {
                index.emplace(key_of(target), nodes.size());
                nodes.push_back(target);
            }
            return true;
        }
    );

    for (node_iter node : nodes) {
        if (node != end) {
            DEBUG_ASSERT_FORMAT(
                !node->forward_edges().empty(),
                "node {} has no outgoing edges and is not the end node",
                *node
            );
        }
    }

    DEBUG_ASSERT_FORMAT(
        index.find(key_of(end)) != index.end(),
        "end node {} is unreachable from start node {}",
        *end,
        *start
    );

    const size_t n = nodes.size();
    const size_t words = (n + 63) / 64;
    const uint64_t last_mask =
        (n % 64 == 0) ? ~uint64_t{0} : ((uint64_t{1} << (n % 64)) - 1);

    using bits_t = std::vector<uint64_t>;

    auto full_bits = [words, last_mask]() {
        bits_t result(words, ~uint64_t{0});
        if (!result.empty()) result.back() = last_mask;
        return result;
    };

    auto set_bit = [](bits_t &bits, size_t idx) noexcept {
        bits[idx / 64] |= uint64_t{1} << (idx % 64);
    };

    auto test_bit = [](const bits_t &bits, size_t idx) noexcept {
        return ((bits[idx / 64] >> (idx % 64)) & 1) != 0;
    };

    // Dominator sets: dom[i] contains indices of all nodes dominating node i
    std::vector<bits_t> dom(n, full_bits());
    dom[0] = bits_t(words, 0);
    set_bit(dom[0], 0);

    bits_t next;
    next.reserve(words);
    bool changed = true;
    while (changed) {
        changed = false;
        for (size_t i = 1; i < n; ++i) {
            next.assign(words, ~uint64_t{0});
            if (words != 0) next.back() = last_mask;

            bool has_pred = false;
            for (auto edge : nodes[i]->backward_edges()) {
                auto pit = index.find(key_of(edge->source()));
                if (pit == index.end()) continue;
                has_pred = true;
                const bits_t &pred_dom = dom[pit->second];
                for (size_t w = 0; w < words; ++w) next[w] &= pred_dom[w];
            }
            DEBUG_ASSERT(has_pred);
            if (!has_pred) next.assign(words, 0);

            set_bit(next, i);
            if (next != dom[i]) {
                dom[i] = next;
                changed = true;
            }
        }
    }

    auto bits_count = [](const bits_t &bits) noexcept {
        size_t count = 0;
        for (uint64_t word : bits)
            count += static_cast<size_t>(__builtin_popcountll(word));
        return count;
    };

    // Immediate dominators and the dominator tree.
    std::vector<int> idom(n, -1);
    for (size_t i = 1; i < n; ++i) {
        int best = -1;
        size_t best_count = 0;
        for (size_t j = 0; j < n; ++j) {
            if (j == i || !test_bit(dom[i], j)) continue;
            const size_t count = bits_count(dom[j]);
            if (best == -1 || count > best_count) {
                best = static_cast<int>(j);
                best_count = count;
            }
        }
        idom[i] = best;
    }

    std::vector<frontier_t> children(n);
    idom_table.reserve(n);
    children_table.reserve(n);

    for (size_t i = 1; i < n; ++i) {
        if (idom[i] < 0) continue;
        const size_t parent = static_cast<size_t>(idom[i]);
        children[parent].push_back(nodes[i]);
        idom_table.emplace(key_of(nodes[i]), nodes[parent]);
    }

    for (size_t i = 0; i < n; ++i) {
        if (!children[i].empty())
            children_table.emplace(key_of(nodes[i]), std::move(children[i]));
    }

    // Dominance frontier:
    // x is in DF(y) if there is an edge p -> x such that y dominates p and
    // y does not strictly dominate x.
    std::vector<bits_t> df(n, bits_t(words, 0));

    for (size_t x = 0; x < n; ++x) {
        for (auto edge : nodes[x]->backward_edges()) {
            auto pit = index.find(key_of(edge->source()));
            if (pit == index.end()) continue;
            const bits_t &pred_dom = dom[pit->second];

            for (size_t w = 0; w < words; ++w) {
                uint64_t value = pred_dom[w];
                while (value != 0) {
                    size_t y =
                        w * 64 + static_cast<size_t>(__builtin_ctzll(value));
                    value &= value - 1;
                    if (y >= n) continue;
                    if (y == x || !test_bit(dom[x], y)) set_bit(df[y], x);
                }
            }
        }
    }

    table.reserve(n);
    for (size_t y = 0; y < n; ++y) {
        frontier_t &frontier = table[key_of(nodes[y])];
        for (size_t w = 0; w < words; ++w) {
            uint64_t value = df[y][w];
            while (value != 0) {
                size_t x = w * 64 + static_cast<size_t>(__builtin_ctzll(value));
                value &= value - 1;
                if (x < n) frontier.push_back(nodes[x]);
            }
        }
    }
}

#undef DOM_FRONTIER_TEMPLATE
#undef DOM_FRONTIER

} // namespace tools
