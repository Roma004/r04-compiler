#include <algorithm>
#include <array>
#include <catch2/catch_all.hpp>
#include <catch2/catch_test_macros.hpp>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "tools/graph.hpp"

namespace {

using graph_t = tools::orgraph_t<int, std::string>;
using tools::graph::InspectDirection;
using tools::graph::InspectType;

using edge_iter = graph_t::edge_iter;
using node_iter = graph_t::node_iter;

// Tag types for the template test case — one per combination of
// traversal type and direction
struct dfs_fwd {
    static constexpr InspectType type = InspectType::DFS;
    static constexpr InspectDirection dir = InspectDirection::FORWARD;
};
struct dfs_bwd {
    static constexpr InspectType type = InspectType::DFS;
    static constexpr InspectDirection dir = InspectDirection::BACKWARD;
};
struct bfs_fwd {
    static constexpr InspectType type = InspectType::BFS;
    static constexpr InspectDirection dir = InspectDirection::FORWARD;
};
struct bfs_bwd {
    static constexpr InspectType type = InspectType::BFS;
    static constexpr InspectDirection dir = InspectDirection::BACKWARD;
};
// The post order is defined by the order the nodes are taken out of the
// queue, so it is only meaningful for the depth first traverse
struct dfs_fwd_post {
    static constexpr InspectType type = InspectType::DFS_POST;
    static constexpr InspectDirection dir = InspectDirection::FORWARD;
};
struct dfs_bwd_post {
    static constexpr InspectType type = InspectType::DFS_POST;
    static constexpr InspectDirection dir = InspectDirection::BACKWARD;
};

// Builds the diamond
//
//       1
//      / \
//     2   3
//      \ /
//       4
//
// - node 1 reaches every other node along forward edges
// - node 4 reaches every other node along backward edges
std::array<node_iter, 4> build_diamond(graph_t &g) {
    node_iter a = g.emplace_node(1);
    node_iter b = g.emplace_node(2);
    node_iter c = g.emplace_node(3);
    node_iter d = g.emplace_node(4);
    g.emplace_edge(a, b, "ab");
    g.emplace_edge(a, c, "ac");
    g.emplace_edge(b, d, "bd");
    g.emplace_edge(c, d, "cd");
    return {a, b, c, d};
}

// Builds the chain
//
//       1 --> 2 --> 3
//
// returns the iterators to the first and the last nodes of it
std::pair<node_iter, node_iter> build_chain(graph_t &g) {
    node_iter n1 = g.emplace_node(1);
    node_iter n2 = g.emplace_node(2);
    node_iter n3 = g.emplace_node(3);
    g.emplace_edge(n1, n2, "12");
    g.emplace_edge(n2, n3, "23");
    return {n1, n3};
}

} // namespace

#define INSPECT_ARGS int &n1, std::string &e, int &n2, bool is_visited
#define INSPECT_ITER_ARGS \
    node_iter n1, edge_iter e, node_iter n2, bool is_visited

TEMPLATE_TEST_CASE(
    "graph traverse inspect",
    "[graph][traverse]",
    dfs_fwd,
    dfs_bwd,
    bfs_fwd,
    bfs_bwd,
    dfs_fwd_post,
    dfs_bwd_post
) {
    constexpr auto type = TestType::type;
    constexpr auto dir = TestType::dir;

    SECTION("traversal visits every node reachable from the start") {
        graph_t g;
        auto &&[a, b, c, d] = build_diamond(g);

        // Start from the node that sees all others in the given direction
        node_iter start = (dir == InspectDirection::FORWARD) ? a : d;

        // Every node except the start is expected to be discovered
        std::vector<int> expected;
        for (auto it = g.begin(); it != g.end(); ++it) {
            if (it == start) continue;
            expected.push_back(it->get_data());
        }

        std::vector<int> discovered;
        g.template traverse<type, dir>(start, [&](INSPECT_ARGS) {
            if (!is_visited) discovered.push_back(n2);
            return true;
        });

        std::sort(expected.begin(), expected.end());
        std::sort(discovered.begin(), discovered.end());

        REQUIRE(discovered == expected);
    }

    SECTION("backward traversal from any node reaches the start") {
        if constexpr (dir == InspectDirection::BACKWARD) {
            graph_t g;
            auto &&[a, b, c, d] = build_diamond(g);

            // From any node except the start going backward the traversal
            // must eventually reach the start node 1
            for (auto start : {b, c, d}) {
                std::vector<int> discovered;
                g.template traverse<type, dir>(start, [&](INSPECT_ARGS) {
                    if (!is_visited) discovered.push_back(n2);
                    return true;
                });
                REQUIRE(
                    std::count(discovered.begin(), discovered.end(), 1) == 1
                );
            }
        }
    }

    SECTION("unreachable nodes are not reported") {
        graph_t g;
        auto &&[a, b, c, d] = build_diamond(g);
        g.emplace_node(123);

        node_iter start = (dir == InspectDirection::FORWARD) ? a : d;

        std::vector<int> discovered;
        g.template traverse<type, dir>(start, [&](INSPECT_ARGS) {
            if (!is_visited) discovered.push_back(n2);
            return true;
        });

        REQUIRE(std::count(discovered.begin(), discovered.end(), 99) == 0);
        REQUIRE(std::count(discovered.begin(), discovered.end(), 100) == 0);
    }

    SECTION("single node produces no handle calls") {
        graph_t g;
        auto a = g.emplace_node(123);

        int calls = 0;
        g.template traverse<type, dir>(a, [&](INSPECT_ITER_ARGS) {
            (void)n1;
            (void)e;
            (void)n2;
            (void)is_visited;
            ++calls;
            return true;
        });

        REQUIRE(calls == 0);
    }

    SECTION("each traversed edge is reported at most once") {
        graph_t g;
        auto &&[a, b, c, d] = build_diamond(g);

        // Start from the node that sees all others in the given direction
        node_iter start = (dir == InspectDirection::FORWARD) ? a : d;

        std::vector<edge_iter> reported;
        g.template traverse<type, dir>(start, [&](INSPECT_ITER_ARGS) {
            reported.push_back(e);
            return true;
        });

        // No edge may appear twice in the reported sequence
        std::set<std::string> seen;
        for (auto e : reported) { REQUIRE(seen.insert(e->get_data()).second); }

        REQUIRE(reported.size() == 4);
    }

    SECTION("an already visited node is reported as visited") {
        graph_t g;
        auto &&[a, b, c, d] = build_diamond(g);

        // Start from the node that sees all others in the given direction
        node_iter start = (dir == InspectDirection::FORWARD) ? a : d;

        int visited_calls = 0;
        g.template traverse<type, dir>(start, [&](INSPECT_ARGS) {
            if (is_visited) ++visited_calls;
            return true;
        });

        // node 4 is reached by both node 2 and node 3: the second edge leads
        // to the node, which is handled already, so it is reported as visited
        REQUIRE(visited_calls == 1);
    }

    SECTION("the start node is never reported as the node2") {
        graph_t g;
        auto &&[a, b, c, d] = build_diamond(g);

        node_iter start = (dir == InspectDirection::FORWARD) ? a : d;
        int start_data = start->get_data();

        g.template traverse<type, dir>(start, [&](INSPECT_ITER_ARGS) {
            // the node, the traverse starts from, is reached through no edge,
            // so it is never reported as the node, an edge leads to
            REQUIRE(n2->get_data() != start_data);
            return true;
        });
    }

    SECTION("node1 and node2 follow the direction of the traverse") {
        graph_t g;
        auto &&[a, b, c, d] = build_diamond(g);

        node_iter start = (dir == InspectDirection::FORWARD) ? a : d;

        g.template traverse<type, dir>(start, [&](INSPECT_ITER_ARGS) {
            // for FORWARD node1 is the source of the edge and for BACKWARD
            // node1 is its target
            if constexpr (dir == InspectDirection::FORWARD) {
                REQUIRE(n1 == e->source());
            } else {
                REQUIRE(n1 == e->target());
            }
            // node2 is the node on the other side of the edge
            if constexpr (dir == InspectDirection::FORWARD) {
                REQUIRE(n2 == e->target());
            } else {
                REQUIRE(n2 == e->source());
            }
            return true;
        });
    }

    SECTION("the handle status stops the traverse") {
        graph_t g;
        auto &&[a, b, c, d] = build_diamond(g);

        node_iter start = (dir == InspectDirection::FORWARD) ? a : d;

        std::vector<std::string> reported;
        g.template traverse<type, dir>(start, [&](INSPECT_ARGS) {
            reported.push_back(e);
            return false;
        });

        // the very first edge stops the traverse, so nothing else is reported
        REQUIRE(reported.size() == 1);
    }

    SECTION("the data overload reports the same sequence") {
        graph_t g;
        auto &&[a, b, c, d] = build_diamond(g);

        node_iter start = (dir == InspectDirection::FORWARD) ? a : d;

        std::vector<std::string> reported;
        g.template traverse<type, dir>(start, [&](INSPECT_ITER_ARGS) {
            reported.push_back(e->get_data());
            return true;
        });

        std::vector<std::string> data_reported;
        g.template traverse<type, dir>(
            start, [&](int &, std::string &e, int &, bool) {
                data_reported.push_back(e);
                return true;
            }
        );

        REQUIRE(data_reported == reported);
    }

    SECTION("the const overload reports the same sequence") {
        graph_t g;
        auto &&[a, b, c, d] = build_diamond(g);

        node_iter start = (dir == InspectDirection::FORWARD) ? a : d;

        std::vector<std::string> reported;
        g.template traverse<type, dir>(start, [&](INSPECT_ITER_ARGS) {
            reported.push_back(e->get_data());
            return true;
        });

        std::vector<std::string> const_reported;
        const graph_t &cg = g;
        cg.template traverse<type, dir>(
            start, [&](const int &, const std::string &e, const int &, bool) {
                const_reported.push_back(e);
                return true;
            }
        );

        REQUIRE(const_reported == reported);
    }
}

// In the post order an edge, that discovers a node, is reported only after
// every edge of that node was reported: the node is handled entirely before
// the edge, that reached it
TEMPLATE_TEST_CASE(
    "graph traverse inspect post order",
    "[graph][traverse]",
    dfs_fwd_post,
    dfs_bwd_post
) {
    constexpr auto type = TestType::type;
    constexpr auto dir = TestType::dir;

    SECTION("the edge, that leads to a node, is reported after its own edges") {
        graph_t g;
        auto &&[a, b, c, d] = build_diamond(g);

        node_iter start = (dir == InspectDirection::FORWARD) ? a : d;

        std::vector<std::string> reported;
        g.template traverse<type, dir>(start, [&](INSPECT_ARGS) {
            reported.push_back(e);
            return true;
        });

        REQUIRE(reported.size() == 4);

        auto pos = [&reported](const std::string &name) {
            auto it = std::find(reported.begin(), reported.end(), name);
            REQUIRE(it != reported.end());
            return it;
        };

        // for every node, the edges, that lead to it, are reported after the
        // edges of the node itself
        if constexpr (dir == InspectDirection::FORWARD) {
            REQUIRE(pos("bd") < pos("ab"));
            REQUIRE(pos("cd") < pos("ac"));
        } else {
            REQUIRE(pos("ab") < pos("bd"));
            REQUIRE(pos("ac") < pos("cd"));
        }
    }

    SECTION("the order is the reverse of the pre order node visits") {
        graph_t g;
        auto &&[n1, n3] = build_chain(g);

        // the chain is traversed from the node, that sees every other one in
        // the given direction
        node_iter start = (dir == InspectDirection::FORWARD) ? n1 : n3;

        std::vector<int> pre_order;
        g.template traverse<InspectType::DFS, dir>(start, [&](INSPECT_ARGS) {
            if (!is_visited) pre_order.push_back(n2);
            return true;
        });

        std::vector<int> post_order;
        g.template traverse<type, dir>(start, [&](INSPECT_ARGS) {
            if (!is_visited) post_order.push_back(n2);
            return true;
        });

        REQUIRE(pre_order.size() == 2);
        REQUIRE(post_order.size() == 2);
        std::reverse(post_order.begin(), post_order.end());
        REQUIRE(post_order == pre_order);
    }

    SECTION("a single edge is reported at the end of the traverse") {
        graph_t g;
        auto n1 = g.emplace_node(1);
        auto n2 = g.emplace_node(2);
        g.emplace_edge(n1, n2, "only");

        // the edge cannot be reported before the node it leads to is handled,
        // and that node has no edges of its own, so it is the only call
        node_iter start = (dir == InspectDirection::FORWARD) ? n1 : n2;

        std::vector<std::pair<std::string, bool>> reported;
        g.template traverse<type, dir>(start, [&](INSPECT_ARGS) {
            reported.emplace_back(e, is_visited);
            return true;
        });

        // the edge discovered the node, it leads to
        REQUIRE(reported ==
                std::vector<std::pair<std::string, bool>>{{"only", false}});
    }
}

TEST_CASE("graph traverse defaults", "[graph][traverse]") {
    SECTION("the default type is the depth first pre order traverse") {
        graph_t g;
        auto &&[a, b, c, d] = build_diamond(g);

        std::vector<std::string> defaulted;
        g.traverse(a, [&](INSPECT_ARGS) {
            defaulted.push_back(e);
            return true;
        });

        std::vector<std::string> explicit_;
        g.template traverse<InspectType::DFS, InspectDirection::FORWARD>(
            a, [&](INSPECT_ARGS) {
                explicit_.push_back(e);
                return true;
            }
        );

        REQUIRE(defaulted == explicit_);
    }
}
