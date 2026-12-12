#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#include "optimize/common.hpp"
#include "optimize/diff.hpp"
#include "tools/graph.hpp"
#include "tools/macro_template.hpp"
#include "tools/to_dot.hpp"

namespace optimize::cfg {

/**
 * template implementation of ControlFlowGraph.
 *
 * Expects 3 types of objects:
 *   FuncT       (function) a container for operations
 *   OpT         (operation) a variant of any instructions
 *   InsT        (instruction) concrete instruction
 *
 * Function is any type defines:
 *   get_id()    return unique integer identifier of function
 *   get_name()  return human-redable name of function
 *   get_ops()   return vector of OpT
 *
 * Operation is any type defines:
 *   repr()      human-readable representation of instruction
 *
 * Instruction is any type for which defined overload of:
 *   label_id<InsT>()  returns the id of label (defined only for labels)
 *   jump_to<InsT>()   returns struct containes true and false label ids
 *                     (defined only for jump instructions)
 *   call_of<InsT>()   returns function id to call (defined only for calls).
 *                     returns nullopt, if function id is not known
 *   ret_of<InsT>()    returns whether the instruction returns from function
 *                     (defined only for return instructions)
 */

enum class NodeKind { Block, Start, End };

template <typename OpT, typename... InsT>
    requires OperationType<OpT, InsT...>
struct cfg_node_data {
    constexpr static const LabelId empty_label_id = -1;

    cfg_node_data() = default;
    cfg_node_data(NodeKind k) : kind(k) {}
    cfg_node_data(unsigned start) : start_pos(start) {}

    NodeKind kind = NodeKind::Block;
    unsigned start_pos = -1;
    unsigned end_pos = -1;

    unsigned size() const { return end_pos - start_pos; }
};

struct cfg_edge_data {
    enum Kind { FallThrow, True, False, Always };
    Kind kind;
    std::optional<FunctionId> fn_id;
};

template <typename OpT, typename... InsT>
    requires OperationType<OpT, InsT...>
using cfg_graph_t =
    tools::orgraph_t<cfg_node_data<OpT, InsT...>, cfg_edge_data>;

#define FUNC_TEMPLATE                                         \
    template <typename FuncT, typename OpT, typename... InsT> \
        requires FuncionType<FuncT, OpT, InsT...>
#define CFG_TYPE  CFG<FuncT, OpT, InsT...>
#define FUNC_TYPE Function<FuncT, OpT, InsT...>

FUNC_TEMPLATE
struct Function {
    using graph = cfg_graph_t<OpT, InsT...>;
    using node = graph::node_iter;
    using edge = graph::edge_iter;
    using ndata = cfg_node_data<OpT, InsT...>;
    using edata = cfg_edge_data;

    struct func_view {
        const FUNC_TYPE &fn;

        auto nodes() const {
            std::vector<FUNC_TYPE::node> nodes(fn.gr_nodes);
            nodes.push_back(fn.start);
            nodes.push_back(fn.end);
            return helpers::indirect_range{std::move(nodes)};
        }

        auto edges() const { return helpers::indirect_range{fn.gr_edges}; }
    };

    struct node_view {
        FUNC_TYPE &fn;
        node n;

        OpT *begin() {
            return const_cast<OpT *>(
                const_cast<const node_view &>(*this).begin()
            );
        }
        OpT *end() {
            return const_cast<OpT *>(
                const_cast<const node_view &>(*this).end()
            );
        }
        const OpT *begin() const {
            return &*fn.function.get_ops().begin() + n->get_data().start_pos;
        }
        const OpT *end() const {
            return &*fn.function.get_ops().begin() + n->get_data().end_pos;
        }

        constexpr unsigned size() const { return n->get_data().size(); }

        const OpT &operator[](signed idx) const {
            if (idx >= 0) return *(begin() + idx);
            return *(end() + idx);
        }
        OpT &operator[](signed idx) {
            if (idx >= 0) return *(begin() + idx);
            return *(end() + idx);
        }
    };

    graph &gr;
    const FuncT &function;
    node start;
    node end;
    std::vector<node> gr_nodes;
    std::vector<edge> gr_edges;

    Function(graph &g, const FuncT &fn, node s, node e) :
        gr(g), function(fn), start(s), end(e) {}

    Function(const Function &) = delete;
    Function(Function &&) = delete;
    Function &operator=(const Function &) = delete;
    Function &operator=(Function &&) = delete;

    ~Function() {
        clear();
        gr.remove_node(start);
        gr.remove_node(end);
    }

    node_view itearte_node(node n) { return {*this, n}; }
    const node_view itearte_node(node n) const { return {*this, n}; }

    void rebuild();
    void clear();

    void snap_delete_node(node nd, Diff<OpT, InsT...> &diff) const;

    void make_subgraph(helpers::DOT &) const;
    void make_subgraph(helpers::DOT &, const Diff<OpT, InsT...> &) const;
};

FUNC_TEMPLATE
class CFG : public cfg_graph_t<OpT, InsT...> {
  public:
    using graph = cfg_graph_t<OpT, InsT...>;
    using node = graph::node_iter;
    using edge = graph::edge_iter;
    using ndata = cfg_node_data<OpT, InsT...>;
    using edata = cfg_edge_data;
    using fn_t = FUNC_TYPE;

    fn_t &add_function(const FuncT &fn);
    fn_t &get_function(FunctionId);
    void remove_function(FunctionId);

    helpers::DOT make_dot() const;

  private:
    std::unordered_map<FunctionId, fn_t> functions;
};

FUNC_TEMPLATE
void FUNC_TYPE::clear() {
    for (auto &e : gr_edges) gr.remove_edge(e);
    for (auto &n : gr_nodes) gr.remove_node(n);
    gr_edges.clear();
    gr_nodes.clear();
}

FUNC_TEMPLATE
void FUNC_TYPE::snap_delete_node(node nd, Diff<OpT, InsT...> &diff) const {
    ndata &data = nd->get_data();
    diff.delete_ops(data.start_pos, data.end_pos);
}

FUNC_TEMPLATE
void FUNC_TYPE::rebuild() {
    clear();

    struct context {
        unsigned idx = 0;
        node cur;
        std::unordered_map<unsigned, node> labels;
    };

    context ctx;
    ctx.cur = gr.emplace_node((unsigned)0);
    gr_nodes.push_back(ctx.cur);

    auto link_blocks =
        [this](node a, node b, edata data = edata{edata::FallThrow}) {
            gr_edges.push_back(gr.emplace_edge(a, b, std::move(data)));
        };

    auto new_block = [this, &ctx, &link_blocks](
                         unsigned start,
                         bool fallthrow = false,
                         std::optional<FunctionId> call_fn = std::nullopt
                     ) {
        ndata &data = ctx.cur->get_data();
        if (data.start_pos == start && fallthrow) return;
        node prev = ctx.cur;
        ctx.cur->get_data().end_pos = start;
        ctx.cur = gr.emplace_node(start);
        gr_nodes.push_back(ctx.cur);
        if (fallthrow) {
            if (call_fn)
                link_blocks(prev, ctx.cur, edata{edata::FallThrow, *call_fn});
            else link_blocks(prev, ctx.cur);
        }
    };

    link_blocks(start, ctx.cur);

    // go throw instructions and divide flat vector into blocks
    for (const OpT &op : function.get_ops()) {
        std::visit(
            [&ctx, &new_block](const auto &ins) {
                using T = std::decay_t<decltype(ins)>;
                static_assert(InstructionType<T>);

                if constexpr (is_label_v<T>) {
                    new_block(ctx.idx, true);
                    ctx.labels[label_id(ins)] = ctx.cur;
                } else if constexpr (is_call_v<T>) {
                    new_block(ctx.idx + 1, true, call_of(ins));
                } else if constexpr (is_jump_v<T> || is_ret_v<T>) {
                    new_block(ctx.idx + 1);
                }
            },
            op.value()
        );
        ctx.idx += 1;
    }

    // manually handle last block
    if (ctx.cur->get_data().start_pos == ctx.idx) {
        if (!ctx.cur->backward_edges().empty()) gr_edges.pop_back();
        gr.remove_node(ctx.cur);
        gr_nodes.pop_back();
    } else {
        ctx.cur->get_data().end_pos = ctx.idx;
    }

    for (auto &n : gr_nodes) {
        ndata &data = n->get_data();
        if (data.start_pos == data.end_pos) continue;
        const OpT &op = function.get_ops()[data.end_pos - 1];
        std::visit(
            [this, n, &ctx, &link_blocks](const auto &ins) {
                using T = std::decay_t<decltype(ins)>;
                if constexpr (is_ret_v<T>) {
                    link_blocks(n, end);
                } else if constexpr (is_jump_v<T>) {
                    auto targets = jump_to(ins);
                    if (targets[0] == targets[1]) {
                        link_blocks(
                            n, ctx.labels[targets[0]], edata{edata::Always}
                        );
                    } else {
                        link_blocks(
                            n, ctx.labels[targets[0]], edata{edata::True}
                        );
                        link_blocks(
                            n, ctx.labels[targets[1]], edata{edata::False}
                        );
                    }
                }
            },
            op.value()
        );
    }
}

FUNC_TEMPLATE
CFG_TYPE::fn_t &CFG_TYPE::get_function(FunctionId id) {
    return functions.find(id)->second;
}

FUNC_TEMPLATE
CFG_TYPE::fn_t &CFG_TYPE::add_function(const FuncT &func) {
    remove_function(func.get_id());

    auto it = functions.try_emplace(
        func.get_id(),
        static_cast<fn_t::graph &>(*this),
        func,
        this->emplace_node(NodeKind::Start),
        this->emplace_node(NodeKind::End)
    );

    fn_t &fn = it.first->second;
    fn.rebuild();
    return fn;
}

FUNC_TEMPLATE
void CFG_TYPE::remove_function(FunctionId id) {
    if (auto it = functions.find(id); it != functions.end()) {
        it->second.clear();
        functions.erase(it);
    }
}

FUNC_TEMPLATE
void FUNC_TYPE::make_subgraph(helpers::DOT &dot) const {
    dot.add_view(
        func_view(*this),
        [this](const auto &n) -> helpers::DOTList {
            const ndata &data = n.get_data();
            if (data.kind == NodeKind::Start)
                return {
                    {"label", std::format("start {}", function.get_name())},
                    {"shape", "ellipse"}
                };
            if (data.kind == NodeKind::End)
                return {
                    {"label", std::format("end {}", function.get_name())},
                    {"shape", "ellipse"}
                };
            std::string body;
            for (unsigned i = data.start_pos; i < data.end_pos; ++i) {
                body += function.get_ops()[i].repr() + '\n';
            }
            return {{"label", body}};
        },
        [this](const auto &e) -> helpers::DOTList {
            const auto &data = e.get_data();

            std::string label;
            switch (data.kind) {
            case cfg_edge_data::True: label = "T"; break;
            case cfg_edge_data::False: label = "F"; break;
            case cfg_edge_data::FallThrow:
            case cfg_edge_data::Always:
            default: label = ""; break;
            }

            return {{"label", std::move(label)}};
        }
    );
}

FUNC_TEMPLATE
void FUNC_TYPE::make_subgraph(
    helpers::DOT &dot, const Diff<OpT, InsT...> &d
) const {
    std::unordered_map<unsigned, std::string_view> color;
    std::unordered_map<unsigned, std::vector<std::string>> added;
    std::unordered_map<unsigned, std::string> replace;

    for (const auto &entry : d.entries()) {
        if (const auto *del = std::get_if<diff::Delete>(&entry)) {
            for (unsigned i = del->start; i < del->end; ++i) color[i] = "red";
        } else if (
            const auto *rep = std::get_if<diff::Replace<OpT, InsT...>>(&entry)
        ) {
            for (unsigned i = 0; i < rep->ops.size(); ++i) {
                color[rep->pos + i] = "orange";
                replace[rep->pos + i] = rep->ops[i].repr();
            }
        } else if (
            const auto *ins = std::get_if<diff::Insert<OpT, InsT...>>(&entry)
        ) {
            for (const OpT &op : ins->ops) added[ins->pos].push_back(op.repr());
        }
    }

    dot.add_view(
        func_view(*this),
        [this,
         replace = std::move(replace),
         color = std::move(color),
         added = std::move(added)](const auto &n) -> helpers::DOTList {
            const ndata &data = n.get_data();
            if (data.kind == NodeKind::Start)
                return {
                    {"label", std::format("start {}", function.get_name())},
                    {"shape", "ellipse"}
                };
            if (data.kind == NodeKind::End)
                return {
                    {"label", std::format("end {}", function.get_name())},
                    {"shape", "ellipse"}
                };

            auto append_added = [&added](std::string &body, unsigned gap) {
                auto it = added.find(gap);
                if (it == added.end()) return;
                for (const std::string &line : it->second)
                    body += std::format(
                        "<FONT COLOR=\"green\">{}</FONT><BR/>",
                        helpers::dot_html_escape(line)
                    );
            };

            std::string body;
            // the gap before a block belongs to that block, so a gap on a
            // boundary between two blocks is printed exactly once
            append_added(body, data.start_pos);
            for (unsigned i = data.start_pos; i < data.end_pos; ++i) {
                if (i != data.start_pos) append_added(body, i);
                auto col_it = color.find(i);
                auto rep_it = replace.find(i);
                body += std::format(
                    "<FONT COLOR=\"{}\">{}</FONT><BR/>",
                    col_it == color.end() ? "black" : col_it->second,
                    rep_it == replace.end()
                        ? helpers::dot_html_escape(function.get_ops()[i].repr())
                        : helpers::dot_html_escape(rep_it->second)
                );
            }
            // the gap after the last instruction has no following block
            if (data.end_pos != data.start_pos
                && data.end_pos == function.get_ops().size())
                append_added(body, data.end_pos);

            return {{"html", std::move(body)}};
        },
        [this](const auto &e) -> helpers::DOTList {
            const auto &data = e.get_data();

            std::string label;
            switch (data.kind) {
            case cfg_edge_data::True: label = "T"; break;
            case cfg_edge_data::False: label = "F"; break;
            case cfg_edge_data::FallThrow:
            case cfg_edge_data::Always:
            default: label = ""; break;
            }

            return {{"label", std::move(label)}};
        }
    );
}

FUNC_TEMPLATE helpers::DOT CFG_TYPE::make_dot() const {
    helpers::DOT dot;
    dot.set_graph_attrs({{"splines", "polyline"}, {"overlap", "false"}});
    dot.set_node_attrs({{"shape", "record"}});
    return dot;
}

#undef FUNC_TEMPLATE
#undef CFG_TYPE
#undef FUNC_TYPE

}; // namespace optimize::cfg