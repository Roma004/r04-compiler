#include <algorithm>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <optional>
#include <regex>

#ifndef CTPG_TABLE_DATA
#define CTPG_TABLE_DATA frontend_parser_table
#endif

#include <ctpg/ctpg.hpp>
#include <ctpg/parse-table.hpp>
#include <ctpg/parse-table/static.hpp>

#include "frontend/ast/types.hpp"
#include "frontend/parser/context.hpp"
#include "frontend/parser/rules.hpp"
#include "frontend/parser/source_map.hpp"

#define DECL_REGEX_TERM(_name, regex_str)         \
    constexpr char _name##_pattern[] = regex_str; \
    ctpg::regex_term<_name##_pattern> _name(#_name);

#define DECL_KEYWORD(name) constexpr ctpg::string_term term_kwd_##name(#name)
#define DECL_SIGN_ASSOC(name, str, order, assoc)  \
    constexpr ctpg::string_term term_sign_##name( \
        str, order, ctpg::associativity::assoc    \
    )
#define DECL_SIGN(name, str, order) \
    constexpr ctpg::string_term term_sign_##name(str, order)

#define DECL_NTERM(name, type) constexpr ctpg::nterm<type> name(#name)
#define DECL_NODE_NTERM(name)  DECL_NTERM(name, node);
#define DECL_LIST_NTERM(name)  DECL_NTERM(name, list);

#define KEYWORDS(...)   FOR_EACH(term::term_kwd_, , __VA_ARGS__)
#define BINARY_OPS(...) FOR_EACH(term::term_op_binary_, , __VA_ARGS__)
#define UNARY_OPS(...)  FOR_EACH(term::term_op_unary_, , __VA_ARGS__)
#define SIGNS(...)      FOR_EACH(term::term_sign_, , __VA_ARGS__)

#define KWD(name) term::term_kwd_##name
#define BIN(name) term::term_op_binary_##name
#define UNR(name) term::term_op_unary_##name
#define SGN(name) term::term_sign_##name

// clang-format off
#define LIST_OF(nterm, of_nterm, sep) \
    nterm()                               >>= create<list>{}, \
    nterm(nterm##_ne)                      >=  _e1, \
    nterm##_ne(of_nterm)                   >= create_list, \
    nterm##_ne(nterm##_ne, sep, of_nterm)  >= push_back<1, 3>{}

#define SEQUENCE_OF(nterm, of_nterm)             \
    nterm()                >>= create<list>{},   \
    nterm(nterm, of_nterm)  >= push_back<1, 2>{} \

#define SEQUENCE_OF_SEP(nterm, of_nterm, sep)    \
    nterm()                >>= create<list>{},   \
    nterm(nterm, of_nterm, sep)  >= push_back<1, 2>{}

// clang-format on

namespace frontend::parser {

using namespace ctpg::ftors;
using namespace ast;

namespace term {

enum prior {
    ASSIGN = 1,
    LOR,
    LAND,
    BOR,
    BXOR,
    BAND,
    EQ,
    CMP,
    SHIFT,
    MATH0,
    MATH1,
    UNARY,
    DEREF,
    SUBSCRIPT,
    EDGE,
};

DECL_REGEX_TERM(str_literal, R"regex("([^"\\]|\\.)*")regex");
DECL_REGEX_TERM(chr_literal, R"regex('([^'\\]|\\.)*')regex");
DECL_REGEX_TERM(id, "[A-Za-z_][0-9A-Za-z_]*");
DECL_REGEX_TERM(type_id, "[A-Za-z_][0-9A-Za-z_]*_t");
DECL_REGEX_TERM(
    num_literal,
    "(?:[1-9][0-9]*"
    "|0[oO][0-7]+"
    "|0[xX][0-9a-fA-F]+"
    "|0[bB][01]+"
    "|0[0-7]*)[uU]?(?:[sS][sS]?|[lL]?)"
);

DECL_KEYWORD(if);
DECL_KEYWORD(else);
DECL_KEYWORD(for);
DECL_KEYWORD(return);
DECL_KEYWORD(const);
DECL_KEYWORD(break);
DECL_KEYWORD(continue);
DECL_KEYWORD(struct);
DECL_KEYWORD(nullptr);
DECL_KEYWORD(sizeof);

DECL_SIGN_ASSOC(assign, "=", prior::ASSIGN, rtol);
DECL_SIGN_ASSOC(deref, "*", prior::MATH1, ltor);
DECL_SIGN_ASSOC(addr, "&", prior::BAND, ltor);
DECL_SIGN_ASSOC(edge, "->", prior::EDGE, ltor);
DECL_SIGN_ASSOC(dot, ".", prior::EDGE, ltor);

DECL_SIGN_ASSOC(lor, "||", prior::LOR, ltor);
DECL_SIGN_ASSOC(land, "&&", prior::LAND, ltor);
DECL_SIGN_ASSOC(bor, "|", prior::BOR, ltor);
DECL_SIGN_ASSOC(bxor, "^", prior::BXOR, ltor);
DECL_SIGN_ASSOC(eq, "==", prior::EQ, ltor);
DECL_SIGN_ASSOC(neq, "!=", prior::EQ, ltor);
DECL_SIGN_ASSOC(lt, "<", prior::CMP, ltor);
DECL_SIGN_ASSOC(gt, ">", prior::CMP, ltor);
DECL_SIGN_ASSOC(le, "<=", prior::CMP, ltor);
DECL_SIGN_ASSOC(ge, ">=", prior::CMP, ltor);
DECL_SIGN_ASSOC(shl, "<<", prior::SHIFT, ltor);
DECL_SIGN_ASSOC(shr, ">>", prior::SHIFT, ltor);
DECL_SIGN_ASSOC(add, "+", prior::MATH0, ltor);
DECL_SIGN_ASSOC(sub, "-", prior::MATH0, ltor);
DECL_SIGN_ASSOC(div, "/", prior::MATH1, ltor);
DECL_SIGN_ASSOC(mod, "%", prior::MATH1, ltor);

DECL_SIGN_ASSOC(bor_assign, "|=", prior::ASSIGN, rtol);
DECL_SIGN_ASSOC(bxor_assign, "^=", prior::ASSIGN, rtol);
DECL_SIGN_ASSOC(band_assign, "&=", prior::ASSIGN, rtol);
DECL_SIGN_ASSOC(shr_assign, ">>=", prior::ASSIGN, rtol);
DECL_SIGN_ASSOC(shl_assign, "<<=", prior::ASSIGN, rtol);
DECL_SIGN_ASSOC(add_assign, "+=", prior::ASSIGN, rtol);
DECL_SIGN_ASSOC(sub_assign, "-=", prior::ASSIGN, rtol);
DECL_SIGN_ASSOC(mul_assign, "*=", prior::ASSIGN, rtol);
DECL_SIGN_ASSOC(div_assign, "/=", prior::ASSIGN, rtol);
DECL_SIGN_ASSOC(mod_assign, "%=", prior::ASSIGN, rtol);

}; // namespace term

DECL_NODE_NTERM(program);
DECL_NODE_NTERM(global_stmt);
DECL_NODE_NTERM(stmt);
DECL_NODE_NTERM(block);
DECL_NODE_NTERM(expr);
DECL_NODE_NTERM(expr1);
DECL_NODE_NTERM(expr_assign);
DECL_NODE_NTERM(type_spec);
DECL_NODE_NTERM(decl);
DECL_NODE_NTERM(decl_assign);
DECL_NODE_NTERM(decl_function);
DECL_NODE_NTERM(decl_struct);
DECL_NTERM(for_cond, std::optional<node>);

DECL_LIST_NTERM(call_args);
DECL_LIST_NTERM(call_args_ne);
DECL_LIST_NTERM(decl_list);
DECL_LIST_NTERM(decl_list_ne);
DECL_LIST_NTERM(stmt_list);
DECL_LIST_NTERM(expr_list);
DECL_LIST_NTERM(expr_list_ne);
DECL_LIST_NTERM(type_list);
DECL_LIST_NTERM(type_list_ne);
DECL_LIST_NTERM(for_init);
DECL_LIST_NTERM(for_init_ne);
DECL_LIST_NTERM(for_step);
DECL_LIST_NTERM(for_step_ne);
DECL_LIST_NTERM(struct_fields);

// clang-format off
ctpg::parser p(program,
terms(
    KEYWORDS(const, if, else, for, return, break, continue, struct, nullptr, sizeof),
    term::chr_literal,
    term::str_literal,
    term::num_literal,
    term::type_id,
    term::id,
    SIGNS(assign, deref, addr, edge, dot),
    SIGNS(lor, land, bor, bxor, eq, neq, lt, gt, le, ge, shl, shr, add, sub, div, mod),
    SIGNS(bor_assign, bxor_assign, band_assign, shr_assign, shl_assign, add_assign, sub_assign, mul_assign, div_assign, mod_assign),
    "~", "!",
    '(', ')', "[", ']', "{", '}', ';', ',', '#'
),
nterms(
    program, global_stmt, expr, type_spec, decl, decl_list, decl_list_ne,
    decl_function, decl_assign, block, stmt_list, stmt, call_args, expr_assign,
    call_args_ne, for_init, for_init_ne, for_cond, for_step, for_step_ne,
    decl_struct, struct_fields, expr_list, expr_list_ne, type_list,
    type_list_ne, expr1
),
rules(
/* - 0 ---------------------------------------------------------------------- */
    /** program is list of global statements */
    program()                     >>= make_root,
    program(program, global_stmt) >>= add_global_stmt,

    /**
     * `#include("file")` is a global statement: it is fully handled at parse
     * time and does not add a node of its own to the tree.
     */
    program(program, '#', term::id, '(', term::str_literal, ')') >>= add_include,

    /**
     * global statement might be:
     * - declaration
     * - declaration with assignment
     * - declaration of function
     * - declaration of function with body
     */
    global_stmt(decl_assign, ';')      >= _e1,
    global_stmt(decl_function, ';')    >= _e1,
    global_stmt(decl_struct, ';')      >= _e1,
    global_stmt(decl_function, block) >>= connect_with_body,

    /**
     * `decl` is a declaration of name preceeded with type
     */
    decl(type_spec, term::id) >>= make_decl,

    /**
     * `decl_wit_def` is a declaration of name preceeded with type with default
     * value providen or not.
     */
    decl_assign(decl)                     >= _e1,
    decl_assign(decl, SGN(assign), expr) >>= make_assign,

    /**
     * `decl_function` is a statement like __type__ ID(args...)
     */
    decl_function(decl, '(',  decl_list, ')') >>= make_fn_decl,

/* - 10 --------------------------------------------------------------------- */
    /**
     * structure might be declared as just a name or as a list of declarations
     */
    decl_struct(KWD(struct), term::type_id)                          >>= make_struct_def,
    decl_struct(KWD(struct), term::type_id, "{", struct_fields, '}') >>= make_struct_decl,

    /**
     * `block` is a list of statements wrapped into '{', '}'
     */
    block("{", stmt_list, '}')            >>= make_block,

    /**
     * `stmt` is any statement in local context. it might be:
     * - expression
     * - declaration
     * - declaration with default value
     * - assignment of two expressions
     * - block
     * - conditional (if-else) statement
     * - cycle
     * - return
     */
    stmt(block)                   >= _e1,
    stmt(decl_assign, ';')        >= _e1,
    stmt(expr_assign, ';')        >= _e1,
    stmt(KWD(return), expr, ';') >>= make_return,
    stmt(KWD(return), ';')       >>= create_kwd<types::Return>,
    stmt(KWD(break), ';')        >>= create_kwd<types::Break>,
    stmt(KWD(continue), ';')     >>= create_kwd<types::Continue>,
/* - 20 --------------------------------------------------------------------- */

    stmt(KWD(if), '(', expr, ')', stmt)                  >>= make_if,
    stmt(KWD(if), '(', expr, ')', stmt, KWD(else), stmt) >>= make_if_else,
    stmt(KWD(for), '(', for_init, ';', for_cond, ';', for_step, ')', stmt)
                                                         >>= make_for,

    for_cond()     >= [](){ return std::nullopt; },
    for_cond(expr) >= _e1,

    /**
     * `type_spec` is any id qualified using `const` specifiers and extended
     * with pointer and array dimensions. Dimensions are applied from right to
     * left, so `int32_t *[2][3]` is an array of three arrays of two pointers
     * to `int32_t`. `const` qualifies the type construct written next to its
     * right, so `const int32_t *` points to a const value, while
     * `int32_t const *` is a const pointer.
     */
    type_spec(term::type_id)                     >>= create_from_sv<types::TypeSpec>,
    type_spec(KWD(const), type_spec)             >>= add_const_to_type,
    type_spec(type_spec, SGN(deref))             >>= add_deref,
    type_spec(type_spec, KWD(const), SGN(deref)) >>= add_const_deref,
    type_spec(type_spec, "[", expr, ']')         >>= add_subscript,
    type_spec(type_spec, '(', type_list, ')')    >>= add_call_sign,

/* - 30 --------------------------------------------------------------------- */
    /**
     * `expr_assign` is ether an expr or assignment of two exprs.
     */
    expr_assign(expr)                     >= _e1,
    expr_assign(expr, SGN(assign), expr) >>= make_assign,

    /**
     * Expression is one of:
     * - numeric literal
     * - in-language name
     * - address of expression
     * - dereference of expression
     * - subscription of expression
     * - any member name of expression
     * - cast of expression into another type
     * - any binary operation between expressions
     * - any unary operation to the expressions
     * - call of the function
     * - call of a macro
     * - expression inside parenthness
     */
    expr(expr1)                              >= _e1,
    expr1(term::num_literal)                >>= create_from_sv<types::Literal>,
    expr1(term::chr_literal)                >>= create_from_sv<types::Literal>,
    expr1(term::str_literal)                >>= create_from_sv<types::StringLiteral>,
    expr1(term::id)                         >>= create_from_sv<types::ID>,
    expr1(KWD(nullptr))                     >>= make_nullptr,
    expr1(KWD(sizeof), '(', expr, ')')      >>= make_sizeof,
    expr1(KWD(sizeof), '(', type_spec, ')') >>= make_sizeof,
    expr1(SGN(addr), expr1)                 >>= make_address,
/* - 40 --------------------------------------------------------------------- */
    expr1(SGN(deref), expr1)                >>= make_dereference,
    expr1(expr1, "[", expr, ']')            >>= make_subscript,
    expr1(expr1, SGN(dot), term::id)        >>= make_dot_member,
    expr1(expr1, SGN(edge), term::id)       >>= make_edge_member,
    expr1('(', expr, ')')                    >= _e2,
    expr1(expr1, '(', call_args, ')')         >>= make_call,
    expr1('#', term::id, '(', call_args, ')') >>= make_macro,
    expr1("[", expr_list, ']')              >>= make_initializer,
    expr1("-", expr1)[term::prior::UNARY]   >>= make_unary_op,
    expr1("~", expr1)[term::prior::UNARY]   >>= make_unary_op,
    expr1("!", expr1)[term::prior::UNARY]   >>= make_unary_op,
    expr1('(', type_spec, ')', expr1)[term::prior::UNARY] >>= make_cast,
    expr(expr, "||", expr)[term::prior::LOR  ] >>= make_binary_op,
    expr(expr, "&&", expr)[term::prior::LAND ] >>= make_binary_op,
    expr(expr, "|",  expr)[term::prior::BOR  ] >>= make_binary_op,
    expr(expr, "^",  expr)[term::prior::BXOR ] >>= make_binary_op,
    expr(expr, "&",  expr)[term::prior::BAND ] >>= make_binary_op,
    expr(expr, "==", expr)[term::prior::EQ   ] >>= make_binary_op,
    expr(expr, "!=", expr)[term::prior::EQ   ] >>= make_binary_op,
    expr(expr, "<",  expr)[term::prior::CMP  ] >>= make_binary_op,
    expr(expr, ">",  expr)[term::prior::CMP  ] >>= make_binary_op,
    expr(expr, "<=", expr)[term::prior::CMP  ] >>= make_binary_op,
    expr(expr, ">=", expr)[term::prior::CMP  ] >>= make_binary_op,
    expr(expr, ">>", expr)[term::prior::SHIFT] >>= make_binary_op,
    expr(expr, "<<", expr)[term::prior::SHIFT] >>= make_binary_op,
    expr(expr, "+",  expr)[term::prior::MATH0] >>= make_binary_op,
    expr(expr, "-",  expr)[term::prior::MATH0] >>= make_binary_op,
    expr(expr, "*",  expr)[term::prior::MATH1] >>= make_binary_op,
    expr(expr, "/",  expr)[term::prior::MATH1] >>= make_binary_op,
    expr(expr, "%",  expr)[term::prior::MATH1] >>= make_binary_op,
    expr(expr, "|=",  expr)[term::prior::ASSIGN] >>= make_binary_assign,
    expr(expr, "^=",  expr)[term::prior::ASSIGN] >>= make_binary_assign,
    expr(expr, "&=",  expr)[term::prior::ASSIGN] >>= make_binary_assign,
    expr(expr, ">>=", expr)[term::prior::ASSIGN] >>= make_binary_assign,
    expr(expr, "<<=", expr)[term::prior::ASSIGN] >>= make_binary_assign,
    expr(expr, "+=",  expr)[term::prior::ASSIGN] >>= make_binary_assign,
    expr(expr, "-=",  expr)[term::prior::ASSIGN] >>= make_binary_assign,
    expr(expr, "*=",  expr)[term::prior::ASSIGN] >>= make_binary_assign,
    expr(expr, "/=",  expr)[term::prior::ASSIGN] >>= make_binary_assign,
    expr(expr, "%=",  expr)[term::prior::ASSIGN] >>= make_binary_assign,

    SEQUENCE_OF(stmt_list, stmt),
    SEQUENCE_OF_SEP(struct_fields, decl, ';'),

    LIST_OF(decl_list, decl, ','),
    LIST_OF(call_args, expr, ','),
    LIST_OF(for_init, decl_assign, ','),
    LIST_OF(for_step, expr_assign, ','),
    LIST_OF(type_list, type_spec, ','),

    LIST_OF(expr_list, expr, ','),
    expr_list_ne(expr_list_ne, ',') >= _e1
));
// clang-format on

ctpg::parse_table &get_parse_table() noexcept {
    static auto table = p.create_table();
    return *table;
}

bool ParserContext::parse() {
    // `ctpg` prints its diagnostics without a file name. Capture them and
    // prepend the name of the file being parsed, so a syntax error inside an
    // included file is attributed to that file.
    std::ostringstream diagnostics;
    auto res = p.context_parse(
        *this,
        ctpg::make_parse_table_view(),
        ctpg::parse_options{},
        ctpg::buffers::string_view_buffer(src_map.source.data()),
        diagnostics
    );
    const std::string captured = diagnostics.str();
    if (!captured.empty()) {
        std::string_view rest = captured;
        while (!rest.empty()) {
            const auto newline = rest.find('\n');
            const std::string_view line = rest.substr(0, newline);
            if (!line.empty()) {
                if (!src_map.filename.empty())
                    std::cerr << src_map.filename << ": ";
                std::cerr << line << std::endl;
            }
            if (newline == std::string_view::npos) break;
            rest.remove_prefix(newline + 1);
        }
    }

    if (!res.has_value()) parse_failed = true;
    return res.has_value() && !parse_failed;
}

std::filesystem::path resolve_source(
    const std::filesystem::path &name, const std::filesystem::path &base_dir
) {
    std::filesystem::path path = name;
    if (path.is_relative()) path = base_dir / path;
    std::error_code ec;
    path = std::filesystem::weakly_canonical(path, ec);
    if (ec) path = std::filesystem::absolute(path, ec);
    return path;
}

std::optional<std::string> read_source(const std::filesystem::path &path) {
    std::ifstream fin(path);
    if (!fin) return std::nullopt;

    static const std::regex comment(R"(//[^\n]*)");
    std::string source;
    std::string line;
    while (std::getline(fin, line))
        source += std::regex_replace(line, comment, "") + '\n';
    return source;
}

void ParserContext::include_file(std::string_view name) {
    std::error_code ec;
    auto try_dir =
        [&](const std::filesystem::path &base) -> std::filesystem::path {
        auto candidate = resolve_source(name, base);
        if (std::filesystem::is_regular_file(candidate, ec) && !ec)
            return candidate;
        ec.clear();
        return {};
    };

    // The directory of the file being parsed has the highest priority, then
    // the `-I` directories are tried in the order they were given.
    std::filesystem::path path = try_dir(include_dir);
    if (path.empty()) {
        for (const auto &dir : include_dirs) {
            path = try_dir(dir);
            if (!path.empty()) break;
        }
    }

    if (path.empty()) {
        insert_error(std::format("can not open file: {}", name), name);
        parse_failed = true;
        return;
    }

    const std::string key = path.string();

    // A file whose parsing has already been started is skipped, which also
    // keeps a chain of mutually including files from recursing forever.
    if (std::ranges::find(parsed_files, key) != parsed_files.end()) return;
    parsed_files.push_back(key);

    auto source = read_source(path);
    if (!source) {
        insert_error(std::format("can not open file: {}", key), name);
        parse_failed = true;
        return;
    }

    included_sources.push_back(std::move(*source));

    // Parse the included file with this context by suspending the current one:
    // the source map and the directory of the file being parsed are swapped for
    // the duration of the nested parse and restored afterwards.
    SourceMap outer_map = std::move(src_map);
    std::filesystem::path outer_dir = std::move(include_dir);

    src_map = SourceMap(included_sources.back(), parsed_files.back());
    include_dir = path.parent_path();
    ++include_depth;
    parse();
    --include_depth;

    include_dir = std::move(outer_dir);
    src_map = std::move(outer_map);
}

}; // namespace frontend::parser
