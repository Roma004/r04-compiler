#include <algorithm>
#include <catch2/catch_all.hpp>
#include <catch2/catch_test_macros.hpp>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <vector>

#include "tools/scc.hpp"

namespace {

using graph_t = tools::orgraph_t<int, std::string>;
using node_iter = graph_t::node_iter;

using scc_set_t = tools::SccSet<int, std::string>;
using comp_set_t = scc_set_t::comp_set_t;

std::set<int> values(const comp_set_t &comp) {
    std::set<int> result;
    for (node_iter node : comp) result.insert(node->get_data());
    return result;
}

std::set<std::set<int>> partition(const scc_set_t &info) {
    std::set<std::set<int>> result;
    for (const comp_set_t &comp : info.components()) {
        result.insert(values(comp));
    }
    return result;
}

node_iter find_node(graph_t &g, int value) {
    for (auto it = g.begin(); it != g.end(); ++it) {
        if (it->get_data() == value) return it;
    }
    return g.end();
}

// A region with two nontrivial components:
//
//   0 --> {1 <-> 2} --> {3 <-> 4} --> 5
//
std::vector<node_iter> build_two_sccs(graph_t &g) {
    node_iter start = g.emplace_node(0);
    node_iter a = g.emplace_node(1);
    node_iter b = g.emplace_node(2);
    node_iter c = g.emplace_node(3);
    node_iter d = g.emplace_node(4);
    node_iter end = g.emplace_node(5);

    g.emplace_edge(start, a, "sa");
    g.emplace_edge(a, b, "ab");
    g.emplace_edge(b, a, "ba");
    g.emplace_edge(b, c, "bc");
    g.emplace_edge(c, d, "cd");
    g.emplace_edge(d, c, "dc");
    g.emplace_edge(d, end, "de");

    return {start, a, b, c, d, end};
}

} // namespace

TEST_CASE("SCC set of a single-node region", "[scc]") {
    graph_t g;
    auto only = g.emplace_node(0);

    scc_set_t info(g);
    info.rebuild(only, only);

    REQUIRE(info.component_count() == 1);
    REQUIRE(partition(info) == std::set<std::set<int>>{{0}});
    REQUIRE(info.nodes().size() == 1);
    REQUIRE(info.nodes().front() == only);
    REQUIRE(info.component(only).front() == only);
    REQUIRE(info.component_id(only) == 0);
    REQUIRE(info.representative(only) == only);
}

TEST_CASE("SCC set of a chain is in reverse topological order", "[scc]") {
    graph_t g;
    auto start = g.emplace_node(0);
    auto a = g.emplace_node(1);
    auto b = g.emplace_node(2);
    auto end = g.emplace_node(3);

    g.emplace_edge(start, a, "sa");
    g.emplace_edge(a, b, "ab");
    g.emplace_edge(b, end, "be");

    scc_set_t info(g);
    info.rebuild(start, end);

    REQUIRE(info.component_count() == 4);
    REQUIRE(partition(info) == std::set<std::set<int>>{{0}, {1}, {2}, {3}});

    // Tarjan emits sink components first: end, 2, 1, start
    REQUIRE(info.components()[0].front()->get_data() == 3);
    REQUIRE(info.components()[1].front()->get_data() == 2);
    REQUIRE(info.components()[2].front()->get_data() == 1);
    REQUIRE(info.components()[3].front()->get_data() == 0);

    REQUIRE(info.component_id(end) == 0);
    REQUIRE(info.component_id(b) == 1);
    REQUIRE(info.component_id(a) == 2);
    REQUIRE(info.component_id(start) == 3);

    for (auto node = g.begin(); node != g.end(); ++node) {
        REQUIRE(values(info.component(node)) == std::set<int>{node->get_data()});
        REQUIRE(info.same_component(node, node));
        REQUIRE(info.representative(node) == node);
        REQUIRE(info.component_root(node) == node);
    }

    // nodes() keeps the DFS discovery order
    REQUIRE(info.nodes().size() == 4);
    REQUIRE(info.nodes()[0] == start);
    REQUIRE(info.nodes()[1] == a);
    REQUIRE(info.nodes()[2] == b);
    REQUIRE(info.nodes()[3] == end);
}

TEST_CASE("SCC set of a simple cycle keeps Tarjan stack pop order", "[scc]") {
    graph_t g;
    auto start = g.emplace_node(0);
    auto a = g.emplace_node(1);
    auto b = g.emplace_node(2);
    auto end = g.emplace_node(3);

    g.emplace_edge(start, a, "sa");
    g.emplace_edge(a, b, "ab");
    g.emplace_edge(b, a, "ba");
    g.emplace_edge(a, end, "ae");

    scc_set_t info(g);
    info.rebuild(start, end);

    REQUIRE(info.component_count() == 3);
    REQUIRE(partition(info) == std::set<std::set<int>>{{0}, {1, 2}, {3}});
    REQUIRE(info.same_component(a, b));
    REQUIRE(!info.same_component(start, a));

    // end component pops first, then {2, 1}, then {0}
    REQUIRE(info.component_id(end) == 0);
    REQUIRE(info.component_id(a) == 1);
    REQUIRE(info.component_id(b) == 1);
    REQUIRE(info.component_id(start) == 2);

    // nodes of the component are stored as popped from the stack: 2, then 1
    REQUIRE(values(info.component(a)) == std::set<int>{1, 2});
    REQUIRE(info.component(a).front() == b);
    REQUIRE(info.component(a).back() == a);
}

TEST_CASE("SCC set of two nested and sequential cycles", "[scc]") {
    graph_t g;
    auto nodes = build_two_sccs(g);
    auto start = nodes[0];
    auto a = nodes[1];
    auto b = nodes[2];
    auto c = nodes[3];
    auto d = nodes[4];
    auto end = nodes[5];

    scc_set_t info(g);
    info.rebuild(start, end);

    REQUIRE(info.component_count() == 4);
    REQUIRE(
        partition(info) == std::set<std::set<int>>{{0}, {1, 2}, {3, 4}, {5}}
    );
    REQUIRE(info.same_component(a, b));
    REQUIRE(info.same_component(c, d));
    REQUIRE(!info.same_component(a, c));

    // Tarjan emission order: {5}, {4, 3}, {2, 1}, {0}
    REQUIRE(info.component_id(end) == 0);
    REQUIRE(info.component_id(c) == 1);
    REQUIRE(info.component_id(d) == 1);
    REQUIRE(info.component_id(a) == 2);
    REQUIRE(info.component_id(b) == 2);
    REQUIRE(info.component_id(start) == 3);

    REQUIRE(info.components()[0].front() == end);
    REQUIRE(info.components()[1].front() == d);
    REQUIRE(info.components()[1].back() == c);
    REQUIRE(info.components()[2].front() == b);
    REQUIRE(info.components()[2].back() == a);
    REQUIRE(info.components()[3].front() == start);
}

TEST_CASE("SCC set of a self-loop", "[scc]") {
    graph_t g;
    auto start = g.emplace_node(0);
    auto loop = g.emplace_node(1);
    auto end = g.emplace_node(2);

    g.emplace_edge(start, loop, "sl");
    g.emplace_edge(loop, loop, "ll");
    g.emplace_edge(loop, end, "le");

    scc_set_t info(g);
    info.rebuild(start, end);

    REQUIRE(info.component_count() == 3);
    REQUIRE(partition(info) == std::set<std::set<int>>{{0}, {1}, {2}});
    REQUIRE(info.same_component(loop, loop));
    REQUIRE(values(info.component(loop)) == std::set<int>{1});

    REQUIRE(info.component_id(end) == 0);
    REQUIRE(info.component_id(loop) == 1);
    REQUIRE(info.component_id(start) == 2);
}

TEST_CASE("SCC set of a diamond has singleton components", "[scc]") {
    graph_t g;
    auto start = g.emplace_node(0);
    auto a = g.emplace_node(1);
    auto b = g.emplace_node(2);
    auto end = g.emplace_node(3);

    g.emplace_edge(start, a, "sa");
    g.emplace_edge(start, b, "sb");
    g.emplace_edge(a, end, "ae");
    g.emplace_edge(b, end, "be");

    scc_set_t info(g);
    info.rebuild(start, end);

    REQUIRE(partition(info) == std::set<std::set<int>>{{0}, {1}, {2}, {3}});
    REQUIRE(info.component_count() == 4);
    REQUIRE(info.component_id(end) == 0);
    REQUIRE(info.component_id(start) == 3);
    REQUIRE(info.component_id(a) != info.component_id(b));

    for (int i = 0; i < 4; ++i) {
        for (int j = i + 1; j < 4; ++j) {
            auto ni = find_node(g, i);
            auto nj = find_node(g, j);
            REQUIRE(!info.same_component(ni, nj));
        }
    }
}

TEST_CASE(
    "SCC set handles a cross edge to a node on the stack", "[scc]"
) {
    // 0 --> 1; 1 <-> 2; 1 --> 3; 3 --> 2; 3 --> 4
    graph_t g;
    auto start = g.emplace_node(0);
    auto a = g.emplace_node(1);
    auto b = g.emplace_node(2);
    auto c = g.emplace_node(3);
    auto end = g.emplace_node(4);

    g.emplace_edge(start, a, "sa");
    g.emplace_edge(a, b, "ab");
    g.emplace_edge(b, a, "ba");
    g.emplace_edge(a, c, "ac");
    g.emplace_edge(c, b, "cb");
    g.emplace_edge(c, end, "ce");

    scc_set_t info(g);
    info.rebuild(start, end);

    REQUIRE(
        partition(info) == std::set<std::set<int>>{{0}, {1, 2, 3}, {4}}
    );
    REQUIRE(info.component_id(end) == 0);
    REQUIRE(info.component_id(a) == 1);
    REQUIRE(info.component_id(b) == 1);
    REQUIRE(info.component_id(c) == 1);
    REQUIRE(info.component_id(start) == 2);
}

TEST_CASE(
    "SCC set ignores a cross edge to a finished component", "[scc]"
) {
    // {1} is finished and popped before 2 is discovered, so 2 --> 1 does
    // not merge the components
    graph_t g;
    auto start = g.emplace_node(0);
    auto a = g.emplace_node(1);
    auto b = g.emplace_node(2);
    auto end = g.emplace_node(3);

    g.emplace_edge(start, a, "sa");
    g.emplace_edge(start, b, "sb");
    g.emplace_edge(a, end, "ae");
    g.emplace_edge(b, a, "ba");
    g.emplace_edge(b, end, "be");

    scc_set_t info(g);
    info.rebuild(start, end);

    REQUIRE(partition(info) == std::set<std::set<int>>{{0}, {1}, {2}, {3}});
    REQUIRE(info.component_id(end) == 0);
    REQUIRE(info.component_id(start) == 3);
}

TEST_CASE("SCC set ignores nodes outside the region", "[scc]") {
    graph_t g;
    auto outside = g.emplace_node(9);
    auto start = g.emplace_node(0);
    auto a = g.emplace_node(1);
    auto end = g.emplace_node(2);
    auto isolated = g.emplace_node(99);

    g.emplace_edge(outside, end, "oe");
    g.emplace_edge(start, a, "sa");
    g.emplace_edge(a, end, "ae");

    scc_set_t info(g);
    info.rebuild(start, end);

    REQUIRE(info.component_count() == 3);
    REQUIRE(partition(info) == std::set<std::set<int>>{{0}, {1}, {2}});
    REQUIRE(info.component(outside).empty());
    REQUIRE(info.component(isolated).empty());
    REQUIRE(!info.representative(outside).has_value());
    REQUIRE(!info.component_id(outside).has_value());
    REQUIRE(!info.same_component(outside, outside));
    REQUIRE(info.nodes().size() == 3);
}

TEST_CASE("SCC set const overloads", "[scc]") {
    graph_t g;
    auto nodes = build_two_sccs(g);
    auto start = nodes[0];
    auto a = nodes[1];
    auto end = nodes[5];

    scc_set_t info(g);
    info.rebuild(start, end);

    const scc_set_t &cinfo = info;
    scc_set_t::const_node_iter ca = a;
    REQUIRE(values(cinfo.component(ca)) == std::set<int>{1, 2});
    REQUIRE(cinfo.scc(ca) == info.component(a));
    REQUIRE(cinfo.same_component(ca, ca));
    REQUIRE(cinfo.representative(ca).has_value());
    REQUIRE(cinfo.component_root(ca) == cinfo.representative(ca));
    REQUIRE(cinfo.component_id(ca) == info.component_id(a));
}

TEST_CASE("SCC set is recomputed after graph changes", "[scc]") {
    graph_t g;
    auto start = g.emplace_node(0);
    auto a = g.emplace_node(1);
    auto b = g.emplace_node(2);
    auto end = g.emplace_node(3);

    g.emplace_edge(start, a, "sa");
    g.emplace_edge(a, b, "ab");
    g.emplace_edge(b, end, "be");

    scc_set_t info(g);
    info.rebuild(start, end);
    REQUIRE(partition(info) == std::set<std::set<int>>{{0}, {1}, {2}, {3}});
    REQUIRE(info.component_count() == 4);

    auto back = g.emplace_edge(b, a, "ba");
    info.rebuild(start, end);
    REQUIRE(partition(info) == std::set<std::set<int>>{{0}, {1, 2}, {3}});
    REQUIRE(info.component_count() == 3);
    REQUIRE(info.same_component(a, b));

    g.remove_edge(back);
    info.rebuild(start, end);
    REQUIRE(partition(info) == std::set<std::set<int>>{{0}, {1}, {2}, {3}});
    REQUIRE(info.component_count() == 4);
}

TEST_CASE("SCC set clear and partial clear", "[scc]") {
    graph_t g;
    auto nodes = build_two_sccs(g);
    auto start = nodes[0];
    auto a = nodes[1];
    auto end = nodes[5];

    scc_set_t info(g);
    info.rebuild(start, end);
    REQUIRE(info.component_count() == 4);

    SECTION("clear removes every component") {
        info.clear();
        REQUIRE(info.component_count() == 0);
        REQUIRE(info.components().empty());
        REQUIRE(info.nodes().empty());
        REQUIRE(info.component(start).empty());
        REQUIRE(!info.component_id(start).has_value());
    }

    SECTION("partial clear removes only the region between the nodes") {
        // region 1..5 contains {1,2}, {3,4} and {5}; component {0} remains
        info.clear(a, end);
        REQUIRE(info.component_count() == 1);
        REQUIRE(partition(info) == std::set<std::set<int>>{{0}});
        REQUIRE(info.nodes().size() == 1);
        REQUIRE(info.nodes().front() == start);
        REQUIRE(info.component(start).size() == 1);
        REQUIRE(info.component_id(start) == 0);
        REQUIRE(info.component(a).empty());
        REQUIRE(info.component(end).empty());
        REQUIRE(!info.component_id(a).has_value());
        REQUIRE(!info.component_id(end).has_value());
    }

    SECTION("partial clear of the whole region leaves no components") {
        info.clear(start, end);
        REQUIRE(info.component_count() == 0);
        REQUIRE(info.components().empty());
        REQUIRE(info.nodes().empty());
    }
}

TEST_CASE("SCC set matches reachability and reverse topological order on random regions", "[scc]") {
    std::mt19937 rng(0x5cc);
    std::uniform_int_distribution<int> node_count(2, 8);

    for (size_t iteration = 0; iteration < 100; ++iteration) {
        const int n = node_count(rng);
        graph_t g;
        std::vector<node_iter> nodes;
        nodes.reserve(n);
        for (int i = 0; i < n; ++i) nodes.push_back(g.emplace_node(i));

        auto add_edge = [&g, &nodes](int from, int to) {
            node_iter source = nodes[from];
            node_iter target = nodes[to];
            if (source->get_edge_target(target)
                != source->forward_edges().end()) {
                return;
            }
            g.emplace_edge(source, target, "e");
        };

        // The chain makes every node reachable from start and every node
        // but end have at least one outgoing edge.
        for (int i = 0; i + 1 < n; ++i) add_edge(i, i + 1);

        // Random extra edges: nothing enters start (0), nothing leaves end
        // (n - 1).
        const int extra = std::uniform_int_distribution<int>(0, n * n)(rng);
        for (int k = 0; k < extra; ++k) {
            int from = std::uniform_int_distribution<int>(0, n - 2)(rng);
            int to = std::uniform_int_distribution<int>(1, n - 1)(rng);
            add_edge(from, to);
        }

        // Reference: transitive closure of the graph
        std::vector<std::vector<bool>> reach(
            n, std::vector<bool>(n, false)
        );
        for (int i = 0; i < n; ++i) {
            reach[i][i] = true;
            for (auto edge : nodes[i]->forward_edges()) {
                reach[i][edge->target()->get_data()] = true;
            }
        }
        for (int k = 0; k < n; ++k) {
            for (int i = 0; i < n; ++i) {
                for (int j = 0; j < n; ++j) {
                    reach[i][j] =
                        reach[i][j] || (reach[i][k] && reach[k][j]);
                }
            }
        }

        std::vector<int> rep(n, -1);
        std::set<std::set<int>> expected_partition;
        for (int i = 0; i < n; ++i) {
            if (rep[i] != -1) continue;
            std::set<int> comp;
            for (int j = i; j < n; ++j) {
                if (reach[i][j] && reach[j][i]) {
                    rep[j] = i;
                    comp.insert(j);
                }
            }
            expected_partition.insert(comp);
        }

        scc_set_t info(g);
        info.rebuild(nodes[0], nodes[n - 1]);
        REQUIRE(partition(info) == expected_partition);
        REQUIRE(info.component_count() == expected_partition.size());

        // Every cross-component edge goes from a later component to an
        // earlier one: Tarjan emits components in reverse topological order.
        for (int from = 0; from < n; ++from) {
            for (auto edge : nodes[from]->forward_edges()) {
                int to = edge->target()->get_data();
                if (rep[from] == rep[to]) continue;
                REQUIRE(
                    info.component_id(nodes[to]).value()
                    < info.component_id(nodes[from]).value()
                );
            }
        }
    }
}

#ifndef NDEBUG
TEST_CASE("SCC debug checks", "[scc]") {
    SECTION("start node with incoming edges is rejected") {
        graph_t g;
        auto before = g.emplace_node(9);
        auto start = g.emplace_node(0);
        auto end = g.emplace_node(1);
        g.emplace_edge(before, start, "bs");
        g.emplace_edge(start, end, "se");

        scc_set_t info(g);
        REQUIRE_THROWS_AS(info.rebuild(start, end), helpers::assertion_error);
    }

    SECTION("end node with outgoing edges is rejected") {
        graph_t g;
        auto start = g.emplace_node(0);
        auto end = g.emplace_node(1);
        auto after = g.emplace_node(9);
        g.emplace_edge(start, end, "se");
        g.emplace_edge(end, after, "ea");

        scc_set_t info(g);
        REQUIRE_THROWS_AS(info.rebuild(start, end), helpers::assertion_error);
    }

    SECTION("unreachable end node is rejected") {
        graph_t g;
        auto start = g.emplace_node(0);
        auto a = g.emplace_node(1);
        auto b = g.emplace_node(2);
        auto end = g.emplace_node(3);
        g.emplace_edge(start, a, "sa");
        g.emplace_edge(a, b, "ab");
        g.emplace_edge(b, a, "ba");

        scc_set_t info(g);
        REQUIRE_THROWS_AS(info.rebuild(start, end), helpers::assertion_error);
    }

    SECTION("dead-end node that is not the end is rejected") {
        graph_t g;
        auto start = g.emplace_node(0);
        auto dead = g.emplace_node(1);
        auto end = g.emplace_node(2);
        g.emplace_edge(start, dead, "sd");
        g.emplace_edge(start, end, "se");

        scc_set_t info(g);
        REQUIRE_THROWS_AS(info.rebuild(start, end), helpers::assertion_error);
    }
}
#endif
