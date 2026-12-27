#include <algorithm>
#include <catch2/catch_all.hpp>
#include <catch2/catch_test_macros.hpp>
#include <set>
#include <string>
#include <type_traits>
#include <vector>

#include "tools/loop_tree.hpp"

namespace {

using graph_t = tools::orgraph_t<int, std::string>;
using node_iter = graph_t::node_iter;
using graph_edge_iter = graph_t::edge_iter;

using dom_info_t = tools::DomInfo<int, std::string>;
using loop_tree_t = tools::LoopTree<int, std::string>;
using tree_node_iter = loop_tree_t::tree_node_iter;
using tree_edge_iter = loop_tree_t::tree_edge_iter;
using loop_t = loop_tree_t::loop_t;

std::vector<int> loop_values(const loop_t &loop) {
    std::vector<int> values;
    values.reserve(loop.size());
    for (node_iter node : loop) values.push_back(node->get_data());
    return values;
}

std::set<int> loop_set(const loop_t &loop) {
    std::vector<int> values = loop_values(loop);
    return std::set<int>(values.begin(), values.end());
}

std::vector<int>
children_headers(const loop_tree_t &tree, tree_node_iter node) {
    (void)tree;
    std::vector<int> headers;
    for (tree_edge_iter edge : node->forward_edges()) {
        headers.push_back(edge->target()->get_data()[0]->get_data());
    }
    std::sort(headers.begin(), headers.end());
    return headers;
}

tree_node_iter
child_with_header(const loop_tree_t &tree, tree_node_iter parent, int header) {
    (void)tree;
    for (tree_edge_iter edge : parent->forward_edges()) {
        tree_node_iter child = edge->target();
        if (child->get_data()[0]->get_data() == header) return child;
    }
    FAIL("no child with the requested header");
    return tree_node_iter{};
}

} // namespace

TEST_CASE("loop tree of an acyclic graph", "[loop_tree]") {
    graph_t g;
    auto start = g.emplace_node(0);
    auto a = g.emplace_node(1);
    auto b = g.emplace_node(2);
    auto end = g.emplace_node(3);

    g.emplace_edge(start, a, "sa");
    g.emplace_edge(start, b, "sb");
    g.emplace_edge(a, end, "ae");
    g.emplace_edge(b, end, "be");

    dom_info_t info(g);
    info.rebuild(start, end);
    loop_tree_t tree(g, info);
    REQUIRE(tree.size() == 0);

    tree.rebuild(start, end);

    REQUIRE(tree.size() == 1);
    tree.assert_integrity();

    tree_node_iter root = tree.get_root();
    REQUIRE(root->get_data().empty());
    REQUIRE(children_headers(tree, root).empty());
}

TEST_CASE("loop tree of a simple loop", "[loop_tree]") {
    graph_t g;
    auto start = g.emplace_node(0);
    auto a = g.emplace_node(1);
    auto header = g.emplace_node(2);
    auto body = g.emplace_node(3);
    auto end = g.emplace_node(4);

    g.emplace_edge(start, a, "sa");
    g.emplace_edge(a, header, "ah");
    g.emplace_edge(header, body, "hb");
    g.emplace_edge(body, header, "bh");
    g.emplace_edge(header, end, "he");

    dom_info_t info(g);
    info.rebuild(start, end);
    loop_tree_t tree(g, info, start, end);
    tree.assert_integrity();

    REQUIRE(tree.size() == 2);

    tree_node_iter root = tree.get_root();
    REQUIRE(root->get_data().empty());
    REQUIRE(children_headers(tree, root) == std::vector<int>{2});

    tree_node_iter loop = child_with_header(tree, root, 2);
    REQUIRE(loop_values(loop->get_data()) == std::vector<int>{2, 3});
    REQUIRE(loop->get_data().front() == header);
    REQUIRE(children_headers(tree, loop).empty());
}

TEST_CASE("loop tree of nested loops", "[loop_tree]") {
    graph_t g;
    auto start = g.emplace_node(0);
    auto outer = g.emplace_node(1);
    auto inner = g.emplace_node(2);
    auto x = g.emplace_node(3);
    auto y = g.emplace_node(4);
    auto end = g.emplace_node(5);

    g.emplace_edge(start, outer, "so");
    g.emplace_edge(outer, inner, "oi");
    g.emplace_edge(inner, x, "ix");
    g.emplace_edge(x, inner, "xi"); // inner back edge
    g.emplace_edge(x, y, "xy");
    g.emplace_edge(y, outer, "yo"); // outer back edge
    g.emplace_edge(y, end, "ye");

    dom_info_t info(g);
    info.rebuild(start, end);
    loop_tree_t tree(g, info);
    tree.rebuild(start, end);
    tree.assert_integrity();

    REQUIRE(tree.size() == 3);

    tree_node_iter root = tree.get_root();
    REQUIRE(children_headers(tree, root) == std::vector<int>{1});

    tree_node_iter outer_node = child_with_header(tree, root, 1);
    REQUIRE(loop_values(outer_node->get_data()).front() == 1);
    REQUIRE(loop_set(outer_node->get_data()) == std::set<int>{1, 2, 3, 4});
    REQUIRE(children_headers(tree, outer_node) == std::vector<int>{2});

    tree_node_iter inner_node = child_with_header(tree, outer_node, 2);
    REQUIRE(loop_values(inner_node->get_data()).front() == 2);
    REQUIRE(loop_set(inner_node->get_data()) == std::set<int>{2, 3});
    REQUIRE(children_headers(tree, inner_node).empty());
}

TEST_CASE("loop tree of sequential loops", "[loop_tree]") {
    graph_t g;
    auto start = g.emplace_node(0);
    auto h1 = g.emplace_node(1);
    auto b1 = g.emplace_node(2);
    auto h2 = g.emplace_node(3);
    auto b2 = g.emplace_node(4);
    auto end = g.emplace_node(5);

    g.emplace_edge(start, h1, "s1");
    g.emplace_edge(h1, b1, "12");
    g.emplace_edge(b1, h1, "21");
    g.emplace_edge(b1, h2, "23");
    g.emplace_edge(h2, b2, "34");
    g.emplace_edge(b2, h2, "43");
    g.emplace_edge(b2, end, "45");

    dom_info_t info(g);
    info.rebuild(start, end);
    loop_tree_t tree(g, info);
    tree.rebuild(start, end);
    tree.assert_integrity();

    REQUIRE(tree.size() == 3);

    tree_node_iter root = tree.get_root();
    REQUIRE(children_headers(tree, root) == std::vector<int>{1, 3});

    tree_node_iter first = child_with_header(tree, root, 1);
    REQUIRE(loop_values(first->get_data()) == std::vector<int>{1, 2});
    REQUIRE(children_headers(tree, first).empty());

    tree_node_iter second = child_with_header(tree, root, 3);
    REQUIRE(loop_values(second->get_data()) == std::vector<int>{3, 4});
    REQUIRE(children_headers(tree, second).empty());
}

TEST_CASE("two back edges with the same header form one loop", "[loop_tree]") {
    graph_t g;
    auto start = g.emplace_node(0);
    auto header = g.emplace_node(1);
    auto a = g.emplace_node(2);
    auto b = g.emplace_node(3);
    auto end = g.emplace_node(4);

    g.emplace_edge(start, header, "sh");
    g.emplace_edge(header, a, "ha");
    g.emplace_edge(a, header, "ah");
    g.emplace_edge(header, b, "hb");
    g.emplace_edge(b, header, "bh");
    g.emplace_edge(b, end, "be");

    dom_info_t info(g);
    info.rebuild(start, end);
    loop_tree_t tree(g, info);
    tree.rebuild(start, end);
    tree.assert_integrity();

    REQUIRE(tree.size() == 2);

    tree_node_iter root = tree.get_root();
    REQUIRE(children_headers(tree, root) == std::vector<int>{1});

    tree_node_iter loop = child_with_header(tree, root, 1);
    REQUIRE(loop_values(loop->get_data()).front() == 1);
    REQUIRE(loop_set(loop->get_data()) == std::set<int>{1, 2, 3});
    REQUIRE(children_headers(tree, loop).empty());
}

TEST_CASE(
    "same header back edges are merged even with a nested loop", "[loop_tree]"
) {
    graph_t g;
    auto start = g.emplace_node(0);
    auto header = g.emplace_node(1);
    auto x = g.emplace_node(2);
    auto inner_header = g.emplace_node(3);
    auto y = g.emplace_node(4);
    auto inner_body = g.emplace_node(5);
    auto c = g.emplace_node(6);
    auto end = g.emplace_node(7);

    g.emplace_edge(start, header, "sh");
    g.emplace_edge(header, x, "hx");
    g.emplace_edge(x, inner_header, "xi");
    g.emplace_edge(x, y, "xy");
    g.emplace_edge(inner_header, inner_body, "ib");
    g.emplace_edge(inner_body, inner_header, "bi"); // inner back edge
    g.emplace_edge(inner_body, c, "bc");
    g.emplace_edge(c, header, "ch");                // first outer back edge
    g.emplace_edge(y, header, "yh");                // second outer back edge
    g.emplace_edge(header, end, "he");

    dom_info_t info(g);
    info.rebuild(start, end);
    loop_tree_t tree(g, info);
    tree.rebuild(start, end);
    tree.assert_integrity();

    // The two outer back edges share the header and form a single loop
    // node, which contains the nested loop as its only child.
    REQUIRE(tree.size() == 3);

    tree_node_iter root = tree.get_root();
    REQUIRE(children_headers(tree, root) == std::vector<int>{1});

    tree_node_iter outer = child_with_header(tree, root, 1);
    REQUIRE(loop_values(outer->get_data()).front() == 1);
    REQUIRE(loop_set(outer->get_data()) == std::set<int>{1, 2, 3, 4, 5, 6});
    REQUIRE(children_headers(tree, outer) == std::vector<int>{3});

    tree_node_iter inner = child_with_header(tree, outer, 3);
    REQUIRE(loop_values(inner->get_data()).front() == 3);
    REQUIRE(loop_set(inner->get_data()) == std::set<int>{3, 5});
    REQUIRE(children_headers(tree, inner).empty());
}

TEST_CASE("loop tree of a self loop", "[loop_tree]") {
    graph_t g;
    auto start = g.emplace_node(0);
    auto x = g.emplace_node(1);
    auto end = g.emplace_node(2);

    g.emplace_edge(start, x, "sx");
    g.emplace_edge(x, x, "xx");
    g.emplace_edge(x, end, "xe");

    dom_info_t info(g);
    info.rebuild(start, end);
    loop_tree_t tree(g, info);
    tree.rebuild(start, end);
    tree.assert_integrity();

    REQUIRE(tree.size() == 2);

    tree_node_iter root = tree.get_root();
    REQUIRE(children_headers(tree, root) == std::vector<int>{1});

    tree_node_iter loop = child_with_header(tree, root, 1);
    REQUIRE(loop_values(loop->get_data()) == std::vector<int>{1});
}

TEST_CASE("loop tree of a loop with a diamond body", "[loop_tree]") {
    graph_t g;
    auto start = g.emplace_node(0);
    auto header = g.emplace_node(1);
    auto x = g.emplace_node(2);
    auto a = g.emplace_node(3);
    auto c = g.emplace_node(4);
    auto b = g.emplace_node(5);
    auto end = g.emplace_node(6);

    g.emplace_edge(start, header, "sh");
    g.emplace_edge(header, x, "hx");
    g.emplace_edge(x, a, "xa");
    g.emplace_edge(x, c, "xc");
    g.emplace_edge(a, b, "ab");
    g.emplace_edge(c, b, "cb");
    g.emplace_edge(b, header, "bh"); // back edge
    g.emplace_edge(b, end, "be");

    dom_info_t info(g);
    info.rebuild(start, end);
    loop_tree_t tree(g, info);
    tree.rebuild(start, end);
    tree.assert_integrity();

    REQUIRE(tree.size() == 2);

    tree_node_iter root = tree.get_root();
    REQUIRE(root->get_data().empty());
    REQUIRE(children_headers(tree, root) == std::vector<int>{1});

    tree_node_iter loop = child_with_header(tree, root, 1);
    REQUIRE(loop_values(loop->get_data()).front() == 1);
    REQUIRE(loop_set(loop->get_data()) == std::set<int>{1, 2, 3, 4, 5});
    REQUIRE(children_headers(tree, loop).empty());
}

TEST_CASE("loop tree ignores nodes outside the region", "[loop_tree]") {
    graph_t g;
    auto outside = g.emplace_node(9);
    auto start = g.emplace_node(0);
    auto a = g.emplace_node(1);
    auto end = g.emplace_node(2);

    // `outside` can reach `end`, but is not reachable from `start`
    g.emplace_edge(outside, end, "oe");
    g.emplace_edge(start, a, "sa");
    g.emplace_edge(a, end, "ae");
    g.emplace_node(99); // unreachable at all

    dom_info_t info(g);
    info.rebuild(start, end);
    loop_tree_t tree(g, info);
    tree.rebuild(start, end);
    tree.assert_integrity();

    REQUIRE(tree.size() == 1);
}

TEST_CASE("loop tree edge data is empty", "[loop_tree]") {
    STATIC_REQUIRE(
        std::is_same_v<
            std::remove_reference_t<decltype(std::declval<tree_node_iter>()
                                                 ->forward_edges()
                                                 .front()
                                                 ->get_data())>,
            tools::empty>
    );
}

TEST_CASE("loop tree rebuild and clear", "[loop_tree]") {
    graph_t g;
    auto start = g.emplace_node(0);
    auto a = g.emplace_node(1);
    auto header = g.emplace_node(2);
    auto body = g.emplace_node(3);
    auto end = g.emplace_node(4);

    g.emplace_edge(start, a, "sa");
    g.emplace_edge(a, header, "ah");
    g.emplace_edge(header, body, "hb");
    graph_edge_iter back = g.emplace_edge(body, header, "bh");
    g.emplace_edge(body, end, "be");
    g.emplace_edge(header, end, "he");

    dom_info_t info(g);
    info.rebuild(start, end);
    loop_tree_t tree(g, info);
    tree.rebuild(start, end);

    REQUIRE(tree.size() == 2);

    SECTION("removing the back edge removes the loop") {
        g.remove_edge(back);
        info.rebuild(start, end);
        tree.rebuild(start, end);
        tree.assert_integrity();

        REQUIRE(tree.size() == 1);
        REQUIRE(children_headers(tree, tree.get_root()).empty());
    }

    SECTION("adding a nested loop is picked up by rebuild") {
        auto inner = g.emplace_node(5);
        g.emplace_edge(body, inner, "bi");
        g.emplace_edge(inner, body, "ib");

        info.rebuild(start, end);
        tree.rebuild(start, end);
        tree.assert_integrity();

        REQUIRE(tree.size() == 3);
        REQUIRE(children_headers(tree, tree.get_root()) == std::vector<int>{2});

        tree_node_iter outer = child_with_header(tree, tree.get_root(), 2);
        REQUIRE(loop_set(outer->get_data()) == std::set<int>{2, 3, 5});
        REQUIRE(children_headers(tree, outer) == std::vector<int>{3});
    }

    SECTION("clear removes every tree node") {
        tree.clear();
        REQUIRE(tree.size() == 0);
    }
}

#ifndef NDEBUG
TEST_CASE("loop tree debug checks", "[loop_tree]") {
    SECTION("dominator info built for another region is rejected") {
        graph_t g;
        auto start = g.emplace_node(0);
        auto a = g.emplace_node(1);
        auto end = g.emplace_node(2);

        g.emplace_edge(start, a, "sa");
        g.emplace_edge(a, end, "ae");

        dom_info_t info(g);
        info.rebuild(start, end);
        loop_tree_t tree(g, info);
        REQUIRE_THROWS_AS(tree.rebuild(a, end), helpers::assertion_error);
    }
}
#endif
