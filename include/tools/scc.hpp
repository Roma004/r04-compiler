#pragma once

#include <algorithm>
#include <cstddef>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "tools/graph.hpp"
#include "tools/macro_template.hpp"

namespace tools {

namespace scc_detail {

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

    auto key_of = [](node_iter node) noexcept {
        return const_cast<node_data *>(&node->get_data());
    };

    std::unordered_set<node_data *> from_start;
    std::vector<node_iter> stack;
    from_start.insert(key_of(start));
    stack.push_back(start);

    while (!stack.empty()) {
        node_iter node = stack.back();
        stack.pop_back();

        for (auto edge : node->forward_edges()) {
            node_iter target = edge->target();
            if (from_start.insert(key_of(target)).second) {
                stack.push_back(target);
            }
        }
    }

    std::unordered_set<node_data *> to_end;
    to_end.insert(key_of(end));
    stack.push_back(end);

    while (!stack.empty()) {
        node_iter node = stack.back();
        stack.pop_back();

        for (auto edge : node->backward_edges()) {
            node_iter source = edge->source();
            if (to_end.insert(key_of(source)).second) {
                stack.push_back(source);
            }
        }
    }

    std::vector<node_data *> keys;
    keys.reserve(from_start.size());
    for (node_data *key : from_start) {
        if (to_end.find(key) != to_end.end()) keys.push_back(key);
    }
    return keys;
}

} // namespace scc_detail

/**
 * @brief Strongly connected components of a region of a graph.
 *
 * The region is defined the same way as for DomInfo: `start` (entry) and
 * `end` (exit). The region consists of the nodes reachable from `start`.
 * In debug builds verifies that:
 * - `start` has no incoming edges;
 * - `end` has no outgoing edges;
 * - `end` is reachable from `start`;
 * - every node of the region except `end` has outgoing edges.
 *
 * The components are found by Tarjan's algorithm in one handwritten iterative
 * DFS over the graph. All per-node algorithm data (discovery and lowlink
 * numbers, stack membership and the resulting component index) is stored in
 * a single table keyed by the pointer to the node's data. Since `blocklist`
 * never moves its elements, such pointers remain stable for the lifetime of
 * the node.
 *
 * The components are stored in the order Tarjan's algorithm emits them, which
 * is reverse topological order of the condensation graph: for every edge
 * between distinct components, the target component comes before the source
 * component. The nodes inside a component are stored in the order they are
 * popped from Tarjan's stack; neither the components nor their nodes are
 * sorted or reversed afterwards, and the component index is written into the
 * node table during the same pop that emits the component.
 *
 * @tparam node_data  Type of the node payload
 * @tparam edge_data  Type of the edge payload
 */
template <NodeCtx node_data, EdgeCtx edge_data> class SccSet {
  public:
    using graph_t = orgraph_t<node_data, edge_data>;
    using node_iter = typename graph_t::node_iter;
    using edge_iter = typename graph_t::edge_iter;
    using const_node_iter = typename graph_t::const_node_iter;
    using const_edge_iter = typename graph_t::const_edge_iter;

    /// Nodes of one strongly connected component
    using comp_set_t = std::vector<node_iter>;

    /**
     * @brief Creates the SCC set bound to @p graph
     */
    explicit SccSet(graph_t &graph) noexcept;

    /**
     * @brief Recomputes the strongly connected components of the region
     *        `start`..`end`
     *
     * The previous table contents are discarded. Nodes not reachable from
     * `start` do not participate in the calculation.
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
     * @brief Returns the strongly connected component of the node
     *
     * The component includes the node itself. The nodes inside the returned
     * set are listed in the order Tarjan's algorithm pops them from its stack.
     * If the node is absent from the table, an empty set is returned.
     */
    const comp_set_t &component(node_iter node) const noexcept;
    const comp_set_t &component(const_node_iter node) const noexcept;

    /** @brief Alias of component() */
    const comp_set_t &scc(node_iter node) const noexcept {
        return component(node);
    }
    const comp_set_t &scc(const_node_iter node) const noexcept {
        return component(node);
    }

    /**
     * @brief Returns whether @p a and @p b are in the same strongly connected
     *        component
     *
     * Nodes absent from the table are not in any component, so the result is
     * false for them.
     */
    bool same_component(node_iter a, node_iter b) const noexcept;
    bool
    same_component(const_node_iter a, const_node_iter b) const noexcept;

    /**
     * @brief Returns the representative of the node's component
     *
     * The representative is the first element of the component in the stored
     * pop order, i.e. `component(node).front()`.
     *
     * Returns std::nullopt for nodes that do not participate in the
     * calculation.
     */
    std::optional<node_iter> representative(node_iter node) const noexcept;
    std::optional<node_iter>
    representative(const_node_iter node) const noexcept;

    /** @brief Alias of representative() */
    std::optional<node_iter> component_root(node_iter node) const noexcept {
        return representative(node);
    }
    std::optional<node_iter>
    component_root(const_node_iter node) const noexcept {
        return representative(node);
    }

    /**
     * @brief Returns the index of the node's component in components()
     *
     * Returns std::nullopt for nodes that do not participate in the
     * calculation.
     */
    std::optional<size_t> component_id(node_iter node) const noexcept;
    std::optional<size_t>
    component_id(const_node_iter node) const noexcept;

    /**
     * @brief Returns all components of the region
     *
     * The components are in the order Tarjan's algorithm emits them, i.e.
     * reverse topological order. Every component is a set of its nodes in
     * the order they are popped from Tarjan's stack.
     */
    const std::vector<comp_set_t> &components() const noexcept {
        return components_list;
    }

    /** @brief Returns the number of components in the table */
    size_t component_count() const noexcept { return components_list.size(); }

    /** @brief Returns the nodes of the region in Tarjan's DFS discovery order */
    const std::vector<node_iter> &nodes() const noexcept {
        return region_nodes;
    }

  private:
    static constexpr size_t no_index = static_cast<size_t>(-1);

    /// All per-node data of the algorithm, kept under one key
    struct node_state {
        size_t disc = no_index;
        size_t low = no_index;
        size_t component = no_index;
        bool on_stack = false;
    };

    static node_data *key_of(node_iter node) noexcept {
        return &node->get_data();
    }

    static node_data *key_of(const_node_iter node) noexcept {
        return const_cast<node_data *>(&node->get_data());
    }

    static const comp_set_t &empty_set() noexcept {
        static const comp_set_t empty{};
        return empty;
    }

    graph_t &graph;
    std::vector<node_iter> region_nodes;
    std::vector<comp_set_t> components_list;
    std::unordered_map<node_data *, node_state> table;
};

#define SCC_TEMPLATE template <NodeCtx node_data, EdgeCtx edge_data>
#define SCC_ARGS     node_data, edge_data
#define SCC_SET      SccSet<SCC_ARGS>

SCC_TEMPLATE
SCC_SET::SccSet(graph_t &graph) noexcept : graph(graph) {}

SCC_TEMPLATE
void SCC_SET::clear() noexcept {
    region_nodes.clear();
    components_list.clear();
    table.clear();
}

SCC_TEMPLATE
void SCC_SET::clear(node_iter start, node_iter end) {
    if (table.empty()) return;

    for (node_data *key :
         scc_detail::region_keys<SCC_ARGS>(graph, start, end)) {
        table.erase(key);
    }

    std::erase_if(region_nodes, [this](node_iter node) {
        return table.find(key_of(node)) == table.end();
    });

    // Keep the surviving components in their original order and renumber them
    // in the same pass; this is the only place the table is updated on clear.
    std::vector<comp_set_t> kept;
    kept.reserve(components_list.size());
    for (comp_set_t &comp : components_list) {
        if (comp.empty() || table.find(key_of(comp.front())) == table.end()) {
            continue;
        }

        const size_t new_index = kept.size();
        for (node_iter node : comp) {
            auto it = table.find(key_of(node));
            if (it != table.end()) it->second.component = new_index;
        }
        kept.push_back(std::move(comp));
    }
    components_list = std::move(kept);
}

SCC_TEMPLATE
const typename SCC_SET::comp_set_t &
SCC_SET::component(node_iter node) const noexcept {
    auto it = table.find(key_of(node));
    if (it == table.end() || it->second.component == no_index) {
        return empty_set();
    }
    const size_t index = it->second.component;
    if (index >= components_list.size()) return empty_set();
    return components_list[index];
}

SCC_TEMPLATE
const typename SCC_SET::comp_set_t &
SCC_SET::component(const_node_iter node) const noexcept {
    auto it = table.find(key_of(node));
    if (it == table.end() || it->second.component == no_index) {
        return empty_set();
    }
    const size_t index = it->second.component;
    if (index >= components_list.size()) return empty_set();
    return components_list[index];
}

SCC_TEMPLATE
bool SCC_SET::same_component(node_iter a, node_iter b) const noexcept {
    return same_component(const_node_iter(a), const_node_iter(b));
}

SCC_TEMPLATE
bool SCC_SET::same_component(
    const_node_iter a, const_node_iter b
) const noexcept {
    auto ait = table.find(key_of(a));
    if (ait == table.end() || ait->second.component == no_index) return false;
    auto bit = table.find(key_of(b));
    if (bit == table.end() || bit->second.component == no_index) return false;
    return ait->second.component == bit->second.component;
}

SCC_TEMPLATE
std::optional<typename SCC_SET::node_iter>
SCC_SET::representative(node_iter node) const noexcept {
    const comp_set_t &comp = component(node);
    if (comp.empty()) return std::nullopt;
    return comp.front();
}

SCC_TEMPLATE
std::optional<typename SCC_SET::node_iter>
SCC_SET::representative(const_node_iter node) const noexcept {
    const comp_set_t &comp = component(node);
    if (comp.empty()) return std::nullopt;
    return comp.front();
}

SCC_TEMPLATE
std::optional<size_t>
SCC_SET::component_id(node_iter node) const noexcept {
    auto it = table.find(key_of(node));
    if (it == table.end() || it->second.component == no_index) {
        return std::nullopt;
    }
    return it->second.component;
}

SCC_TEMPLATE
std::optional<size_t>
SCC_SET::component_id(const_node_iter node) const noexcept {
    auto it = table.find(key_of(node));
    if (it == table.end() || it->second.component == no_index) {
        return std::nullopt;
    }
    return it->second.component;
}

SCC_TEMPLATE
void SCC_SET::rebuild(node_iter start, node_iter end) {
    clear();

    DEBUG_ASSERT_FORMAT(
        start->backward_edges().empty(),
        "start node {} has incoming edges",
        *start
    );
    DEBUG_ASSERT_FORMAT(
        end->forward_edges().empty(), "end node {} has outgoing edges", *end
    );

    std::vector<node_iter> stack;

    struct frame_t {
        node_iter node;
        size_t next_edge;
    };
    std::vector<frame_t> frames;

    auto enter = [this, &stack, &frames, end](node_iter node) {
        if (node != end) {
            DEBUG_ASSERT_FORMAT(
                !node->forward_edges().empty(),
                "node {} has no outgoing edges and is not the end node",
                *node
            );
        }

        const size_t index = region_nodes.size();
        region_nodes.push_back(node);

        auto [it, inserted] = table.try_emplace(key_of(node));
        (void)inserted;
        node_state &state = it->second;
        state.disc = index;
        state.low = index;
        state.on_stack = true;

        stack.push_back(node);
        frames.push_back({node, 0});
    };

    enter(start);

    while (!frames.empty()) {
        frame_t &frame = frames.back();
        node_state &state = table.find(key_of(frame.node))->second;
        const auto &edges = frame.node->forward_edges();

        if (frame.next_edge < edges.size()) {
            node_iter target = edges[frame.next_edge++]->target();
            auto target_it = table.find(key_of(target));

            if (target_it == table.end()) {
                enter(target);
            } else if (target_it->second.on_stack) {
                state.low = std::min(state.low, target_it->second.disc);
            }
            continue;
        }

        node_iter node = frame.node;
        if (state.low == state.disc) {
            const size_t comp_index = components_list.size();
            comp_set_t comp;
            while (true) {
                node_iter item = stack.back();
                stack.pop_back();

                node_state &item_state = table.find(key_of(item))->second;
                item_state.on_stack = false;
                item_state.component = comp_index;
                comp.push_back(item);

                if (item == node) break;
            }
            components_list.push_back(std::move(comp));
        }

        frames.pop_back();
        if (!frames.empty()) {
            node_iter parent = frames.back().node;
            node_state &parent_state = table.find(key_of(parent))->second;
            parent_state.low = std::min(parent_state.low, state.low);
        }
    }

    DEBUG_ASSERT_FORMAT(
        table.find(key_of(end)) != table.end(),
        "end node {} is unreachable from start node {}",
        *end,
        *start
    );
}

#undef SCC_TEMPLATE
#undef SCC_ARGS
#undef SCC_SET

} // namespace tools
