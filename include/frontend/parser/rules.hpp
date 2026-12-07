#pragma once

#include "frontend/ast/types.hpp"
#include "frontend/parser/context.hpp"
#include "frontend/parser/source_map.hpp"
#include <format>
#include <type_traits>

namespace frontend::parser {

using node = ast::Ast::node_iter;
using list = std::vector<node>;
using str = std::string_view;

#define CTX ParserContext &ctx

// Both macros attach the name of the file being parsed to the location they
// produce. The grammar rules only ever obtain locations through them and the
// node helpers below, so no rule has to name the file explicitly.
#define sv2loc(sv)  ctx.src_map.locate(sv)
#define CURRENT_LOC ctx.src_map.current_location()

using namespace ast;

template <typename T, typename... Args>
inline node create_node(CTX, const SourceLocation &loc, Args &&...args) {
    // A node created from a real token keeps that token's file; a synthetic
    // node (with a zero location) inherits the file being parsed right now.
    SourceLocation tagged = loc;
    if (tagged.filename.empty()) tagged.filename = ctx.src_map.filename;
    return ctx.ast->emplace_node(
        node_t::create<T>(tagged, std::forward<Args &&>(args)...)
    );
}

template <typename T> inline node create_from_sv(CTX, str sv) {
    return ctx.ast->emplace_node(node_t::create<T>(sv2loc(sv), sv));
}

template <typename T> inline node create_kwd(CTX, str sv, char) {
    return ctx.ast->emplace_node(node_t::create<T>(sv2loc(sv)));
}

inline std::vector<node> create_list(node n) { return std::vector<node>{n}; }

inline node make_root(CTX) {
    // A nested (`#include`) parse reuses the root of the file that pulled the
    // included one in, so all the files of an include chain share one tree.
    if (ctx.include_depth > 0) return ctx.ast->get_root();
    auto root = ctx.ast->emplace_node(ast::node_t::create_root());
    root->get_data().loc = CURRENT_LOC;
    ctx.ast->set_root(root);
    return root;
}

inline node make_decl(CTX, node type, str id) {
    auto res = create_node<types::Declare>(ctx, sv2loc(id), id);
    ctx.ast->emplace_edge(res, type, 0);
    return res;
}

inline node make_fn_decl(CTX, node decl, char, list &&args, char) {
    auto res = create_node<types::Function>(ctx, decl->get_data().loc);
    ctx.ast->emplace_edge(res, decl, types::Function::DECL);
    int idx = types::Function::ARG0;
    for (auto arg : args) { ctx.ast->emplace_edge(res, arg, idx++); }
    return res;
}

inline node make_struct_def(CTX, str sv, str id) {
    auto type = create_node<types::TypeSpec>(ctx, sv2loc(id), id);
    auto res = create_node<types::Structure>(ctx, sv2loc(id));
    ctx.ast->emplace_edge(res, type, types::Structure::TYPE);
    return res;
}

inline node make_struct_decl(CTX, str sv, str id, str, list &&fields, char) {
    auto def = make_struct_def(ctx, sv, id);
    def->get_data().get<types::Structure>().has_body = true;
    int idx = types::Structure::FIELD0;
    for (auto field : fields) { ctx.ast->emplace_edge(def, field, idx++); }
    return def;
}

inline node make_block(CTX, str sv, list &&lst, char) {
    auto res = create_node<types::Block>(ctx, sv2loc(sv));
    for (auto stmt : lst) {
        ctx.ast->emplace_edge(res, stmt, res->forward_edges().size());
    }
    return res;
}

inline node make_address(CTX, str sv, node value) {
    auto res = create_node<types::Addr>(ctx, sv2loc(sv));
    ctx.ast->emplace_edge(res, value, 0);
    return res;
}

inline node make_dereference(CTX, str sv, node value) {
    auto res = create_node<types::Deref>(ctx, sv2loc(sv));
    ctx.ast->emplace_edge(res, value, 0);
    return res;
}

inline node make_subscript(CTX, node lv, str sv, node rv, char) {
    auto res = create_node<types::Subscript>(ctx, sv2loc(sv));
    ctx.ast->emplace_edge(res, lv, types::Subscript::VALUE);
    ctx.ast->emplace_edge(res, rv, types::Subscript::IDX);
    return res;
}

inline node make_edge_member(CTX, node base, str, str id) {
    auto res = create_node<types::Get>(ctx, sv2loc(id), id);
    auto deref = create_node<types::Deref>(ctx, sv2loc(id));
    ctx.ast->emplace_edge(deref, base, types::Deref::BASE);
    ctx.ast->emplace_edge(res, deref, types::Get::BASE);
    return res;
}

inline node make_dot_member(CTX, node base, str, str id) {
    auto res = create_node<types::Get>(ctx, sv2loc(id), id);
    ctx.ast->emplace_edge(res, base, 0);
    return res;
}

inline node make_cast(CTX, char, node type, char, node expr) {
    auto res = create_node<types::Cast>(ctx, type->get_data().loc);
    ctx.ast->emplace_edge(res, type, types::Cast::TYPE);
    ctx.ast->emplace_edge(res, expr, types::Cast::VALUE);
    return res;
}

inline node make_if(CTX, str kw, char, node cond, char, node then_branch) {
    auto res = create_node<types::If>(ctx, sv2loc(kw));
    ctx.ast->emplace_edge(res, cond, types::If::COND);
    ctx.ast->emplace_edge(res, then_branch, types::If::IF_STMT);
    return res;
}

inline node make_if_else(
    CTX, str kw, char, node cond, char, node then_branch, str, node else_branch
) {
    auto res = create_node<types::If>(ctx, sv2loc(kw));
    ctx.ast->emplace_edge(res, cond, types::If::COND);
    ctx.ast->emplace_edge(res, then_branch, types::If::IF_STMT);
    ctx.ast->emplace_edge(res, else_branch, types::If::ELSE_STMT);
    return res;
}

inline node make_return(CTX, str kw, node value, char) {
    auto res = create_node<types::Return>(ctx, sv2loc(kw));
    ctx.ast->emplace_edge(res, value, 0);
    return res;
}

inline node make_call(CTX, node callee, char, list &&args, char) {
    auto res = create_node<types::Call>(ctx, callee->get_data().loc);
    ctx.ast->emplace_edge(res, callee, types::Call::EXPR);
    int idx = types::Call::ARG0;
    for (auto arg : args) { ctx.ast->emplace_edge(res, arg, idx++); }
    return res;
}

inline node make_macro(CTX, char, str name, char, list &&args, char) {
    auto res = create_node<types::Macro>(ctx, sv2loc(name), name);
    int idx = types::Macro::ARG0;
    for (auto arg : args) {
        auto type =
            create_node<types::TypeSpec>(ctx, arg->get_data().loc, "uint64_t");
        auto cast = make_cast(ctx, 0, type, 0, arg);
        ctx.ast->emplace_edge(res, cast, idx++);
    }
    return res;
}

// clang-format off
inline node make_for(
    CTX, str kw, char,
    list init, char,
    std::optional<node> cond, char,
    list step, char,
    node body
) {
    auto res = create_node<types::For>(ctx, sv2loc(kw));
    auto init_node = create_node<types::ForInit>(ctx, CURRENT_LOC);
    auto step_node = create_node<types::ForStep>(ctx, CURRENT_LOC);
    ctx.ast->emplace_edge(res, init_node, types::For::INIT);
    if (cond.has_value()) {
        ctx.ast->emplace_edge(res, cond.value(), types::For::COND);
    }
    ctx.ast->emplace_edge(res, step_node, types::For::STEP);
    ctx.ast->emplace_edge(res, body, types::For::STMT);
    if (!init.empty()) {
        init_node->get_data().loc = init[0]->get_data().loc;
        for (auto n : init) {
            ctx.ast->emplace_edge(
                init_node, n, init_node->forward_edges().size()
            );
        }
    }
    if (!step.empty()) {
        step_node->get_data().loc = step[0]->get_data().loc;
        for (auto n : step) {
            ctx.ast->emplace_edge(
                step_node, n, step_node->forward_edges().size()
            );
        }
    }
    return res;
}
// clang-format on

inline node add_const_to_type(CTX, str sv, node type) {
    // TODO: if already add, insert warning
    type->get_data().get<types::TypeSpec>().add_const();
    return type;
}

inline node add_deref(CTX, node type, str sv) {
    auto child = create_node<types::Ptr>(ctx, sv2loc(sv), false);
    ctx.ast->emplace_edge(type, child, type->forward_edges().size());
    return type;
}

inline node add_call_sign(CTX, node type, char, list args, char) {
    auto child = create_node<types::CallSign>(ctx, type->get_data().loc);
    for (node arg : args)
        ctx.ast->emplace_edge(child, arg, child->forward_edges().size());
    ctx.ast->emplace_edge(type, child, type->forward_edges().size());
    return type;
}

inline node add_const_deref(CTX, node type, str, str sv) {
    auto child = create_node<types::Ptr>(ctx, sv2loc(sv), true);
    ctx.ast->emplace_edge(type, child, type->forward_edges().size());
    return type;
}

inline node add_subscript(CTX, node type, str sv, node expr, char) {
    auto child = create_node<types::Arr>(ctx, sv2loc(sv));
    ctx.ast->emplace_edge(child, expr, types::Arr::SIZE);
    ctx.ast->emplace_edge(type, child, type->forward_edges().size());
    return type;
}

inline node add_global_stmt(CTX, node root, node stmt) {
    ctx.ast->emplace_edge(root, stmt, root->forward_edges().size());
    return root;
}

// `#include("file")` is a global statement that produces no AST node of its
// own: it only suspends the current parse and parses the given file into the
// same tree. The name and the file name are checked/resolved here, at parse
// time.
inline node
add_include(CTX, node root, char, str name, char, str filename, char) {
    if (name != "include") {
        ctx.insert_error(
            std::format("`#{}` is not allowed at global scope", name), name
        );
        return root;
    }
    ctx.include_file(types::StringLiteral(filename).value);
    return root;
}

inline node connect_with_body(CTX, node fn_decl, node blk) {
    ctx.ast->emplace_edge(fn_decl, blk, types::Function::BODY);
    return fn_decl;
}

inline node make_binary_op(ParserContext &ctx, node l, str op, node r) {
    auto res = create_node<types::BinaryOp>(ctx, sv2loc(op), op);
    ctx.ast->emplace_edge(res, l, types::BinaryOp::LEFT);
    ctx.ast->emplace_edge(res, r, types::BinaryOp::RIGHT);
    return res;
}

inline node make_assign(CTX, node expr, str sv, node value) {
    auto res = create_node<types::Assign>(ctx, sv2loc(sv));
    ctx.ast->emplace_edge(res, expr, types::Assign::LEFT);
    ctx.ast->emplace_edge(res, value, types::Assign::RIGHT);
    return res;
}

inline node make_binary_assign(ParserContext &ctx, node l, str op, node r) {
    auto operation = make_binary_op(ctx, l, op.substr(0, op.size() - 1), r);
    auto lhs = ctx.ast->duplicate_subtree(l);
    auto res = create_node<types::Assign>(ctx, sv2loc(op), op);
    ctx.ast->emplace_edge(res, lhs, types::Assign::LEFT);
    ctx.ast->emplace_edge(res, operation, types::Assign::RIGHT);
    return res;
}

inline node make_unary_op(ParserContext &ctx, str op, node r) {
    auto res = create_node<types::UnaryOp>(ctx, sv2loc(op), op);
    ctx.ast->emplace_edge(res, r, 0);
    return res;
}

inline node make_nullptr(CTX, str sv) {
    auto literal = create_node<types::Literal>(ctx, sv2loc(sv), "0uL");
    auto type = create_node<types::TypeSpec>(ctx, sv2loc(sv), "void_t");
    add_deref(ctx, type, sv);
    node cast = make_cast(ctx, 0, type, 0, literal);
    return cast;
}

inline node make_sizeof(CTX, str sv, char, node expr, char) {
    auto res = create_node<types::SizeOf>(ctx, sv2loc(sv));
    ctx.ast->emplace_edge(res, expr, types::SizeOf::OF);
    return res;
}

inline node make_initializer(CTX, str sv, list l, char) {
    auto res = create_node<types::Initializer>(ctx, sv2loc(sv));
    for (node n : l) {
        ctx.ast->emplace_edge(res, n, res->forward_edges().size());
    }
    return res;
}

}; // namespace frontend::parser