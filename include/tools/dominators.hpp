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

namespace dom_detail {

/**
 * @brief Collects the nodes, which are reachable from @p start
 *
 * The nodes are returned in the order they were discovered, @p start goes
 * first.
 */
template <NodeCtx node_data, EdgeCtx edge_data>
std::vector<typename orgraph_t<node_data, edge_data>::node_iter> collect_region(
    orgraph_t<node_data, edge_data> &graph,
    typename orgraph_t<node_data, edge_data>::node_iter start
) {
    using graph_t = orgraph_t<node_data, edge_data>;
    using node_iter = typename graph_t::node_iter;
    using edge_iter = typename graph_t::edge_iter;

    std::vector<node_iter> nodes;
    nodes.push_back(start);
    graph.template traverse<graph::BFS, graph::FORWARD>(
        start,
        [&nodes](node_iter, edge_iter, node_iter target, bool is_visited) {
            if (!is_visited) nodes.push_back(target);
            return true;
        }
    );
    return nodes;
}

/**
 * @brief Collects the keys of the nodes lying between @p start and @p end
 *
 * A node lies between them if it is reachable from @p start and is able to
 * reach @p end. The keys are the addresses of the node data, which are
 * stable, since `blocklist` never moves its elements.
 */
template <NodeCtx node_data, EdgeCtx edge_data>
std::vector<node_data *> region_keys(
    orgraph_t<node_data, edge_data> &graph,
    typename orgraph_t<node_data, edge_data>::node_iter start,
    typename orgraph_t<node_data, edge_data>::node_iter end
) {
    using graph_t = orgraph_t<node_data, edge_data>;
    using node_iter = typename graph_t::node_iter;
    using edge_iter = typename graph_t::edge_iter;

    auto key_of = [](node_iter node) noexcept {
        return const_cast<node_data *>(&node->get_data());
    };

    std::unordered_set<node_data *> from_start;
    from_start.insert(key_of(start));
    graph.template traverse<graph::DFS, graph::FORWARD>(
        start,
        [&from_start,
         &key_of](node_iter, edge_iter, node_iter target, bool is_visited) {
            if (!is_visited) from_start.insert(key_of(target));
            return true;
        }
    );

    std::unordered_set<node_data *> to_end;
    to_end.insert(key_of(end));
    graph.template traverse<graph::DFS, graph::BACKWARD>(
        end,
        [&to_end,
         &key_of](node_iter, edge_iter, node_iter source, bool is_visited) {
            if (!is_visited) to_end.insert(key_of(source));
            return true;
        }
    );

    std::vector<node_data *> keys;
    keys.reserve(from_start.size());
    for (node_data *key : from_start) {
        if (to_end.find(key) != to_end.end()) keys.push_back(key);
    }
    return keys;
}

} // namespace dom_detail

/**
 * @brief Dominator sets and immediate dominators of a region of a graph.
 *
 * The region is defined by two nodes: `start` (entry) and `end` (exit).
 * `start` must not have incoming edges, `end` must not have outgoing edges,
 * and every node reachable from `start` must be able to reach `end`.
 *
 * For every node of the region the set of its dominators and its immediate
 * dominator are stored in tables keyed by the pointer to the node's data.
 * Since `blocklist` never moves its elements, such pointers remain stable for
 * the lifetime of the node.
 *
 * @tparam node_data  Type of the node payload
 * @tparam edge_data  Type of the edge payload
 */
template <NodeCtx node_data, EdgeCtx edge_data> class DomInfo {
  public:
    using graph_t = orgraph_t<node_data, edge_data>;
    using node_iter = typename graph_t::node_iter;
    using edge_iter = typename graph_t::edge_iter;
    using const_node_iter = typename graph_t::const_node_iter;
    using const_edge_iter = typename graph_t::const_edge_iter;

    /// Dominators of a node: the node itself and every node dominating it
    using dom_set_t = std::vector<node_iter>;

    /**
     * @brief Creates the dominator info bound to @p graph
     */
    explicit DomInfo(graph_t &graph) noexcept;

    /**
     * @brief Recomputes dominator sets and immediate dominators for the
     *        region `start`..`end`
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

    /** @brief Clears the whole table */
    void clear() noexcept;

    /**
     * @brief Clears the table only for nodes lying between @p start and
     *        @p end (reachable from @p start and able to reach @p end)
     */
    void clear(node_iter start, node_iter end);

    /**
     * @brief Returns the dominators of the node, including the node itself
     *
     * The dominators are listed in the order the traverse from `start`
     * discovered them, so `start` goes first. If the node is absent from the
     * table, an empty set is returned.
     */
    const dom_set_t &dominators(node_iter node) const noexcept;
    const dom_set_t &dominators(const_node_iter node) const noexcept;

    /**
     * @brief Returns whether @p dominator dominates @p node
     *
     * Every node dominates itself.
     */
    bool dominates(node_iter dominator, node_iter node) const noexcept;
    bool
    dominates(const_node_iter dominator, const_node_iter node) const noexcept;

    /**
     * @brief Returns the immediate dominator of the node
     *
     * Returns std::nullopt for the start node and for nodes that do not
     * participate in the calculation.
     */
    std::optional<node_iter> idom(node_iter node) const noexcept;
    std::optional<node_iter> idom(const_node_iter node) const noexcept;

    /** @brief Returns the nodes of the region in the order of the discovery */
    const std::vector<node_iter> &nodes() const noexcept {
        return region_nodes;
    }

  private:
    static node_data *key_of(node_iter node) noexcept {
        return &node->get_data();
    }

    static node_data *key_of(const_node_iter node) noexcept {
        return const_cast<node_data *>(&node->get_data());
    }

    static const dom_set_t &empty_set() noexcept {
        static const dom_set_t empty{};
        return empty;
    }

    graph_t &graph;
    std::vector<node_iter> region_nodes;
    std::unordered_map<node_data *, dom_set_t> dom_table;
    std::unordered_map<node_data *, node_iter> idom_table;
};

/**
 * @brief Dominator tree of a region of a graph.
 *
 * The tree is derived from the immediate dominators, so it does not compute
 * anything on its own: `rebuild` relies on DomInfo, which is accepted by
 * reference in the constructor, being rebuilt for the same region already.
 * `rebuild` never rebuilds the dominator info itself.
 *
 * For every node of the region the children of the node in the dominator tree
 * are stored in a table keyed by the pointer to the node's data.
 *
 * @tparam node_data  Type of the node payload
 * @tparam edge_data  Type of the edge payload
 */
template <NodeCtx node_data, EdgeCtx edge_data> class DomTree {
  public:
    using graph_t = orgraph_t<node_data, edge_data>;
    using info_t = DomInfo<node_data, edge_data>;
    using node_iter = typename graph_t::node_iter;
    using edge_iter = typename graph_t::edge_iter;
    using const_node_iter = typename graph_t::const_node_iter;
    using const_edge_iter = typename graph_t::const_edge_iter;

    /// Children of a node in the dominator tree
    using children_t = std::vector<node_iter>;

    /**
     * @brief Creates the dominator tree bound to @p graph and @p info
     *
     * @p info is used to get the immediate dominators, it is not owned
     */
    DomTree(graph_t &graph, info_t &info) noexcept;

    /**
     * @brief Rebuilds the dominator tree for the region `start`..`end`
     *
     * The tree is built from the immediate dominators stored in the dominator
     * info, so `info.rebuild(start, end)` has to be called before. In debug
     * builds verifies that the dominator info knows the region.
     */
    void rebuild(node_iter start, node_iter end);

    /** @brief Clears the whole tree */
    void clear() noexcept;

    /**
     * @brief Clears the tree only for nodes lying between @p start and
     *        @p end (reachable from @p start and able to reach @p end)
     */
    void clear(node_iter start, node_iter end);

    /**
     * @brief Returns the children of the node in the dominator tree
     *
     * If the node is absent from the table, an empty list is returned.
     */
    const children_t &children(node_iter node) const noexcept;
    const children_t &children(const_node_iter node) const noexcept;

    /**
     * @brief Returns the root of the tree, i.e. the start node of the region
     *
     * Returns std::nullopt if the tree was not built or was cleared.
     */
    std::optional<node_iter> get_root() const noexcept { return root_node; }

    /** @brief Alias of get_root() */
    std::optional<node_iter> root() const noexcept { return get_root(); }

  private:
    static node_data *key_of(node_iter node) noexcept {
        return &node->get_data();
    }

    static node_data *key_of(const_node_iter node) noexcept {
        return const_cast<node_data *>(&node->get_data());
    }

    static const children_t &empty_children() noexcept {
        static const children_t empty{};
        return empty;
    }

    graph_t &graph;
    info_t &info;
    std::optional<node_iter> root_node;
    std::unordered_map<node_data *, children_t> children_table;
};

/**
 * @brief Dominance frontier of a region of a graph.
 *
 * The region is defined by two nodes: `start` (entry) and `end` (exit), the
 * same way as for DomInfo.
 *
 * For every node of the region the frontier is stored in a table keyed by the
 * pointer to the node's data.
 *
 * The frontier is derived from the dominator sets, so `rebuild` relies on
 * DomInfo, which is accepted by reference in the constructor, being rebuilt
 * for the same region already. `rebuild` never rebuilds the dominator info
 * itself.
 *
 * @tparam node_data  Type of the node payload
 * @tparam edge_data  Type of the edge payload
 */
template <NodeCtx node_data, EdgeCtx edge_data> class DomFrontier {
  public:
    using graph_t = orgraph_t<node_data, edge_data>;
    using info_t = DomInfo<node_data, edge_data>;
    using node_iter = typename graph_t::node_iter;
    using edge_iter = typename graph_t::edge_iter;
    using const_node_iter = typename graph_t::const_node_iter;
    using const_edge_iter = typename graph_t::const_edge_iter;

    /// Dominance frontier of a node: nodes, the node dominates a predecessor of
    using frontier_t = std::vector<node_iter>;

    /**
     * @brief Creates the dominance frontier calculator bound to @p graph and
     *        @p info
     *
     * @p info is used to get the dominator sets, it is not owned
     */
    DomFrontier(graph_t &graph, info_t &info) noexcept;

    /**
     * @brief Recomputes dominance frontiers for the region `start`..`end`
     *
     * The previous table contents are discarded. Nodes not reachable from
     * `start` do not participate in the calculation.
     *
     * The frontier is built from the dominator sets stored in the dominator
     * info, so `info.rebuild(start, end)` has to be called before. In debug
     * builds verifies that the dominator info knows the region.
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
    const frontier_t &frontier(node_iter node) const noexcept;
    const frontier_t &frontier(const_node_iter node) const noexcept;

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
    info_t &info;
    std::unordered_map<node_data *, frontier_t> table;
};

#define DOM_TEMPLATE template <NodeCtx node_data, EdgeCtx edge_data>
#define DOM_ARGS     node_data, edge_data
#define DOM_INFO     DomInfo<DOM_ARGS>
#define DOM_TREE     DomTree<DOM_ARGS>
#define DOM_FRONTIER DomFrontier<DOM_ARGS>

// ------------------------------ DomInfo ------------------------------

DOM_TEMPLATE
DOM_INFO::DomInfo(graph_t &graph) noexcept : graph(graph) {}

DOM_TEMPLATE
void DOM_INFO::clear() noexcept {
    region_nodes.clear();
    dom_table.clear();
    idom_table.clear();
}

DOM_TEMPLATE
void DOM_INFO::clear(node_iter start, node_iter end) {
    if (dom_table.empty()) return;

    for (node_data *key :
         dom_detail::region_keys<DOM_ARGS>(graph, start, end)) {
        dom_table.erase(key);
        idom_table.erase(key);
    }

    std::erase_if(region_nodes, [this](node_iter node) {
        return dom_table.find(key_of(node)) == dom_table.end();
    });
}

DOM_TEMPLATE
const typename DOM_INFO::dom_set_t &
DOM_INFO::dominators(node_iter node) const noexcept {
    auto it = dom_table.find(key_of(node));
    if (it == dom_table.end()) return empty_set();
    return it->second;
}

DOM_TEMPLATE
const typename DOM_INFO::dom_set_t &
DOM_INFO::dominators(const_node_iter node) const noexcept {
    auto it = dom_table.find(key_of(node));
    if (it == dom_table.end()) return empty_set();
    return it->second;
}

DOM_TEMPLATE
bool DOM_INFO::dominates(node_iter dominator, node_iter node) const noexcept {
    return dominates(const_node_iter(dominator), const_node_iter(node));
}

DOM_TEMPLATE
bool DOM_INFO::dominates(
    const_node_iter dominator, const_node_iter node
) const noexcept {
    const dom_set_t &set = dominators(node);
    node_data *dominator_key = key_of(dominator);
    for (node_iter item : set) {
        if (key_of(item) == dominator_key) return true;
    }
    return false;
}

DOM_TEMPLATE
std::optional<typename DOM_INFO::node_iter>
DOM_INFO::idom(node_iter node) const noexcept {
    auto it = idom_table.find(key_of(node));
    if (it == idom_table.end()) return std::nullopt;
    return it->second;
}

DOM_TEMPLATE
std::optional<typename DOM_INFO::node_iter>
DOM_INFO::idom(const_node_iter node) const noexcept {
    auto it = idom_table.find(key_of(node));
    if (it == idom_table.end()) return std::nullopt;
    return it->second;
}

DOM_TEMPLATE
void DOM_INFO::rebuild(node_iter start, node_iter end) {
    clear();

    DEBUG_ASSERT_FORMAT(
        start->backward_edges().empty(),
        "start node {} has incoming edges",
        *start
    );
    DEBUG_ASSERT_FORMAT(
        end->forward_edges().empty(), "end node {} has outgoing edges", *end
    );

    // collect all nodes reachable from `start` and map each node to its
    // position in the collected list
    region_nodes = dom_detail::collect_region<DOM_ARGS>(graph, start);

    std::unordered_map<node_data *, size_t> index;
    index.reserve(region_nodes.size());
    for (size_t i = 0; i < region_nodes.size(); ++i) {
        index.emplace(key_of(region_nodes[i]), i);
    }

    for (node_iter node : region_nodes) {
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

    const size_t n = region_nodes.size();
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
            for (auto edge : region_nodes[i]->backward_edges()) {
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

    // Immediate dominators: the strict dominator, which has the biggest
    // dominator set of its own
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

    dom_table.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        dom_set_t set;
        for (size_t w = 0; w < words; ++w) {
            uint64_t value = dom[i][w];
            while (value != 0) {
                const size_t j =
                    w * 64 + static_cast<size_t>(__builtin_ctzll(value));
                value &= value - 1;
                if (j < n) set.push_back(region_nodes[j]);
            }
        }
        dom_table.emplace(key_of(region_nodes[i]), std::move(set));
    }

    idom_table.reserve(n);
    for (size_t i = 1; i < n; ++i) {
        if (idom[i] < 0) continue;
        idom_table.emplace(
            key_of(region_nodes[i]), region_nodes[static_cast<size_t>(idom[i])]
        );
    }
}

// ------------------------------ DomTree ------------------------------

DOM_TEMPLATE
DOM_TREE::DomTree(graph_t &graph, info_t &info) noexcept :
    graph(graph), info(info) {}

DOM_TEMPLATE
void DOM_TREE::clear() noexcept {
    root_node.reset();
    children_table.clear();
}

DOM_TEMPLATE
void DOM_TREE::clear(node_iter start, node_iter end) {
    if (children_table.empty()) return;

    for (node_data *key :
         dom_detail::region_keys<DOM_ARGS>(graph, start, end)) {
        children_table.erase(key);
    }
}

DOM_TEMPLATE
const typename DOM_TREE::children_t &
DOM_TREE::children(node_iter node) const noexcept {
    auto it = children_table.find(key_of(node));
    if (it == children_table.end()) return empty_children();
    return it->second;
}

DOM_TEMPLATE
const typename DOM_TREE::children_t &
DOM_TREE::children(const_node_iter node) const noexcept {
    auto it = children_table.find(key_of(node));
    if (it == children_table.end()) return empty_children();
    return it->second;
}

DOM_TEMPLATE
void DOM_TREE::rebuild(node_iter start, node_iter end) {
    clear();

    // the tree is derived from the immediate dominators, so the dominator info
    // must be rebuilt for the same region already: it is not rebuilt here
    DEBUG_ASSERT_FORMAT(
        end == start || info.idom(end).has_value(),
        "the dominator info has no immediate dominator for the end node {}, "
        "rebuild it first",
        *end
    );

    root_node = start;

    for (node_iter node : dom_detail::collect_region<DOM_ARGS>(graph, start)) {
        if (node == start) continue;

        auto parent = info.idom(node);
        DEBUG_ASSERT_FORMAT(
            parent.has_value(),
            "the dominator info has no immediate dominator for node {}, "
            "rebuild it first",
            *node
        );
        if (!parent.has_value()) continue;

        children_table[key_of(*parent)].push_back(node);
    }
}

// ---------------------------- DomFrontier ----------------------------

DOM_TEMPLATE
DOM_FRONTIER::DomFrontier(graph_t &graph, info_t &info) noexcept :
    graph(graph), info(info) {}

DOM_TEMPLATE
void DOM_FRONTIER::clear() noexcept { table.clear(); }

DOM_TEMPLATE
void DOM_FRONTIER::clear(node_iter start, node_iter end) {
    if (table.empty()) return;

    for (node_data *key :
         dom_detail::region_keys<DOM_ARGS>(graph, start, end)) {
        table.erase(key);
    }
}

DOM_TEMPLATE
const typename DOM_FRONTIER::frontier_t &
DOM_FRONTIER::frontier(node_iter node) const noexcept {
    auto it = table.find(key_of(node));
    if (it == table.end()) return empty_frontier();
    return it->second;
}

DOM_TEMPLATE
const typename DOM_FRONTIER::frontier_t &
DOM_FRONTIER::frontier(const_node_iter node) const noexcept {
    auto it = table.find(key_of(node));
    if (it == table.end()) return empty_frontier();
    return it->second;
}

DOM_TEMPLATE
void DOM_FRONTIER::rebuild(node_iter start, node_iter end) {
    clear();

    // the frontier is derived from the dominator sets, so the dominator info
    // must be rebuilt for the same region already: it is not rebuilt here
    DEBUG_ASSERT_FORMAT(
        end == start || info.idom(end).has_value(),
        "the dominator info has no immediate dominator for the end node {}, "
        "rebuild it first",
        *end
    );

    const std::vector<node_iter> nodes =
        dom_detail::collect_region<DOM_ARGS>(graph, start);

    const size_t n = nodes.size();
    std::unordered_map<node_data *, size_t> index;
    index.reserve(n);
    for (size_t i = 0; i < n; ++i) index.emplace(key_of(nodes[i]), i);

    const size_t words = (n + 63) / 64;
    using bits_t = std::vector<uint64_t>;

    auto test_bit = [](const bits_t &bits, size_t idx) noexcept {
        return ((bits[idx / 64] >> (idx % 64)) & 1) != 0;
    };

    // Dominator sets of the region nodes as bitsets over the region indices
    std::vector<bits_t> dom(n, bits_t(words, 0));
    for (size_t i = 0; i < n; ++i) {
        const typename info_t::dom_set_t &set = info.dominators(nodes[i]);

        DEBUG_ASSERT_FORMAT(
            !set.empty(),
            "the dominator info has no dominators for node {}, rebuild it "
            "first",
            *nodes[i]
        );

        for (node_iter dominator : set) {
            auto it = index.find(key_of(dominator));
            // the info might be computed for another region
            if (it == index.end()) continue;
            dom[i][it->second / 64] |= uint64_t{1} << (it->second % 64);
        }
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
                    const size_t y =
                        w * 64 + static_cast<size_t>(__builtin_ctzll(value));
                    value &= value - 1;
                    if (y >= n) continue;
                    if (y == x || !test_bit(dom[x], y))
                        df[y][x / 64] |= uint64_t{1} << (x % 64);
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
                const size_t x =
                    w * 64 + static_cast<size_t>(__builtin_ctzll(value));
                value &= value - 1;
                if (x < n) frontier.push_back(nodes[x]);
            }
        }
    }
}

#undef DOM_TEMPLATE
#undef DOM_ARGS
#undef DOM_INFO
#undef DOM_TREE
#undef DOM_FRONTIER

} // namespace tools
