#pragma once

#include <concepts>
#include <cstddef>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <ostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "tools/macro_template.hpp"

namespace helpers {

/**
 * @brief A sequence of elements: any object with `begin()` and `end()`
 *
 * The iterators returned by `begin()` and `end()` are not required to be of
 * any particular kind; it is only required that they are of the same type and
 * that `begin()` reaches `end()` after a finite number of increments.
 */
template <typename T>
concept DOTRange = requires(const T &range) {
    { range.begin() };
    { range.end() };
};

/**
 * @brief A reference to a node of a DOT view
 *
 * A node reference may be an iterator into the range returned by `nodes()` of
 * the view, a pointer to the node object, or anything else dereferenceable to
 * an object. Nodes are identified by the address of that object, so the node
 * objects must not be moved or copied while they are printed.
 */
template <typename T>
concept DOTNodeRef = requires(const T node) {
    { std::addressof(*node) } -> std::convertible_to<const void *>;
};

/**
 * @brief A reference to an edge of a DOT view
 *
 * The edge must know the nodes it connects; references to them are returned
 * by `source()` and `target()` and are resolved in the same way as the node
 * references themselves (see `DOTNodeRef`).
 */
template <typename T>
concept DOTEdgeRef = requires(const T edge) {
    { std::addressof(*edge->source()) } -> std::convertible_to<const void *>;
    { std::addressof(*edge->target()) } -> std::convertible_to<const void *>;
};

/**
 * @brief A graph representation that can be printed by `helpers::DOT`
 *
 * An object is a DOT view when it provides two ranges:
 * - `nodes()` -- nodes of the graph;
 * - `edges()` -- edges of the graph, each of them knowing its `source()` and
 *                `target()` nodes.
 *
 * Both methods must be callable on a const view.
 */
template <typename View>
concept DOTView = requires(const View &view) {
    { view.nodes() } -> DOTRange;
    { view.edges() } -> DOTRange;
};

/**
 * @brief Print the list of DOT attributes
 *
 * The attributes are written as ` [key="value",...];` which may be appended to
 * a node, an edge, a graph or a subgraph declaration.
 */
inline void dot_attrs(std::ostream &out, const DOTList &attrs) {
    out << " [";
    for (auto &&[key, value] : attrs) {
        // "html" is a special key: the value is a raw HTML-like label body,
        // printed as `label=<...>` without quoting and escaping.
        if (key == "html") out << std::format("label=<{}>,", value);
        else out << std::format("{}=\"{}\",", key, dot_escape(value));
    }
    out << "];\n";
}

/** @brief Address of the node or edge object the reference points to */
template <typename Ref> const void *dot_address(Ref ref) noexcept {
    return static_cast<const void *>(std::addressof(*ref));
}

/**
 * @brief Name assigned to the node with the given address
 * @throws std::logic_error if the node was not printed by the same `output`
 *                          call, i.e. the edge of the view refers to a node
 *                          that is not listed by `nodes()` of this view
 */
inline const std::string &dot_node_name(
    const std::map<const void *, std::string> &names, const void *address
) {
    auto it = names.find(address);
    if (it == names.end())
        throw std::logic_error(
            "Can't print the DOT view. An edge of the view refers to a node, "
            "that is not present in `nodes()` of the same view"
        );
    return it->second;
}

/**
 * @brief Converter of graph views into the DOT format
 *
 * The converter is created empty and filled step by step:
 * - attributes of the graph itself, of its nodes and of its edges are set by
 *   `set_graph_attrs`, `set_node_attrs` and `set_edge_attrs`;
 * - graph representations are added together with the conversion functions of
 *   their nodes and edges by `add_view`, any number of times and in any order,
 *   before the graph is printed.
 *
 * A single view is printed as a plain digraph. If more than one view is added,
 * every view becomes a separate subgraph of the digraph, and the names of the
 * nodes are unique within the whole digraph.
 *
 * @par Converters
 * The conversion functions are stored together with the view they belong to,
 * so several views of the same type may be printed differently:
 * @code
 *   helpers::DOT dot;
 *   dot.set_graph_attrs({{"rankdir", "LR"}});
 *   dot.set_node_attrs({{"shape", "record"}});
 *   dot.add_view(
 *       syntax_tree,
 *       [](const ast_node &n) { return helpers::DOTList{{"label", n.name}}; },
 *       [](const ast_edge &e) { return helpers::DOTList{{"label", e.kind}}; }
 *   );
 *   dot.output(std::cout);
 * @endcode
 *
 * The conversion function of a node gets a node of the view and returns its
 * attributes; the conversion function of an edge gets an edge of the view.
 */
class DOT {
  public:
    DOT() = default;

    /** @brief Set the attributes of the graph itself */
    void set_graph_attrs(DOTList attrs) noexcept(HAS_NOEXCEPT_MOVE(DOTList)) {
        graph_attrs = std::move(attrs);
    }

    /** @brief Set the attributes of every node of the graph */
    void set_node_attrs(DOTList attrs) noexcept(HAS_NOEXCEPT_MOVE(DOTList)) {
        node_attrs = std::move(attrs);
    }

    /** @brief Set the attributes of every edge of the graph */
    void set_edge_attrs(DOTList attrs) noexcept(HAS_NOEXCEPT_MOVE(DOTList)) {
        edge_attrs = std::move(attrs);
    }

    /**
     * @brief Add a DOT view with the converters of its nodes and edges
     *
     * The view is stored inside the converter of the graph, so it must be
     * moved in (or copied in, when the view is safe to copy). A view that
     * refers to the elements of the container it owns itself (e.g. holds
     * pointers to them) must be moved in, since a copy of such view refers to
     * the elements of the original one.
     */
    template <typename View, typename NodeConv, typename EdgeConv>
        requires DOTView<View>
    void add_view(View view, NodeConv nc, EdgeConv ec) {
        views.emplace_back([view = std::move(view),
                            nc = std::move(nc),
                            ec = std::move(ec)](print_state &state) {
            const auto &nodes = view.nodes();
            const auto &edges = view.edges();

            static_assert(
                DOTNodeRef<decltype(nodes.begin())>,
                "`nodes()` must return iterators to the node objects, "
                "identity of which is required to connect nodes by edges"
            );
            static_assert(
                DOTEdgeRef<decltype(edges.begin())>,
                "`edges()` must return iterators to the edge objects, that "
                "provide `source()` and `target()` node references"
            );
            static_assert(
                DOTConverter<
                    std::remove_cvref_t<decltype(*nodes.begin())>,
                    NodeConv>,
                "node converter must be applicable to the nodes of the "
                "view"
            );
            static_assert(
                DOTConverter<
                    std::remove_cvref_t<decltype(*edges.begin())>,
                    EdgeConv>,
                "edge converter must be applicable to the edges of the "
                "view"
            );

            for (auto it = nodes.begin(); it != nodes.end(); ++it) {
                const void *address = dot_address(it);
                std::string name = "N" + std::to_string(state.node_id++);
                state.node_names[address] = name;
                state.out << state.indent << "  " << name;
                dot_attrs(state.out, nc(*it));
            }

            for (auto it = edges.begin(); it != edges.end(); ++it) {
                state.out << state.indent << "  "
                          << dot_node_name(
                                 state.node_names, dot_address(it->source())
                             )
                          << " -> "
                          << dot_node_name(
                                 state.node_names, dot_address(it->target())
                             );
                dot_attrs(state.out, ec(*it));
            }
        });
    }

    /** @brief Remove all views of the graph */
    void clear_views() noexcept { views.clear(); }

    /** @brief Print the graph into the stream in the DOT format */
    void output(std::ostream &out) const {
        // node names are shared between the views, so that every node gets a
        // name unique within the whole digraph
        std::map<const void *, std::string> node_names;
        size_t node_id = 0;
        const bool subgraphs = views.size() > 1;

        out << "digraph {\n";

        if (!graph_attrs.empty()) {
            out << "graph ";
            dot_attrs(out, graph_attrs);
        }
        if (!node_attrs.empty()) {
            out << "node ";
            dot_attrs(out, node_attrs);
        }
        if (!edge_attrs.empty()) {
            out << "edge ";
            dot_attrs(out, edge_attrs);
        }

        for (size_t id = 0; id < views.size(); ++id) {
            print_state state{out, node_names, node_id, subgraphs ? "  " : ""};
            if (subgraphs) out << "  subgraph gr_" << id << " {\n";
            views[id](state);
            if (subgraphs) out << "  }\n";
        }

        out << "}\n";
    }

  private:
    /** @brief State shared between the views while they are printed */
    struct print_state {
        std::ostream &out;
        std::map<const void *, std::string> &node_names;
        size_t &node_id;
        std::string_view indent;
    };

    /**
     * @brief A view of the graph together with the converters of its nodes
     *        and edges
     *
     * Prints the nodes and the edges of the view into the digraph.
     */
    using view_entry_t = std::function<void(print_state &)>;

    DOTList graph_attrs;
    DOTList node_attrs;
    DOTList edge_attrs;
    std::vector<view_entry_t> views;
};

} // namespace helpers
