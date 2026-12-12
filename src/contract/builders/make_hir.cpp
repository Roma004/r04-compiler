#include <algorithm>
#include <concepts>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "contract/builders.hpp"
#include "contract/hir/content.hpp"
#include "contract/hir/hir.hpp"
#include "contract/hir/operations.hpp"
#include "contract/hir/value.hpp"
#include "contract/type_info.hpp"
#include "frontend/ast/ast.hpp"
#include "frontend/ast/types.hpp"
#include "tools/graph.hpp"
#include "tools/macro_template.hpp"

namespace contract {

using namespace frontend::ast;

using contract::object_type;
using contract::TypeTable;
namespace ops = contract::hir::ops;
using hir::Value;

using node_iter = Ast::node_iter;

namespace {

constexpr unsigned kInvalidObj = std::numeric_limits<unsigned>::max();

inline auto find_edge(Ast::node_iter n, int data) {
    return std::ranges::find_if(n->forward_edges(), [data](auto e) {
        return e->get_data().data == data;
    });
}

inline Ast::edge_iter get_edge(Ast::node_iter n, int data) {
    auto it = find_edge(n, data);
    DEBUG_ASSERT(it != n->forward_edges().end());
    return *it;
}

inline std::ranges::input_range auto node_edges(Ast::node_iter n, int data) {
    return n->forward_edges() | std::ranges::views::drop(data);
}

inline bool has_edge(Ast::node_iter n, int data) {
    return find_edge(n, data) != n->forward_edges().end();
}

inline Ast::node_iter get_node(Ast::node_iter n, int data) {
    return get_edge(n, data)->target();
}

// The value of a constant expression of the AST. The semantic analysis has
// already accepted the expression, so applying its operators cannot fail here.
types::Literal eval_const_expr(node_iter n, const TypeTable &tb) {
    const auto &data = n->get_data();

    if (data.is<types::Literal>()) return data.get<types::Literal>();

    if (data.is<types::UnaryOp>()) {
        const auto &op = data.get<types::UnaryOp>();
        return eval_const_expr(get_node(n, types::UnaryOp::ARG), tb)
            .apply(op.op);
    }

    if (data.is<types::BinaryOp>()) {
        const auto &op = data.get<types::BinaryOp>();
        types::Literal lhs =
            eval_const_expr(get_node(n, types::BinaryOp::LEFT), tb);
        types::Literal rhs =
            eval_const_expr(get_node(n, types::BinaryOp::RIGHT), tb);
        return lhs.apply(op.op, rhs);
    }

    if (data.is<types::Cast>()) {
        types::Literal value =
            eval_const_expr(get_node(n, types::Cast::VALUE), tb);
        DEBUG_ASSERT(data.type);
        const type_info &target = tb.get(data.type->type_id);
        return types::Literal(
            types::Literal::convert_to(
                value.value,
                value.size,
                value.is_signed,
                (uint8_t)target.size,
                target.is_signed
            ),
            (uint8_t)target.size,
            target.is_signed
        );
    }

    if (data.is<types::SizeOf>()) {
        node_iter of = get_node(n, types::SizeOf::OF);
        DEBUG_ASSERT(of->get_data().type);
        return types::Literal(of->get_data().type->size_of(tb), 8, false);
    }

    DEBUG_ASSERT_FORMAT(
        false, "not a constant expression: '{}'", data.repr(tb)
    );
    return types::Literal(0, 8, false);
}

// Writes a scalar constant expression into the destination bytes, converting
// it to the destination type first.
void store_scalar(
    std::vector<uint8_t> &bytes,
    std::size_t offset,
    const object_type &type,
    node_iter expr,
    const TypeTable &tb
) {
    DEBUG_ASSERT(!type.is_aggregate(tb));

    const std::size_t size = type.size_of(tb);
    const bool is_signed =
        type.is_integer(tb) ? tb.get(type.type_id).is_signed : false;

    const types::Literal value =
        eval_const_expr(expr, tb).convert_to((uint8_t)size, is_signed);

    for (std::size_t i = 0; i < size; ++i)
        bytes[offset + i] = (uint8_t)(value.value >> (8 * i));
}

void write_initializer(
    std::vector<uint8_t> &bytes,
    std::size_t offset,
    const object_type &type,
    node_iter init,
    const TypeTable &tb
);

void write_element(
    std::vector<uint8_t> &bytes,
    std::size_t offset,
    const object_type &type,
    node_iter elem,
    const TypeTable &tb
) {
    if (elem->get_data().is<types::Initializer>())
        write_initializer(bytes, offset, type, elem, tb);
    else store_scalar(bytes, offset, type, elem, tb);
}

// Lays a list initializer into the bytes of its destination. The elements with
// no initializer are left zero-filled.
void write_initializer(
    std::vector<uint8_t> &bytes,
    std::size_t offset,
    const object_type &type,
    node_iter init,
    const TypeTable &tb
) {
    DEBUG_ASSERT(init->get_data().is<types::Initializer>());

    if (type.is_array(tb)) {
        const object_type elem_type = type.pointee_type(tb);
        const std::size_t elem_size = elem_type.size_of(tb);
        const std::size_t count = type.mods.back().count;

        std::size_t i = 0;
        for (auto e : init->forward_edges()) {
            DEBUG_ASSERT(i < count);
            write_element(
                bytes, offset + i * elem_size, elem_type, e->target(), tb
            );
            i += 1;
        }
        return;
    }

    DEBUG_ASSERT(type.is_struct(tb));
    const auto &fields = tb.get(type.type_id).fields;

    std::size_t i = 0;
    for (auto e : init->forward_edges()) {
        DEBUG_ASSERT(i < fields.size());
        write_element(
            bytes, offset + fields[i].offset, fields[i].type, e->target(), tb
        );
        i += 1;
    }
}

struct context {
    using node = Ast::node_iter;
    using edge = Ast::edge_iter;

    context(hir::TranslationUnit &unit, const TypeTable &types) :
        unit(unit), types(types) {}

    hir::TranslationUnit &unit;
    const TypeTable &types;
    hir::FunctionData *fn = nullptr;

    hir::CFG cfg;

    std::vector<std::string> errors;

    std::vector<Value> break_stack;
    std::vector<Value> continue_stack;
    std::unordered_map<const node_t *, Value> decls;
    unsigned next_label = 0;

    void map_id(node stmt, Value val);

    Value make_object(const object_type &type, std::string_view name = "");
    Value make_const(const object_type &type, uint64_t val);
    Value make_const(const object_type &type, std::string_view val);

    /** a constant that no operation computes, e.g. a statically known index */
    Value make_constant(const object_type &type, uint64_t val);
    Value make_pointer(const object_type &type, std::string_view name = "");
    Value make_label();
    Value make_cast(const object_type &type, Value val);

    bool is_lvalue(node n) const;

    /** reference to the object the pointer value points to */
    Value indirect(Value ptr) { return Value::obj(ptr.id, false); }

    Value read_value(Value p);
    Value write_value(Value p);
    Value addr_of_value(Value p);
    Value deref_value(Value ptr);

    void analyse_returns();

    template <typename OpT> void push_op(OpT op);
    template <typename OpT, typename... Args>
        requires std::constructible_from<OpT, Args...>
    void push_op(Args &&...args);

    template <typename OpT> void insert_op(OpT op);
    template <typename OpT, typename... Args>
        requires std::constructible_from<OpT, Args...>
    void insert_op(Args &&...args);

    void insert_binop(std::string_view op, Value dst, Value lhs, Value rhs);

    void build(const Ast &ast);
    Value lower_global_declare(node n);
    void lower_global_init(node n);
    void lower_function(node n);
    void lower_stmt(node n);
    void lower_if(node n);
    void lower_for(node n);
    void lower_return(node n);
    void lower_assign(node n);

    void lower_init(node lhs_node, node init);
    void lower_init_value(Value dst, node init);
    void lower_init_element(Value dst_ptr, const object_type &type, node elem);

    Value lower_expr(node n);
    Value lower_addr(node n);
    Value lower_id(node n);
    Value lower_binop(node n);
    Value lower_unop(node n);
    Value lower_logical_and(node n);
    Value lower_logical_or(node n);
    Value lower_call(node n);
    Value lower_macro(node n);
    Value lower_sizeof(node n);
    Value lower_string(node n);
};

void context::map_id(node stmt, Value val) {
    const auto &ptr = &stmt->get_data();
    DEBUG_ASSERT(decls.find(ptr) == decls.end());
    decls[ptr] = val;
}

void context::build(const Ast &ast) {
    for (auto e : ast.get_root()->forward_edges()) {
        node stmt = e->target();
        if (stmt->get_data().is<types::Function>()) lower_function(stmt);
        else if (stmt->get_data().is<types::Declare>())
            lower_global_declare(stmt);
        else if (stmt->get_data().is<types::Assign>()) lower_global_init(stmt);
    }
}

Value context::make_object(const object_type &type, std::string_view name) {
    Value id = unit.add<hir::Object>({.type = std::move(type)});
    if (fn) fn->locals.push_back(id);
    else {
        DEBUG_ASSERT(name != "");
        unit.add_global(name, id);
    }
    return id;
}

Value context::make_const(const object_type &type, uint64_t val) {
    // create ops::Const operation and return non-const object
    Value c = unit.add<hir::Constant>({.type = std::move(type), .value = val});
    Value res = make_object(type);
    insert_op<ops::Const>(res, c);
    return res;
}

Value context::make_const(const object_type &type, std::string_view val) {
    Value c = unit.add<hir::Constant>(
        {.type = std::move(type), .value = std::string(val)}
    );
    Value res = make_object(type);
    insert_op<ops::Const>(res, c);
    return res;
}

Value context::make_constant(const object_type &type, uint64_t val) {
    return unit.add<hir::Constant>({.type = std::move(type), .value = val});
}

Value context::make_label() { return Value::lbl(next_label++); }

Value context::make_pointer(const object_type &type, std::string_view name) {
    object_type ptr = type;
    ptr.insert_pointer(false);

    return make_object(ptr, name);
}

// Appends an operation whose operands are already in the form it takes them.
template <typename OpT> void context::push_op(OpT op) {
    hir::Operation o{.op = std::move(op)};
    o.check("op#" + std::to_string(fn->ops.size()), unit);
    fn->ops.push_back(std::move(o));
}

template <typename OpT, typename... Args>
    requires std::constructible_from<OpT, Args...>
void context::push_op(Args &&...args) {
    push_op(OpT{std::forward<Args>(args)...});
}

// Builds an operation, adapting its operands to the form the operation takes
// them in: an object the operation reads is passed by value, so a reference
// that reaches it through a pointer is loaded into a fresh object; an object it
// writes into is passed as the place it denotes. Which of the two an operand is
// is only known from the operation itself, so the adaptation lives here and
// nowhere else.
template <typename OpT> void context::insert_op(OpT op) {
    op.for_each_arg([this](Value &v, hir::access acc) {
        if (v.kind != Value::Kind::object) return;
        if (acc == hir::access::read) v = read_value(v);
        else v = write_value(v);
    });

    // an operation without operands of its own still takes the values it is
    // given in a list: call arguments, syscall arguments and the return value
    if constexpr (requires { op.varargs; })
        for (Value &v : op.varargs) v = read_value(v);

    push_op(std::move(op));
}

template <typename OpT, typename... Args>
    requires std::constructible_from<OpT, Args...>
void context::insert_op(Args &&...args) {
    insert_op(OpT{std::forward<Args>(args)...});
}

Value context::make_cast(const object_type &type, Value val) {
    if (hir::check::types_equal(unit.denoted_type(val), type)) return val;

    Value res = make_object(type);
    insert_op<ops::Cast>(res, val);
    return res;
}

Value context::lower_global_declare(node n) {
    const auto &data = n->get_data();
    auto &decl = data.get<types::Declare>();
    DEBUG_ASSERT(data.type);
    Value obj = make_object(*data.type, decl.name);
    map_id(n, obj);
    return obj;
}

void context::lower_global_init(node n) {
    node decl = get_node(n, types::Assign::LEFT);
    Value obj = lower_global_declare(decl);

    const object_type &type = decl->get_data().type.value();
    node init = get_node(n, types::Assign::RIGHT);

    // A global is initialized with a constant expression, so the right side is
    // evaluated here and stored in the object as its initial bytes.
    std::vector<uint8_t> bytes(type.size_of(types), 0);
    if (init->get_data().is<types::Initializer>())
        write_initializer(bytes, 0, type, init, types);
    else store_scalar(bytes, 0, type, init, types);

    unit.get<hir::Object>(obj).initializer = std::move(bytes);
}

void context::lower_function(node n) {
    node decl_node = get_node(n, types::Function::DECL);
    const auto &decl_data = decl_node->get_data();
    const auto &decl = decl_data.get<types::Declare>();

    const bool has_body = has_edge(n, types::Function::BODY);

    // a prototype and the definition of one function share a single hir object
    Value fn_id;
    if (auto prev = unit.find_global(decl.name);
        prev && unit.value_is<hir::Function>(*prev))
        fn_id = *prev;
    else {
        fn_id = unit.add<hir::Function>({.type = decl_data.type.value()});
        unit.add_global(decl.name, fn_id);
    }
    map_id(n, fn_id);

    fn = &unit.get_function(fn_id);
    fn->name = decl.name;
    fn->return_type = decl_data.type->return_type(types);

    break_stack.clear();
    continue_stack.clear();

    if (!has_body) {
        fn = nullptr;
        return;
    }

    for (auto e : n->forward_edges()) {
        if (e->get_data().data < types::Function::ARG0) continue;

        node arg = e->target();

        Value obj =
            unit.add<hir::Object>({.type = arg->get_data().type.value()});
        fn->params.push_back(obj);
        map_id(arg, obj);
    }

    lower_stmt(get_node(n, types::Function::BODY));

    analyse_returns();

    fn = nullptr;
}

void context::analyse_returns() {
    auto &cfg_fn = cfg.add_function(*fn);

    using cfg_node = hir::CFG::node;
    using cfg_edge = hir::CFG::edge;

    hir::Diff diff;

    cfg.traverse<tools::graph::DFS, tools::graph::FORWARD>(
        cfg_fn.start,
        [&cfg_fn,
         &diff,
         this](cfg_node, cfg_edge, cfg_node nd, bool visited) -> bool {
            if (visited) return true;

            if (nd->forward_edges().empty() && nd != cfg_fn.end) {
                if (fn->return_type.is_void(types)) {
                    diff.insert_op(
                        nd->get_data().end_pos, hir::Operation{ops::Return{}}
                    );
                } else {
                    errors.push_back(
                        std::format(
                            "Control flow does not reach the end of non-void "
                            "function `{}`",
                            fn->get_name()
                        )
                    );
                }
            }

            return true;
        }
    );

    if (!diff.empty()) diff.apply(*fn);

    cfg.remove_function(fn->get_id());
}

void context::lower_stmt(node n) {
    const auto &data = n->get_data();

    if (data.is<types::Block>()) {
        for (auto e : node_edges(n, types::Block::STMT0))
            lower_stmt(e->target());
    } else if (data.is<types::Assign>()) {
        lower_assign(n);
    } else if (data.is<types::If>()) {
        lower_if(n);
    } else if (data.is<types::For>()) {
        lower_for(n);
    } else if (data.is<types::ForInit>()) {
        for (auto e : node_edges(n, types::ForInit::STMT0))
            lower_stmt(e->target());
    } else if (data.is<types::ForStep>()) {
        for (auto e : node_edges(n, types::ForStep::STMT0))
            lower_stmt(e->target());
    } else if (data.is<types::Return>()) {
        lower_return(n);
    } else if (data.is<types::Break>()) {
        DEBUG_ASSERT(!break_stack.empty());
        insert_op<ops::Jump>(break_stack.back());
    } else if (data.is<types::Continue>()) {
        DEBUG_ASSERT(!continue_stack.empty());
        insert_op<ops::Jump>(continue_stack.back());
    } else {
        lower_expr(n);
    }
}

void context::lower_if(node n) {
    Value l_then = make_label();
    Value l_end = make_label();
    Value l_else;
    const bool has_else = has_edge(n, types::If::ELSE_STMT);

    Value cond = lower_expr(get_node(n, types::If::COND));

    if (has_else) insert_op<ops::Branch>(cond, l_then, l_else = make_label());
    else insert_op<ops::Branch>(cond, l_then, l_end);

    insert_op<ops::Label>(l_then);
    lower_stmt(get_node(n, types::If::IF_STMT));
    insert_op<ops::Jump>(l_end);

    if (has_else) {
        insert_op<ops::Label>(l_else);
        lower_stmt(get_node(n, types::If::ELSE_STMT));
        insert_op<ops::Jump>(l_end);
    }

    insert_op<ops::Label>(l_end);
}

void context::lower_for(node n) {
    Value l_cond = make_label();
    Value l_body = make_label();
    Value l_step = make_label();
    Value l_end = make_label();

    break_stack.push_back(l_end);
    continue_stack.push_back(l_step);

    // if loop has start condition, place it before the loop itself
    if (has_edge(n, types::For::INIT)) {
        lower_stmt(get_node(n, types::For::INIT));
    }

    // then place condition of cycle if exists
    // lable of the condition is also ment as a start label of cycle
    insert_op<ops::Label>(l_cond);
    if (has_edge(n, types::For::COND)) {
        insert_op<ops::Branch>({
            .cond = lower_expr(get_node(n, types::For::COND)),
            .true_label = l_body,
            .false_label = l_end,
        });
    }

    // then insert the body of cycle
    insert_op<ops::Label>(l_body);
    lower_stmt(get_node(n, types::For::STMT));

    break_stack.pop_back();
    continue_stack.pop_back();

    // place cycle step after the body, if exists
    insert_op<ops::Label>(l_step);
    if (has_edge(n, types::For::STEP)) {
        lower_stmt(get_node(n, types::For::STEP));
    }

    // then make jump instruction into the condition label
    insert_op<ops::Jump>(l_cond);

    // place end label at very end of cycle block
    insert_op<ops::Label>(l_end);
}

void context::lower_return(node n) {
    if (n->forward_edges().empty()) {
        insert_op<ops::Return>();
        return;
    }

    // the returned value is adapted to the return type of the function; the
    // operation itself reads it, so an indirect reference is loaded there
    Value res = lower_expr(get_node(n, 0));
    if (!fn->return_type.is_void(types)) res = make_cast(fn->return_type, res);

    ops::Return op;
    op.varargs.push_back(res);
    insert_op(std::move(op));
}

void context::lower_assign(node n) {
    auto &assign = n->get_data().get<types::Assign>();
    auto lhs_node = get_node(n, types::Assign::LEFT);
    auto rhs_node = get_node(n, types::Assign::RIGHT);
    const object_type &lhs_type = lhs_node->get_data().type.value();

    if (rhs_node->get_data().is<types::Initializer>()) {
        lower_init(lhs_node, rhs_node);
        return;
    }

    // `lhs op= rhs` is unwrapped into `lhs = lhs op rhs` by the parser, so the
    // lhs subtree appears twice; lowering that copy would evaluate the lhs
    // designator twice, so the reference is taken once here and both the
    // operation and the store are built from it
    if (!assign.op.empty()) {
        // the right side is evaluated first
        Value rhs = lower_expr(get_node(rhs_node, types::BinaryOp::RIGHT));

        Value lhs = lower_expr(lhs_node);

        Value res = make_object(rhs_node->get_data().type.value());
        const std::string op = assign.op.substr(0, assign.op.size() - 1);
        insert_binop(op, res, lhs, rhs);

        // the result is truncated to the type of the lhs on store
        insert_op<ops::Assign>(lhs, make_cast(lhs_type, res));
        return;
    }

    // the right side is evaluated first, then the left one
    Value rhs = make_cast(lhs_type, lower_expr(rhs_node));
    insert_op<ops::Assign>(lower_expr(lhs_node), rhs);
}

// The value of the referenced object: an indirect reference is loaded from the
// memory its pointer points to, a direct one already is the value.
Value context::read_value(Value p) {
    if (p.is_direct) return p;

    Value res = make_object(unit.denoted_type(p));
    // both operands of `Assign` are places, so the operation is appended as it
    // is: feeding it back through `insert_op` would try to read it again
    push_op<ops::Assign>(res, p);
    return res;
}

// The place an operation writes into: an indirect reference already is the
// memory that is written and a direct object is written in place, so the write
// operand needs no adaptation and the reference is passed through.
Value context::write_value(Value p) {
    DEBUG_ASSERT(p.kind == Value::Kind::object);
    return p;
}

Value context::addr_of_value(Value p) {
    // An indirect reference denotes the object behind its pointer, so its
    // address is the pointer value itself, which is the slot the reference is
    // built from.
    if (!p.is_direct) return Value::obj(p.id, true);

    Value addr = make_pointer(unit.value_type(p));
    insert_op<ops::AddrOf>(addr, p);
    return addr;
}

// Reference to the object a pointer value points to. A pointer that is itself
// stored behind another pointer is loaded first, so the reference always
// denotes the object the pointer value points to.
Value context::deref_value(Value ptr) { return indirect(read_value(ptr)); }

void context::insert_binop(
    std::string_view op, Value dst, Value lhs, Value rhs
) {
    if (op == "+") insert_op<ops::Add>(dst, lhs, rhs);
    else if (op == "-") insert_op<ops::Sub>(dst, lhs, rhs);
    else if (op == "*") insert_op<ops::Mul>(dst, lhs, rhs);
    else if (op == "/") insert_op<ops::Div>(dst, lhs, rhs);
    else if (op == "%") insert_op<ops::Mod>(dst, lhs, rhs);
    else if (op == "&") insert_op<ops::And>(dst, lhs, rhs);
    else if (op == "|") insert_op<ops::Or>(dst, lhs, rhs);
    else if (op == "^") insert_op<ops::Xor>(dst, lhs, rhs);
    else if (op == "<<") insert_op<ops::Shl>(dst, lhs, rhs);
    else if (op == ">>") insert_op<ops::Shr>(dst, lhs, rhs);
    else if (op == "==") insert_op<ops::Eq>(dst, lhs, rhs);
    else if (op == "!=") insert_op<ops::Ne>(dst, lhs, rhs);
    else if (op == "<") insert_op<ops::Lt>(dst, lhs, rhs);
    else if (op == "<=") insert_op<ops::Le>(dst, lhs, rhs);
    else if (op == ">") insert_op<ops::Gt>(dst, lhs, rhs);
    else if (op == ">=") insert_op<ops::Ge>(dst, lhs, rhs);
    else DEBUG_ASSERT_FORMAT(false, "unsupported binary operator: '{}'", op);
}

void context::lower_init(node lhs_node, node init) {
    lower_init_value(lower_expr(lhs_node), init);
}

void context::lower_init_value(Value dst, node init) {
    const object_type type = unit.denoted_type(dst);

    if (type.is_array(types)) {
        const object_type elem_type = type.pointee_type(types);

        unsigned i = 0;
        for (edge e : init->forward_edges()) {
            // ; addr    elem_ptr <= dst [i]
            // ; <init>  elem_ptr
            Value elem_ptr = make_pointer(elem_type);
            Value idx = make_const(types.get("uint64_t").make_type(), i);
            insert_op<ops::ElemPtr>(elem_ptr, dst, idx);

            lower_init_element(elem_ptr, elem_type, e->target());
            i += 1;
        }
    } else if (type.is_struct(types)) {
        const auto &fields = types.get(type.type_id).fields;

        Value dst_ptr = make_pointer(type);
        insert_op<ops::AddrOf>(dst_ptr, dst);

        unsigned i = 0;
        for (edge e : init->forward_edges()) {
            DEBUG_ASSERT(i < fields.size());
            const object_type &field_type = fields[i].type;

            // ; addr    field_ptr <= &dst . i
            // ; <init>  field_ptr
            Value field_ptr = make_pointer(field_type);
            // the index of a field is known statically
            Value idx = make_constant(types.get("uint64_t").make_type(), i);
            insert_op<ops::FieldPtr>(field_ptr, dst_ptr, idx);

            lower_init_element(field_ptr, field_type, e->target());
            i += 1;
        }
    } else {
        DEBUG_ASSERT_FORMAT(
            false,
            "list initializer for a scalar of type '{}'",
            type.repr(types)
        );
    }
}

void context::lower_init_element(
    Value dst_ptr, const object_type &type, node elem
) {
    // the element is initialized through a pointer to it
    Value dst = indirect(dst_ptr);

    Value src;
    if (elem->get_data().is<types::Initializer>()) {
        // a nested list initializes a sub-object of the destination, which is
        // then stored as a whole
        Value sub = make_object(type);
        lower_init_value(sub, elem);
        src = sub;
    } else {
        src = make_cast(type, lower_expr(elem));
    }

    insert_op<ops::Assign>(dst, src);
}

bool context::is_lvalue(node n) const {
    const auto &data = n->get_data();

    if (data.is<types::ID>() || data.is<types::Declare>()) return true;
    if (data.is<types::Deref>() || data.is<types::Subscript>()) return true;
    if (data.is<types::Get>()) return is_lvalue(get_node(n, types::Get::BASE));
    if (data.is<types::Cast>())
        return is_lvalue(get_node(n, types::Cast::VALUE));

    return false;
}

Value context::lower_addr(node n) {
    // The address of an indirect reference (a dereference or a subscript) is
    // the pointer it is built from; taking the value first would materialize a
    // copy and yield the address of that temporary.
    return addr_of_value(lower_expr(get_node(n, 0)));
}

Value context::lower_expr(node n) {
    const auto &data = n->get_data();

    if (data.is<types::StringLiteral>()) return lower_string(n);
    if (data.is<types::Literal>()) {
        auto &lit = data.get<types::Literal>();
        return make_const(data.type.value(), lit.value);
    }

    // ID and Declare produce a new direct object reference
    if (data.is<types::ID>()) return lower_id(n);
    if (data.is<types::Declare>()) {
        Value obj = make_object(data.type.value());
        map_id(n, obj);
        return obj;
    }

    // ALU operations produce direct references
    if (data.is<types::BinaryOp>()) return lower_binop(n);
    if (data.is<types::UnaryOp>()) return lower_unop(n);

    // taking the address of an object makes a new direct object of type T *
    if (data.is<types::Addr>()) return lower_addr(n);

    // dereference of a pointer produces a reference to the object the pointer
    // value points to
    if (data.is<types::Deref>())
        return deref_value(lower_expr(get_node(n, types::Deref::BASE)));

    // subscript is a reference to the array element the element pointer points
    // to; the operation reads its operands by itself
    if (data.is<types::Subscript>()) {
        Value base = lower_expr(get_node(n, types::Subscript::VALUE));
        Value idx = lower_expr(get_node(n, types::Subscript::IDX));

        const object_type elem_type =
            unit.denoted_type(base).pointee_type(types);

        Value ptr = make_pointer(elem_type);
        insert_op<ops::ElemPtr>(ptr, base, idx);
        return indirect(ptr);
    }

    // get is a reference to the struct field the field pointer points to
    if (data.is<types::Get>()) {
        auto &g = data.get<types::Get>();
        node base = get_node(n, types::Get::BASE);

        // both `value.field` and `pointer->field` (which is `(*pointer).field`)
        Value base_ptr = addr_of_value(lower_expr(base));

        const object_type struct_type =
            unit.denoted_type(base_ptr).pointee_type(types);
        DEBUG_ASSERT(struct_type.is_struct(types));

        const auto &fields = types.get(struct_type.type_id).fields;
        unsigned field_idx = static_cast<unsigned>(
            std::ranges::find_if(
                fields, [&g](const auto &f) { return f.name == g.name; }
            )
            - fields.begin()
        );

        Value ptr = make_pointer(fields[field_idx].type);
        // the index of a field is known statically
        Value idx = make_constant(types.get("uint64_t").make_type(), field_idx);

        insert_op<ops::FieldPtr>(ptr, base_ptr, idx);
        return indirect(ptr);
    }

    // cast makes a new direct value from both direct and indirect references
    if (data.is<types::Cast>()) {
        Value src = lower_expr(get_node(n, types::Cast::VALUE));
        Value dst = make_object(data.type.value());
        insert_op<ops::Cast>(dst, src);
        return dst;
    }

    // all these produce direct values
    if (data.is<types::Call>()) return lower_call(n);
    if (data.is<types::Macro>()) return lower_macro(n);
    if (data.is<types::SizeOf>()) return lower_sizeof(n);

    DEBUG_ASSERT_FORMAT(
        false, "cannot lower expression: '{}'", data.repr(types)
    );
}

Value context::lower_id(node n) {
    auto &id = n->get_data().get<types::ID>();
    const node_t *decl = n->get_data().declaration;
    DEBUG_ASSERT_FORMAT(decl, "unresolved identifier: '{}'", id.name);
    auto it = decls.find(decl);
    DEBUG_ASSERT_FORMAT(
        it != decls.end(), "declaration of '{}' not registered yet", id.name
    );
    return it->second;
}

Value context::lower_binop(node n) {
    const auto &data = n->get_data();
    const auto &bop = data.get<types::BinaryOp>();

    // need this for cases like !cond || f();
    // not to call f() if !cond is True and etc...
    if (bop.op == "&&") return lower_logical_and(n);
    if (bop.op == "||") return lower_logical_or(n);

    Value lhs = lower_expr(get_node(n, types::BinaryOp::LEFT));
    Value rhs = lower_expr(get_node(n, types::BinaryOp::RIGHT));
    Value dst = make_object(data.type.value());
    insert_binop(bop.op, dst, lhs, rhs);

    return dst;
}

Value context::lower_unop(node n) {
    const auto &data = n->get_data();
    const auto &op = data.get<types::UnaryOp>();

    Value arg = lower_expr(get_node(n, types::UnaryOp::ARG));
    Value dst = make_object(data.type.value());
    if (op.op == "-") insert_op<ops::Neg>(dst, arg);
    else if (op.op == "~") insert_op<ops::Inv>(dst, arg);
    else if (op.op == "!") insert_op<ops::Not>(dst, arg);
    else DEBUG_ASSERT_FORMAT(false, "Invalid unary operation `{}`", op.op);

    return dst;
}

Value context::lower_logical_and(node n) {
    const object_type &type = n->get_data().type.value();
    Value res = make_object(type);

    // result is zero bu default
    insert_op<ops::Assign>(res, make_const(type, 0));

    Value l_true = make_label();
    Value l_end = make_label();

    // if not lhs, result is definitelly zero (skip rhs computation)
    insert_op<ops::Branch>(
        lower_expr(get_node(n, types::BinaryOp::LEFT)), l_true, l_end
    );
    insert_op<ops::Label>(l_true);

    // otherwize result is value of rhs
    insert_op<ops::Assign>(
        res, lower_expr(get_node(n, types::BinaryOp::RIGHT))
    );
    insert_op<ops::Label>(l_end);
    return res;
}

Value context::lower_logical_or(node n) {
    const object_type &type = n->get_data().type.value();
    Value res = make_object(type);

    // result is one by default
    insert_op<ops::Assign>(res, make_const(type, 1));

    Value l_false = make_label();
    Value l_end = make_label();

    // if lhs is true, result is definitelly one (skip rhs computation)
    insert_op<ops::Branch>(
        lower_expr(get_node(n, types::BinaryOp::LEFT)), l_end, l_false
    );
    insert_op<ops::Label>(l_false);

    // otherwize result is value of rhs
    insert_op<ops::Assign>(
        res, lower_expr(get_node(n, types::BinaryOp::RIGHT))
    );
    insert_op<ops::Label>(l_end);

    return res;
}

Value context::lower_call(node n) {
    node callee = get_node(n, types::Call::EXPR);
    Value fn_ref = lower_expr(callee);

    // The callee is either a function or a pointer to a function and both are
    // lowered into a call by a function pointer
    const object_type fn_type = unit.denoted_type(fn_ref);
    DEBUG_ASSERT(fn_type.is_function(types));

    Value result = make_object(n->get_data().type.value());

    const auto &params = types.get(fn_type.type_id).fields;

    ops::Call op;
    op.fn = addr_of_value(fn_ref);
    op.dst = result;

    unsigned i = 0;
    for (auto e : n->forward_edges()) {
        if (e->get_data().data < types::Call::ARG0) continue;
        DEBUG_ASSERT(i < params.size());

        // arguments are passed by value
        op.varargs.push_back(
            make_cast(params[i].type, lower_expr(e->target()))
        );
        i += 1;
    }

    insert_op(std::move(op));
    return result;
}

Value context::lower_macro(node n) {
    const auto &macro = n->get_data().get<types::Macro>();

    // `#syscall` is the only macro the semantic analysis accepts
    DEBUG_ASSERT_FORMAT(
        macro.name == "syscall", "unsupported macro `#{}`", macro.name
    );

    ops::Syscall op;
    op.dst = make_object(n->get_data().type.value());
    for (auto e : node_edges(n, types::Macro::ARG0)) {
        op.varargs.push_back(lower_expr(e->target()));
    }

    const Value result = op.dst;
    insert_op(std::move(op));
    return result;
}

Value context::lower_sizeof(node n) {
    auto of = get_node(n, types::SizeOf::OF);
    auto sz = of->get_data().type.value().size_of(types);
    return make_const(n->get_data().type.value(), sz);
}

Value context::lower_string(node n) {
    auto &lit = n->get_data().get<types::StringLiteral>();
    const object_type &type = n->get_data().type.value();

    return make_const(type, lit.value);
}

}; // namespace

std::unique_ptr<contract::hir::TranslationUnit> make_hir(const Ast &ast) {
    auto unit = std::make_unique<contract::hir::TranslationUnit>();
    unit->type_table = &ast.types;
    context ctx(*unit, ast.types);
    ctx.build(ast);
    if (!ctx.errors.empty()) {
        for (auto &msg : ctx.errors) {
            std::cerr << "Semantinc Error: `" << msg << "`" << std::endl;
        }
        return nullptr;
    }
    return unit;
}

} // namespace contract