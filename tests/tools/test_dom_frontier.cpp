#include <algorithm>
#include <catch2/catch_all.hpp>
#include <catch2/catch_test_macros.hpp>
#include <string>
#include <vector>

#include "tools/dom_frontier.hpp"
#include "tools/graph.hpp"

namespace {

using graph_t = tools::orgraph_t<int, std::string>;
using node_iter = graph_t::node_iter;
using edge_iter = graph_t::edge_iter;
using dom_frontier_t = tools::DominatiorFrontier<int, std::string>;

std::vector<int> frontier_values(
    const dom_frontier_t &df, node_iter node
) {
    const auto &frontier = df.get(node);
    std::vector<int> values;
    values.reserve(frontier.size());
    for (auto it : frontier) values.push_back(it->get_data());
    std::sort(values.begin(), values.end());
    return values;
}

std::vector<int> frontier_values(
    const dom_frontier_t &df, dom_frontier_t::const_node_iter node
) {
    const auto &frontier = df.get(node);
    std::vector<int> values;
    values.reserve(frontier.size());
    for (auto it : frontier) values.push_back(it->get_data());
    std::sort(values.begin(), values.end());
    return values;
}

} // namespace

TEST_CASE("dominance frontier of a diamond", "[dom_frontier]") {
    graph_t g;
    auto start = g.emplace_node(0);
    auto a = g.emplace_node(1);
    auto b = g.emplace_node(2);
    auto end = g.emplace_node(3);

    g.emplace_edge(start, a, "sa");
    g.emplace_edge(start, b, "sb");
    g.emplace_edge(a, end, "ae");
    g.emplace_edge(b, end, "be");

    dom_frontier_t df(g);
    df.rebuild(start, end);

    REQUIRE(frontier_values(df, start).empty());
    REQUIRE(frontier_values(df, a) == std::vector<int>{3});
    REQUIRE(frontier_values(df, b) == std::vector<int>{3});
    REQUIRE(frontier_values(df, end).empty());
}

TEST_CASE("dominance frontier of a chain is empty", "[dom_frontier]") {
    graph_t g;
    auto start = g.emplace_node(0);
    auto a = g.emplace_node(1);
    auto b = g.emplace_node(2);
    auto end = g.emplace_node(3);

    g.emplace_edge(start, a, "sa");
    g.emplace_edge(a, b, "ab");
    g.emplace_edge(b, end, "be");

    dom_frontier_t df(g);
    df.rebuild(start, end);

    for (auto node : {start, a, b, end})
        REQUIRE(frontier_values(df, node).empty());
}

TEST_CASE("dominance frontier with a loop", "[dom_frontier]") {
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

    dom_frontier_t df(g);
    df.rebuild(start, end);

    REQUIRE(frontier_values(df, start).empty());
    REQUIRE(frontier_values(df, a).empty());
    REQUIRE(frontier_values(df, b) == std::vector<int>{2});
    REQUIRE(frontier_values(df, c) == std::vector<int>{2});
    REQUIRE(frontier_values(df, end).empty());
}

TEST_CASE(
    "dominance frontier of two sequential diamonds", "[dom_frontier]"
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

    dom_frontier_t df(g);
    df.rebuild(start, end);

    REQUIRE(frontier_values(df, start).empty());
    REQUIRE(frontier_values(df, a) == std::vector<int>{3});
    REQUIRE(frontier_values(df, b) == std::vector<int>{3});
    REQUIRE(frontier_values(df, m).empty());
    REQUIRE(frontier_values(df, c) == std::vector<int>{6});
    REQUIRE(frontier_values(df, d) == std::vector<int>{6});
    REQUIRE(frontier_values(df, end).empty());

    SECTION("partial clear removes only nodes between start and end") {
        df.clear(m, end);

        REQUIRE(frontier_values(df, start).empty());
        REQUIRE(frontier_values(df, a) == std::vector<int>{3});
        REQUIRE(frontier_values(df, b) == std::vector<int>{3});
        REQUIRE(frontier_values(df, m).empty());
        REQUIRE(frontier_values(df, c).empty());
        REQUIRE(frontier_values(df, d).empty());
        REQUIRE(frontier_values(df, end).empty());
    }

    SECTION("full clear removes everything") {
        df.clear();

        for (auto node : {start, a, b, m, c, d, end})
            REQUIRE(frontier_values(df, node).empty());
    }
}

TEST_CASE("dominance frontier is recomputed after graph changes", "[dom_frontier]") {
    graph_t g;
    auto start = g.emplace_node(0);
    auto a = g.emplace_node(1);
    auto b = g.emplace_node(2);
    auto end = g.emplace_node(3);

    g.emplace_edge(start, a, "sa");
    g.emplace_edge(a, b, "ab");
    g.emplace_edge(b, end, "be");

    dom_frontier_t df(g);
    df.rebuild(start, end);

    for (auto node : {start, a, b, end})
        REQUIRE(frontier_values(df, node).empty());

    auto shortcut = g.emplace_edge(start, b, "sb");
    df.rebuild(start, end);

    REQUIRE(frontier_values(df, start).empty());
    REQUIRE(frontier_values(df, a) == std::vector<int>{2});
    REQUIRE(frontier_values(df, b).empty());
    REQUIRE(frontier_values(df, end).empty());

    g.remove_edge(shortcut);
    df.rebuild(start, end);

    for (auto node : {start, a, b, end})
        REQUIRE(frontier_values(df, node).empty());
}

TEST_CASE("dominance frontier ignores unreachable nodes", "[dom_frontier]") {
    graph_t g;
    auto start = g.emplace_node(0);
    auto a = g.emplace_node(1);
    auto end = g.emplace_node(2);
    auto isolated = g.emplace_node(99);

    g.emplace_edge(start, a, "sa");
    g.emplace_edge(a, end, "ae");

    dom_frontier_t df(g);
    df.rebuild(start, end);

    REQUIRE(frontier_values(df, isolated).empty());
    REQUIRE(frontier_values(df, a).empty());
}

TEST_CASE("dominance frontier const getter overloads", "[dom_frontier]") {
    graph_t g;
    auto start = g.emplace_node(0);
    auto a = g.emplace_node(1);
    auto b = g.emplace_node(2);
    auto end = g.emplace_node(3);

    g.emplace_edge(start, a, "sa");
    g.emplace_edge(start, b, "sb");
    g.emplace_edge(a, end, "ae");
    g.emplace_edge(b, end, "be");

    dom_frontier_t df(g);
    df.rebuild(start, end);

    const dom_frontier_t &const_df = df;
    REQUIRE(frontier_values(const_df, a) == std::vector<int>{3});

    dom_frontier_t::const_node_iter const_a = a;
    REQUIRE(frontier_values(const_df, const_a) == std::vector<int>{3});

    REQUIRE(const_df.frontier(a).size() == 1);
    REQUIRE(const_df.frontier(const_a).size() == 1);
}

#ifndef NDEBUG
TEST_CASE("dominance frontier debug checks", "[dom_frontier]") {
    SECTION("start node must not have incoming edges") {
        graph_t g;
        auto extra = g.emplace_node(-1);
        auto start = g.emplace_node(0);
        auto end = g.emplace_node(1);
        g.emplace_edge(extra, start, "es");
        g.emplace_edge(start, end, "se");

        dom_frontier_t df(g);
        REQUIRE_THROWS_AS(df.rebuild(start, end), helpers::assertion_error);
    }

    SECTION("end node must not have outgoing edges") {
        graph_t g;
        auto start = g.emplace_node(0);
        auto end = g.emplace_node(1);
        auto extra = g.emplace_node(2);
        g.emplace_edge(start, end, "se");
        g.emplace_edge(end, extra, "ee");

        dom_frontier_t df(g);
        REQUIRE_THROWS_AS(df.rebuild(start, end), helpers::assertion_error);
    }

    SECTION("dead-end path is rejected") {
        graph_t g;
        auto start = g.emplace_node(0);
        auto a = g.emplace_node(1);
        auto end = g.emplace_node(2);
        g.emplace_edge(start, a, "sa");
        g.emplace_edge(start, end, "se");

        dom_frontier_t df(g);
        REQUIRE_THROWS_AS(df.rebuild(start, end), helpers::assertion_error);
    }

    SECTION("loop that can not reach end is rejected") {
        graph_t g;
        auto start = g.emplace_node(0);
        auto a = g.emplace_node(1);
        auto b = g.emplace_node(2);
        auto end = g.emplace_node(3);
        g.emplace_edge(start, a, "sa");
        g.emplace_edge(a, b, "ab");
        g.emplace_edge(b, a, "ba");
        g.emplace_edge(start, end, "se");

        dom_frontier_t df(g);
        REQUIRE_THROWS_AS(df.rebuild(start, end), helpers::assertion_error);
    }
}
#endif
