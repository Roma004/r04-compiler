#include <algorithm>
#include <catch2/catch_all.hpp>
#include <catch2/catch_test_macros.hpp>
#include <optional>
#include <string>
#include <vector>

#include "tools/dominators.hpp"
#include "tools/graph.hpp"

namespace {

using graph_t = tools::orgraph_t<int, std::string>;
using node_iter = graph_t::node_iter;

using dom_info_t = tools::DomInfo<int, std::string>;
using dom_tree_t = tools::DomTree<int, std::string>;
using dom_frontier_t = tools::DomFrontier<int, std::string>;

std::vector<int> values_of(const std::vector<node_iter> &nodes) {
    std::vector<int> values;
    values.reserve(nodes.size());
    for (auto it : nodes) values.push_back(it->get_data());
    std::sort(values.begin(), values.end());
    return values;
}

std::vector<int> dominators_of(const dom_info_t &info, node_iter node) {
    return values_of(info.dominators(node));
}

std::vector<int> children_of(const dom_tree_t &tree, node_iter node) {
    return values_of(tree.children(node));
}

std::vector<int> frontier_of(const dom_frontier_t &df, node_iter node) {
    return values_of(df.frontier(node));
}

std::optional<int> idom_of(const dom_info_t &info, node_iter node) {
    auto idom = info.idom(node);
    if (!idom.has_value()) return std::nullopt;
    return (*idom)->get_data();
}

//       0
//      / \
//     1   2
//      \ /
//       3
struct diamond_nodes {
    node_iter start;
    node_iter a;
    node_iter b;
    node_iter end;
};

diamond_nodes build_diamond(graph_t &g) {
    auto start = g.emplace_node(0);
    auto a = g.emplace_node(1);
    auto b = g.emplace_node(2);
    auto end = g.emplace_node(3);

    g.emplace_edge(start, a, "sa");
    g.emplace_edge(start, b, "sb");
    g.emplace_edge(a, end, "ae");
    g.emplace_edge(b, end, "be");

    return {start, a, b, end};
}

//       0 --> 1 --> 2 --> 3
struct chain_nodes {
    node_iter start;
    node_iter a;
    node_iter b;
    node_iter end;
};

chain_nodes build_chain(graph_t &g) {
    auto start = g.emplace_node(0);
    auto a = g.emplace_node(1);
    auto b = g.emplace_node(2);
    auto end = g.emplace_node(3);

    g.emplace_edge(start, a, "sa");
    g.emplace_edge(a, b, "ab");
    g.emplace_edge(b, end, "be");

    return {start, a, b, end};
}

} // namespace

// ------------------------------ DomInfo ------------------------------

TEST_CASE("dominators of a diamond", "[dominators][dom_info]") {
    graph_t g;
    auto &&[start, a, b, end] = build_diamond(g);

    dom_info_t info(g);
    info.rebuild(start, end);

    REQUIRE(dominators_of(info, start) == std::vector<int>{0});
    REQUIRE(dominators_of(info, a) == std::vector<int>{0, 1});
    REQUIRE(dominators_of(info, b) == std::vector<int>{0, 2});
    REQUIRE(dominators_of(info, end) == std::vector<int>{0, 3});

    REQUIRE(idom_of(info, start) == std::nullopt);
    REQUIRE(idom_of(info, a) == 0);
    REQUIRE(idom_of(info, b) == 0);
    REQUIRE(idom_of(info, end) == 0);

    REQUIRE(info.dominates(start, end));
    REQUIRE(info.dominates(start, start));
    REQUIRE(info.dominates(a, a));
    REQUIRE(!info.dominates(a, b));
    REQUIRE(!info.dominates(b, end));

    // the region is the nodes reachable from the start, in discovery order
    REQUIRE(values_of(info.nodes()) == std::vector<int>{0, 1, 2, 3});
}

TEST_CASE("dominators of a chain", "[dominators][dom_info]") {
    graph_t g;
    auto &&[start, a, b, end] = build_chain(g);

    dom_info_t info(g);
    info.rebuild(start, end);

    REQUIRE(dominators_of(info, start) == std::vector<int>{0});
    REQUIRE(dominators_of(info, a) == std::vector<int>{0, 1});
    REQUIRE(dominators_of(info, b) == std::vector<int>{0, 1, 2});
    REQUIRE(dominators_of(info, end) == std::vector<int>{0, 1, 2, 3});

    REQUIRE(idom_of(info, start) == std::nullopt);
    REQUIRE(idom_of(info, a) == 0);
    REQUIRE(idom_of(info, b) == 1);
    REQUIRE(idom_of(info, end) == 2);
}

TEST_CASE("dominators with a loop", "[dominators][dom_info]") {
    graph_t g;
    auto start = g.emplace_node(0);
    auto a = g.emplace_node(1);
    auto b = g.emplace_node(2);
    auto c = g.emplace_node(3);
    auto end = g.emplace_node(4);

    g.emplace_edge(start, a, "sa");
    g.emplace_edge(a, b, "ab");
    g.emplace_edge(b, c, "bc");
    g.emplace_edge(c, b, "cb");
    g.emplace_edge(c, end, "ce");

    dom_info_t info(g);
    info.rebuild(start, end);

    REQUIRE(dominators_of(info, start) == std::vector<int>{0});
    REQUIRE(dominators_of(info, a) == std::vector<int>{0, 1});
    REQUIRE(dominators_of(info, b) == std::vector<int>{0, 1, 2});
    REQUIRE(dominators_of(info, c) == std::vector<int>{0, 1, 2, 3});
    REQUIRE(dominators_of(info, end) == std::vector<int>{0, 1, 2, 3, 4});

    REQUIRE(idom_of(info, b) == 1);
    REQUIRE(idom_of(info, c) == 2);
    REQUIRE(idom_of(info, end) == 3);
}

TEST_CASE(
    "dominator info ignores unreachable nodes", "[dominators][dom_info]"
) {
    graph_t g;
    auto &&[start, a, b, end] = build_chain(g);
    auto isolated = g.emplace_node(99);

    dom_info_t info(g);
    info.rebuild(start, end);

    REQUIRE(dominators_of(info, isolated).empty());
    REQUIRE(idom_of(info, isolated) == std::nullopt);
    REQUIRE(!info.dominates(isolated, end));

    REQUIRE(dominators_of(info, a) == std::vector<int>{0, 1});
    REQUIRE(values_of(info.nodes()) == std::vector<int>{0, 1, 2, 3});
}

TEST_CASE("dominator info const overloads", "[dominators][dom_info]") {
    graph_t g;
    auto &&[start, a, b, end] = build_diamond(g);

    dom_info_t info(g);
    info.rebuild(start, end);

    const dom_info_t &const_info = info;
    dom_info_t::const_node_iter const_a = a;

    REQUIRE(dominators_of(const_info, a) == std::vector<int>{0, 1});
    REQUIRE(
        values_of(const_info.dominators(const_a)) == std::vector<int>{0, 1}
    );
    REQUIRE(
        values_of(const_info.dominators(const_a)) == std::vector<int>{0, 1}
    );
    REQUIRE(const_info.idom(const_a).has_value());
    REQUIRE((*const_info.idom(const_a))->get_data() == 0);
    REQUIRE(
        const_info.dominates(const_info.dominators(const_a).front(), const_a)
    );
}

TEST_CASE(
    "dominator info is recomputed after graph changes", "[dominators][dom_info]"
) {
    graph_t g;
    auto &&[start, a, b, end] = build_chain(g);

    dom_info_t info(g);
    info.rebuild(start, end);

    REQUIRE(dominators_of(info, b) == std::vector<int>{0, 1, 2});
    REQUIRE(idom_of(info, b) == 1);

    auto shortcut = g.emplace_edge(start, b, "sb");
    info.rebuild(start, end);

    REQUIRE(dominators_of(info, b) == std::vector<int>{0, 2});
    REQUIRE(idom_of(info, b) == 0);

    g.remove_edge(shortcut);
    info.rebuild(start, end);

    REQUIRE(dominators_of(info, b) == std::vector<int>{0, 1, 2});
    REQUIRE(idom_of(info, b) == 1);
}

TEST_CASE("dominator info clear", "[dominators][dom_info]") {
    // two sequential diamonds
    graph_t g;
    auto start = g.emplace_node(0);
    auto a = g.emplace_node(1);
    auto b = g.emplace_node(2);
    auto m = g.emplace_node(3);
    auto c = g.emplace_node(4);
    auto d = g.emplace_node(5);
    auto end = g.emplace_node(6);

    g.emplace_edge(start, a, "sa");
    g.emplace_edge(start, b, "sb");
    g.emplace_edge(a, m, "am");
    g.emplace_edge(b, m, "bm");
    g.emplace_edge(m, c, "mc");
    g.emplace_edge(m, d, "md");
    g.emplace_edge(c, end, "ce");
    g.emplace_edge(d, end, "de");

    dom_info_t info(g);
    info.rebuild(start, end);

    SECTION("partial clear removes only nodes between start and end") {
        info.clear(m, end);

        REQUIRE(dominators_of(info, a) == std::vector<int>{0, 1});
        REQUIRE(idom_of(info, a) == 0);

        // the node `m` lies between `m` and `end` as well, so it is cleared
        // too, as well as everything after it
        REQUIRE(dominators_of(info, m).empty());
        REQUIRE(dominators_of(info, c).empty());
        REQUIRE(dominators_of(info, d).empty());
        REQUIRE(dominators_of(info, end).empty());
        REQUIRE(idom_of(info, m) == std::nullopt);
        REQUIRE(idom_of(info, c) == std::nullopt);
        REQUIRE(values_of(info.nodes()) == std::vector<int>{0, 1, 2});
    }

    SECTION("full clear removes everything") {
        info.clear();

        for (auto node : {start, a, b, m, c, d, end}) {
            REQUIRE(dominators_of(info, node).empty());
            REQUIRE(idom_of(info, node) == std::nullopt);
        }
        REQUIRE(info.nodes().empty());
    }
}

// ------------------------------ DomTree ------------------------------

TEST_CASE("dominator tree of a diamond", "[dominators][dom_tree]") {
    graph_t g;
    auto &&[start, a, b, end] = build_diamond(g);

    dom_info_t info(g);
    dom_tree_t tree(g, info);
    info.rebuild(start, end);
    tree.rebuild(start, end);

    REQUIRE(tree.get_root().has_value());
    REQUIRE((*tree.get_root())->get_data() == 0);
    REQUIRE(children_of(tree, start) == std::vector<int>{1, 2, 3});
    REQUIRE(children_of(tree, a).empty());
    REQUIRE(children_of(tree, b).empty());
    REQUIRE(children_of(tree, end).empty());
}

TEST_CASE("dominator tree of a chain", "[dominators][dom_tree]") {
    graph_t g;
    auto &&[start, a, b, end] = build_chain(g);

    dom_info_t info(g);
    dom_tree_t tree(g, info);
    info.rebuild(start, end);
    tree.rebuild(start, end);

    REQUIRE(children_of(tree, start) == std::vector<int>{1});
    REQUIRE(children_of(tree, a) == std::vector<int>{2});
    REQUIRE(children_of(tree, b) == std::vector<int>{3});
    REQUIRE(children_of(tree, end).empty());
}

TEST_CASE("dominator tree with a loop", "[dominators][dom_tree]") {
    graph_t g;
    auto start = g.emplace_node(0);
    auto a = g.emplace_node(1);
    auto b = g.emplace_node(2);
    auto c = g.emplace_node(3);
    auto end = g.emplace_node(4);

    g.emplace_edge(start, a, "sa");
    g.emplace_edge(a, b, "ab");
    g.emplace_edge(b, c, "bc");
    g.emplace_edge(c, b, "cb");
    g.emplace_edge(c, end, "ce");

    dom_info_t info(g);
    dom_tree_t tree(g, info);
    info.rebuild(start, end);
    tree.rebuild(start, end);

    REQUIRE(children_of(tree, start) == std::vector<int>{1});
    REQUIRE(children_of(tree, a) == std::vector<int>{2});
    REQUIRE(children_of(tree, b) == std::vector<int>{3});
    REQUIRE(children_of(tree, c) == std::vector<int>{4});
    REQUIRE(children_of(tree, end).empty());
}

TEST_CASE(
    "dominator tree of an unreachable node is empty", "[dominators][dom_tree]"
) {
    graph_t g;
    auto &&[start, a, b, end] = build_chain(g);
    auto isolated = g.emplace_node(99);

    dom_info_t info(g);
    dom_tree_t tree(g, info);
    info.rebuild(start, end);
    tree.rebuild(start, end);

    REQUIRE(children_of(tree, isolated).empty());
}

TEST_CASE("dominator tree clear", "[dominators][dom_tree]") {
    // two sequential diamonds
    graph_t g;
    auto start = g.emplace_node(0);
    auto a = g.emplace_node(1);
    auto b = g.emplace_node(2);
    auto m = g.emplace_node(3);
    auto c = g.emplace_node(4);
    auto d = g.emplace_node(5);
    auto end = g.emplace_node(6);

    g.emplace_edge(start, a, "sa");
    g.emplace_edge(start, b, "sb");
    g.emplace_edge(a, m, "am");
    g.emplace_edge(b, m, "bm");
    g.emplace_edge(m, c, "mc");
    g.emplace_edge(m, d, "md");
    g.emplace_edge(c, end, "ce");
    g.emplace_edge(d, end, "de");

    dom_info_t info(g);
    dom_tree_t tree(g, info);
    info.rebuild(start, end);
    tree.rebuild(start, end);

    SECTION("the tree has the expected shape") {
        REQUIRE(children_of(tree, start) == std::vector<int>{1, 2, 3});
        REQUIRE(children_of(tree, m) == std::vector<int>{4, 5, 6});
    }

    SECTION("partial clear removes only nodes between start and end") {
        tree.clear(m, end);

        REQUIRE(children_of(tree, start) == std::vector<int>{1, 2, 3});
        REQUIRE(children_of(tree, m).empty());
        REQUIRE(children_of(tree, c).empty());
        REQUIRE(children_of(tree, end).empty());
    }

    SECTION("full clear removes the whole tree") {
        tree.clear();

        REQUIRE(tree.get_root() == std::nullopt);
        REQUIRE(tree.root() == std::nullopt);
        for (auto node : {start, a, b, m, c, d, end})
            REQUIRE(children_of(tree, node).empty());
    }
}

TEST_CASE("dominator tree const overloads", "[dominators][dom_tree]") {
    graph_t g;
    auto &&[start, a, b, end] = build_diamond(g);

    dom_info_t info(g);
    dom_tree_t tree(g, info);
    info.rebuild(start, end);
    tree.rebuild(start, end);

    const dom_tree_t &const_tree = tree;
    dom_tree_t::const_node_iter const_start = start;

    REQUIRE(children_of(const_tree, start) == std::vector<int>{1, 2, 3});
    REQUIRE(
        values_of(const_tree.children(const_start)) == std::vector<int>{1, 2, 3}
    );
}

TEST_CASE(
    "dominator tree rebuild does not rebuild the dominator info",
    "[dominators][dom_tree]"
) {
    graph_t g;
    auto &&[start, a, b, end] = build_chain(g);

    dom_info_t info(g);
    dom_tree_t tree(g, info);
    info.rebuild(start, end);
    tree.rebuild(start, end);

    REQUIRE(children_of(tree, start) == std::vector<int>{1});
    REQUIRE(children_of(tree, a) == std::vector<int>{2});

    // the shortcut changes the dominator tree, but the tree is derived from
    // the dominator info, which is not rebuilt by the tree itself
    g.emplace_edge(start, b, "sb");
    tree.rebuild(start, end);

    REQUIRE(children_of(tree, start) == std::vector<int>{1});
    REQUIRE(children_of(tree, a) == std::vector<int>{2});
    REQUIRE(children_of(tree, b) == std::vector<int>{3});

    // the tree follows the dominator info only after it is rebuilt
    info.rebuild(start, end);
    tree.rebuild(start, end);

    REQUIRE(children_of(tree, start) == std::vector<int>{1, 2});
    REQUIRE(children_of(tree, a).empty());
    REQUIRE(children_of(tree, b) == std::vector<int>{3});
}

// ---------------------------- DomFrontier ----------------------------

TEST_CASE("dominance frontier of a diamond", "[dominators][dom_frontier]") {
    graph_t g;
    auto &&[start, a, b, end] = build_diamond(g);

    dom_info_t info(g);
    dom_frontier_t df(g, info);
    info.rebuild(start, end);
    df.rebuild(start, end);

    REQUIRE(frontier_of(df, start).empty());
    REQUIRE(frontier_of(df, a) == std::vector<int>{3});
    REQUIRE(frontier_of(df, b) == std::vector<int>{3});
    REQUIRE(frontier_of(df, end).empty());
}

TEST_CASE(
    "dominance frontier of a chain is empty", "[dominators][dom_frontier]"
) {
    graph_t g;
    auto &&[start, a, b, end] = build_chain(g);

    dom_info_t info(g);
    dom_frontier_t df(g, info);
    info.rebuild(start, end);
    df.rebuild(start, end);

    for (auto node : {start, a, b, end}) REQUIRE(frontier_of(df, node).empty());
}

TEST_CASE("dominance frontier with a loop", "[dominators][dom_frontier]") {
    graph_t g;
    auto start = g.emplace_node(0);
    auto a = g.emplace_node(1);
    auto b = g.emplace_node(2);
    auto c = g.emplace_node(3);
    auto end = g.emplace_node(4);

    g.emplace_edge(start, a, "sa");
    g.emplace_edge(a, b, "ab");
    g.emplace_edge(b, c, "bc");
    g.emplace_edge(c, b, "cb");
    g.emplace_edge(c, end, "ce");

    dom_info_t info(g);
    dom_frontier_t df(g, info);
    info.rebuild(start, end);
    df.rebuild(start, end);

    REQUIRE(frontier_of(df, start).empty());
    REQUIRE(frontier_of(df, a).empty());
    REQUIRE(frontier_of(df, b) == std::vector<int>{2});
    REQUIRE(frontier_of(df, c) == std::vector<int>{2});
    REQUIRE(frontier_of(df, end).empty());
}

TEST_CASE(
    "dominance frontier of two sequential diamonds",
    "[dominators][dom_frontier]"
) {
    graph_t g;
    auto start = g.emplace_node(0);
    auto a = g.emplace_node(1);
    auto b = g.emplace_node(2);
    auto m = g.emplace_node(3);
    auto c = g.emplace_node(4);
    auto d = g.emplace_node(5);
    auto end = g.emplace_node(6);

    g.emplace_edge(start, a, "sa");
    g.emplace_edge(start, b, "sb");
    g.emplace_edge(a, m, "am");
    g.emplace_edge(b, m, "bm");
    g.emplace_edge(m, c, "mc");
    g.emplace_edge(m, d, "md");
    g.emplace_edge(c, end, "ce");
    g.emplace_edge(d, end, "de");

    dom_info_t info(g);
    dom_frontier_t df(g, info);
    info.rebuild(start, end);
    df.rebuild(start, end);

    REQUIRE(frontier_of(df, start).empty());
    REQUIRE(frontier_of(df, a) == std::vector<int>{3});
    REQUIRE(frontier_of(df, b) == std::vector<int>{3});
    REQUIRE(frontier_of(df, m).empty());
    REQUIRE(frontier_of(df, c) == std::vector<int>{6});
    REQUIRE(frontier_of(df, d) == std::vector<int>{6});
    REQUIRE(frontier_of(df, end).empty());

    SECTION("partial clear removes only nodes between start and end") {
        df.clear(m, end);

        REQUIRE(frontier_of(df, a) == std::vector<int>{3});
        REQUIRE(frontier_of(df, b) == std::vector<int>{3});
        REQUIRE(frontier_of(df, m).empty());
        REQUIRE(frontier_of(df, c).empty());
        REQUIRE(frontier_of(df, d).empty());
        REQUIRE(frontier_of(df, end).empty());
    }

    SECTION("full clear removes everything") {
        df.clear();

        for (auto node : {start, a, b, m, c, d, end})
            REQUIRE(frontier_of(df, node).empty());
    }
}

TEST_CASE(
    "dominance frontier is recomputed after graph changes",
    "[dominators][dom_frontier]"
) {
    graph_t g;
    auto &&[start, a, b, end] = build_chain(g);

    dom_info_t info(g);
    dom_frontier_t df(g, info);
    info.rebuild(start, end);
    df.rebuild(start, end);

    for (auto node : {start, a, b, end}) REQUIRE(frontier_of(df, node).empty());

    auto shortcut = g.emplace_edge(start, b, "sb");
    info.rebuild(start, end);
    df.rebuild(start, end);

    REQUIRE(frontier_of(df, start).empty());
    REQUIRE(frontier_of(df, a) == std::vector<int>{2});
    REQUIRE(frontier_of(df, b).empty());
    REQUIRE(frontier_of(df, end).empty());

    g.remove_edge(shortcut);
    info.rebuild(start, end);
    df.rebuild(start, end);

    for (auto node : {start, a, b, end}) REQUIRE(frontier_of(df, node).empty());
}

TEST_CASE(
    "dominance frontier ignores unreachable nodes", "[dominators][dom_frontier]"
) {
    graph_t g;
    auto &&[start, a, b, end] = build_chain(g);
    auto isolated = g.emplace_node(99);

    dom_info_t info(g);
    dom_frontier_t df(g, info);
    info.rebuild(start, end);
    df.rebuild(start, end);

    REQUIRE(frontier_of(df, isolated).empty());
    REQUIRE(frontier_of(df, a).empty());
}

TEST_CASE(
    "dominance frontier const getter overloads", "[dominators][dom_frontier]"
) {
    graph_t g;
    auto &&[start, a, b, end] = build_diamond(g);

    dom_info_t info(g);
    dom_frontier_t df(g, info);
    info.rebuild(start, end);
    df.rebuild(start, end);

    const dom_frontier_t &const_df = df;
    REQUIRE(frontier_of(const_df, a) == std::vector<int>{3});

    dom_frontier_t::const_node_iter const_a = a;
    REQUIRE(values_of(const_df.frontier(const_a)) == std::vector<int>{3});
}

TEST_CASE(
    "dominance frontier rebuild does not rebuild the dominator info",
    "[dominators][dom_frontier]"
) {
    graph_t g;
    auto &&[start, a, b, end] = build_chain(g);

    dom_info_t info(g);
    dom_frontier_t df(g, info);
    info.rebuild(start, end);
    df.rebuild(start, end);

    for (auto node : {start, a, b, end}) REQUIRE(frontier_of(df, node).empty());

    // the shortcut adds a frontier, but the frontier is derived from the
    // dominator info, which is not rebuilt by the frontier itself
    g.emplace_edge(start, b, "sb");
    df.rebuild(start, end);

    for (auto node : {start, a, b, end}) REQUIRE(frontier_of(df, node).empty());

    // the frontier follows the dominator info only after it is rebuilt
    info.rebuild(start, end);
    df.rebuild(start, end);

    REQUIRE(frontier_of(df, a) == std::vector<int>{2});
}

#ifndef NDEBUG
TEST_CASE("dominators debug checks", "[dominators]") {
    SECTION("start node must not have incoming edges") {
        graph_t g;
        auto extra = g.emplace_node(-1);
        auto start = g.emplace_node(0);
        auto end = g.emplace_node(1);
        g.emplace_edge(extra, start, "es");
        g.emplace_edge(start, end, "se");

        dom_info_t info(g);
        REQUIRE_THROWS_AS(info.rebuild(start, end), helpers::assertion_error);
    }

    SECTION("end node must not have outgoing edges") {
        graph_t g;
        auto start = g.emplace_node(0);
        auto end = g.emplace_node(1);
        auto extra = g.emplace_node(2);
        g.emplace_edge(start, end, "se");
        g.emplace_edge(end, extra, "ee");

        dom_info_t info(g);
        REQUIRE_THROWS_AS(info.rebuild(start, end), helpers::assertion_error);
    }

    SECTION("dead-end path is rejected") {
        graph_t g;
        auto start = g.emplace_node(0);
        auto a = g.emplace_node(1);
        auto end = g.emplace_node(2);
        g.emplace_edge(start, a, "sa");
        g.emplace_edge(start, end, "se");

        dom_info_t info(g);
        REQUIRE_THROWS_AS(info.rebuild(start, end), helpers::assertion_error);
    }

    SECTION("dominator tree requires the dominator info") {
        graph_t g;
        auto &&[start, a, b, end] = build_chain(g);

        dom_info_t info(g);
        dom_tree_t tree(g, info);
        REQUIRE_THROWS_AS(tree.rebuild(start, end), helpers::assertion_error);
    }

    SECTION("dominance frontier requires the dominator info") {
        graph_t g;
        auto &&[start, a, b, end] = build_chain(g);

        dom_info_t info(g);
        dom_frontier_t df(g, info);
        REQUIRE_THROWS_AS(df.rebuild(start, end), helpers::assertion_error);
    }
}
#endif
