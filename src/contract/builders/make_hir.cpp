#include <algorithm>
#include <cstdint>
#include <format>
#include <iostream>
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

namespace ops = contract::hir::ops;
using hir::Value;

namespace {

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
types::Literal eval_const_expr(Ast::node_iter n, const TypeTable &tb) {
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
        Ast::node_iter of = get_node(n, types::SizeOf::OF);
        DEBUG_ASSERT(of->get_data().type);
        return types::Literal(of->get_data().type->size_of(tb), 8, false);
    }

    DEBUG_ASSERT_FORMAT(
        false, "not a constant expression: '{}'", data.repr(tb)
    );
    return types::Literal(0, 8, false);
}

void store_scalar(
    std::vector<uint8_t> &bytes,
    std::size_t offset,
    const object_type &type,
    Ast::node_iter expr,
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
    Ast::node_iter init,
    const TypeTable &tb
);

void write_element(
    std::vector<uint8_t> &bytes,
    std::size_t offset,
    const object_type &type,
    Ast::node_iter elem,
    const TypeTable &tb
) {
    if (elem->get_data().is<types::Initializer>())
        write_initializer(bytes, offset, type, elem, tb);
    else store_scalar(bytes, offset, type, elem, tb);
}

void write_initializer(
    std::vector<uint8_t> &bytes,
    std::size_t offset,
    const object_type &type,
    Ast::node_iter init,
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

struct designator {
    Value value;
    object_type type;
    bool indirect = false;
};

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

    Value make_global_object(const object_type &type, std::string_view name);
    Value make_object(const object_type &type);
    Value make_temp(const object_type &type);
    Value make_constant(const object_type &type, uint64_t val);
    Value make_constant(const object_type &type, std::string_view val);
    Value make_label();
    Value make_cast(const object_type &type, Value val);

    bool is_lvalue_node(node n) const;
    bool is_function_type(const object_type &type) const {
        return type.is_function(types);
    }

    Value lower_object_address(node n);
    Value lower_subscript_ptr(node n);
    Value lower_get_ptr(node n);

    designator lower_designator(node n);
    Value read_designator(const designator &d);
    void store_into(const designator &d, Value src);

    template <typename OpT> void push_op(OpT op);

    void emit_binop(std::string_view op, Value dst, Value lhs, Value rhs);

    void build(const Ast &ast);
    Value lower_global_declare(node n);
    void lower_global_init(node n);
    void lower_function(node n);
    void analyse_returns();
    void lower_stmt(node n);
    void lower_if(node n);
    void lower_for(node n);
    void lower_return(node n);
    void lower_assign(node n);

    void lower_init(node lhs_node, node init);
    void lower_init_value(Value dst, node init);
    void lower_init_element(Value dst_ptr, const object_type &type, node elem);

    Value lower_expr(node n);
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
    const auto *ptr = &stmt->get_data();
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

Value context::make_global_object(
    const object_type &type, std::string_view name
) {
    Value id = unit.add<hir::GlobalObject>({.type = type});
    unit.add_global(name, id);
    return id;
}

Value context::make_object(const object_type &type) {
    DEBUG_ASSERT(fn != nullptr);
    Value id = unit.add<hir::Object>({.type = type});
    fn->locals.push_back(id);
    push_op(ops::Object{.obj = id});
    return id;
}

Value context::make_temp(const object_type &type) {
    DEBUG_ASSERT(fn != nullptr);
    Value id = unit.add<hir::Temporary>({.type = type});
    fn->locals.push_back(id);
    return id;
}

Value context::make_constant(const object_type &type, uint64_t val) {
    Value cst = unit.add<hir::Constant>({.type = type, .value = val});
    if (fn) push_op(ops::Const{.cst = cst});
    return cst;
}

Value context::make_constant(const object_type &type, std::string_view val) {
    Value cst =
        unit.add<hir::Constant>({.type = type, .value = std::string(val)});
    if (fn) push_op(ops::Const{.cst = cst});
    return cst;
}

Value context::make_label() { return Value::label(next_label++); }

template <typename OpT> void context::push_op(OpT op) {
    hir::Operation o{.op = std::move(op)};
    o.check("op#" + std::to_string(fn ? fn->ops.size() : 0), unit);
    fn->ops.push_back(std::move(o));
}

Value context::make_cast(const object_type &type, Value val) {
    if (hir::check::types_equal(unit.denoted_type(val), type)) return val;

    Value res = make_temp(type);
    push_op(ops::Cast{.dst = res, .obj = val});
    return res;
}

Value context::lower_global_declare(node n) {
    const auto &data = n->get_data();
    auto &decl = data.get<types::Declare>();
    DEBUG_ASSERT(data.type);
    Value obj = make_global_object(*data.type, decl.name);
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

    unit.get<hir::GlobalObject>(obj).initializer = std::move(bytes);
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
        push_op(ops::Object{.obj = obj});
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
        push_op(ops::Jump{.label = break_stack.back()});
    } else if (data.is<types::Continue>()) {
        DEBUG_ASSERT(!continue_stack.empty());
        push_op(ops::Jump{.label = continue_stack.back()});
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

    if (has_else) {
        l_else = make_label();
        push_op(
            ops::Branch{
                .cond = cond, .true_label = l_then, .false_label = l_else
            }
        );
    } else {
        push_op(
            ops::Branch{
                .cond = cond, .true_label = l_then, .false_label = l_end
            }
        );
    }

    push_op(ops::Label{.label = l_then});
    lower_stmt(get_node(n, types::If::IF_STMT));
    push_op(ops::Jump{.label = l_end});

    if (has_else) {
        push_op(ops::Label{.label = l_else});
        lower_stmt(get_node(n, types::If::ELSE_STMT));
        push_op(ops::Jump{.label = l_end});
    }

    push_op(ops::Label{.label = l_end});
}

void context::lower_for(node n) {
    Value l_cond = make_label();
    Value l_body = make_label();
    Value l_step = make_label();
    Value l_end = make_label();

    break_stack.push_back(l_end);
    continue_stack.push_back(l_step);

    if (has_edge(n, types::For::INIT)) {
        lower_stmt(get_node(n, types::For::INIT));
    }

    push_op(ops::Label{.label = l_cond});
    if (has_edge(n, types::For::COND)) {
        push_op(
            ops::Branch{
                .cond = lower_expr(get_node(n, types::For::COND)),
                .true_label = l_body,
                .false_label = l_end,
            }
        );
    }

    push_op(ops::Label{.label = l_body});
    lower_stmt(get_node(n, types::For::STMT));

    break_stack.pop_back();
    continue_stack.pop_back();

    push_op(ops::Label{.label = l_step});
    if (has_edge(n, types::For::STEP)) {
        lower_stmt(get_node(n, types::For::STEP));
    }

    push_op(ops::Jump{.label = l_cond});
    push_op(ops::Label{.label = l_end});
}

void context::lower_return(node n) {
    if (n->forward_edges().empty()) {
        push_op(ops::Return{});
        return;
    }

    Value res = lower_expr(get_node(n, 0));
    if (!fn->return_type.is_void(types)) res = make_cast(fn->return_type, res);

    ops::Return op;
    op.varargs.push_back(res);
    push_op(std::move(op));
}

void context::store_into(const designator &d, Value src) {
    if (d.indirect) {
        push_op(ops::Store{.src = src, .addr = d.value});
    } else {
        push_op(ops::Assign{.dst = d.value, .src = src});
    }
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

    if (!assign.op.empty()) {
        // the right side is evaluated first
        Value rhs = lower_expr(get_node(rhs_node, types::BinaryOp::RIGHT));
        designator lhs = lower_designator(lhs_node);
        Value lhs_val = read_designator(lhs);

        Value res = make_temp(rhs_node->get_data().type.value());
        const std::string op = assign.op.substr(0, assign.op.size() - 1);
        emit_binop(op, res, lhs_val, rhs);

        // the result is truncated to the type of the lhs on store
        Value final = make_cast(lhs_type, res);
        store_into(lhs, final);
        return;
    }

    // the right side is evaluated first, then the left one
    Value rhs = make_cast(lhs_type, lower_expr(rhs_node));
    designator lhs = lower_designator(lhs_node);
    store_into(lhs, rhs);
}

void context::emit_binop(std::string_view op, Value dst, Value lhs, Value rhs) {
    using BinPred = ops::Binary::Pred;
    using CmpPred = ops::Compare::Pred;

    auto bin = [&](BinPred pred) {
        push_op(ops::Binary{.pr = pred, .dst = dst, .lhs = lhs, .rhs = rhs});
    };
    auto cmp = [&](CmpPred pred) {
        push_op(ops::Compare{.pr = pred, .dst = dst, .lhs = lhs, .rhs = rhs});
    };

    if (op == "+") bin(BinPred::Add);
    else if (op == "-") bin(BinPred::Sub);
    else if (op == "*") bin(BinPred::Mul);
    else if (op == "/") bin(BinPred::Div);
    else if (op == "%") bin(BinPred::Mod);
    else if (op == "&") bin(BinPred::And);
    else if (op == "|") bin(BinPred::Or);
    else if (op == "^") bin(BinPred::Xor);
    else if (op == "<<") bin(BinPred::Shl);
    else if (op == ">>") bin(BinPred::Shr);
    else if (op == "==") cmp(CmpPred::Eq);
    else if (op == "!=") cmp(CmpPred::Ne);
    else if (op == "<") cmp(CmpPred::Lt);
    else if (op == "<=") cmp(CmpPred::Le);
    else if (op == ">") cmp(CmpPred::Gt);
    else if (op == ">=") cmp(CmpPred::Ge);
    else DEBUG_ASSERT_FORMAT(false, "unsupported binary operator: '{}'", op);
}

void context::lower_init(node lhs_node, node init) {
    Value dst = lower_expr(lhs_node);
    lower_init_value(dst, init);
}

void context::lower_init_value(Value dst, node init) {
    const object_type type = unit.denoted_type(dst);
    const object_type uint64_type = types.get("uint64_t").make_type();

    if (type.is_array(types)) {
        const object_type elem_type = type.pointee_type(types);
        object_type ptr_type = elem_type;
        ptr_type.insert_pointer(false);

        unsigned i = 0;
        for (edge e : init->forward_edges()) {
            Value elem_ptr = make_temp(ptr_type);
            Value idx = make_constant(uint64_type, i);
            push_op(ops::PtrToEl{.dst = elem_ptr, .arr = dst, .idx = idx});

            lower_init_element(elem_ptr, elem_type, e->target());
            i += 1;
        }
    } else if (type.is_struct(types)) {
        const auto &fields = types.get(type.type_id).fields;

        object_type ptr_type = type;
        ptr_type.insert_pointer(false);
        Value dst_ptr = make_temp(ptr_type);
        push_op(ops::PtrTo{.dst = dst_ptr, .src = dst});

        unsigned i = 0;
        for (edge e : init->forward_edges()) {
            DEBUG_ASSERT(i < fields.size());
            const object_type &field_type = fields[i].type;

            object_type field_ptr_type = field_type;
            field_ptr_type.insert_pointer(false);
            Value field_ptr = make_temp(field_ptr_type);
            Value idx = make_constant(uint64_type, i);
            push_op(ops::PtrToFl{.dst = field_ptr, .obj = dst_ptr, .idx = idx});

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
    Value src;
    if (elem->get_data().is<types::Initializer>()) {
        src = make_temp(type);
        lower_init_value(src, elem);
    } else {
        src = make_cast(type, lower_expr(elem));
    }

    push_op(ops::Store{.src = src, .addr = dst_ptr});
}

bool context::is_lvalue_node(node n) const {
    const auto &data = n->get_data();

    if (data.is<types::ID>() || data.is<types::Declare>()) return true;
    if (data.is<types::Deref>() || data.is<types::Subscript>()) return true;
    if (data.is<types::Get>()) return true;
    if (data.is<types::Cast>()) return true;

    return false;
}

designator context::lower_designator(node n) {
    const auto &data = n->get_data();

    if (data.is<types::ID>()) {
        Value v = lower_id(n);
        return {v, unit.value_type(v), false};
    }
    if (data.is<types::Declare>()) {
        Value obj = make_object(data.type.value());
        map_id(n, obj);
        return {obj, data.type.value(), false};
    }
    if (data.is<types::Deref>()) {
        Value ptr = lower_expr(get_node(n, types::Deref::BASE));
        return {ptr, data.type.value(), true};
    }
    if (data.is<types::Subscript>()) {
        Value ptr = lower_subscript_ptr(n);
        return {ptr, data.type.value(), true};
    }
    if (data.is<types::Get>()) {
        Value ptr = lower_get_ptr(n);
        return {ptr, data.type.value(), true};
    }
    if (data.is<types::Cast>()) {
        Value v = lower_expr(n);
        return {v, data.type.value(), false};
    }

    DEBUG_ASSERT_FORMAT(false, "cannot lower lvalue: '{}'", data.repr(types));
    return {};
}

Value context::read_designator(const designator &d) {
    if (!d.indirect) return d.value;

    Value res = make_temp(d.type);
    push_op(ops::Load{.dst = res, .addr = d.value});
    return res;
}

Value context::lower_object_address(node n) {
    designator d = lower_designator(n);
    if (d.indirect) return d.value;

    object_type ptr_type = unit.value_type(d.value);
    ptr_type.insert_pointer(false);
    Value addr = make_temp(ptr_type);
    push_op(ops::PtrTo{.dst = addr, .src = d.value});
    return addr;
}

Value context::lower_subscript_ptr(node n) {
    Value base = lower_expr(get_node(n, types::Subscript::VALUE));
    Value idx = lower_expr(get_node(n, types::Subscript::IDX));

    object_type ptr_type = n->get_data().type.value();
    ptr_type.insert_pointer(false);
    Value ptr = make_temp(ptr_type);
    push_op(ops::PtrToEl{.dst = ptr, .arr = base, .idx = idx});
    return ptr;
}

Value context::lower_get_ptr(node n) {
    node base = get_node(n, types::Get::BASE);

    Value base_ptr;
    if (is_lvalue_node(base)) {
        base_ptr = lower_object_address(base);
    } else {
        Value base_val = lower_expr(base);
        object_type ptr_type = unit.denoted_type(base_val);
        ptr_type.insert_pointer(false);
        base_ptr = make_temp(ptr_type);
        push_op(ops::PtrTo{.dst = base_ptr, .src = base_val});
    }

    const object_type struct_type =
        unit.denoted_type(base_ptr).pointee_type(types);
    DEBUG_ASSERT(struct_type.is_struct(types));

    const auto &g = n->get_data().get<types::Get>();
    const auto &fields = types.get(struct_type.type_id).fields;
    auto it = std::ranges::find_if(fields, [&g](const auto &f) {
        return f.name == g.name;
    });
    DEBUG_ASSERT(it != fields.end());
    const unsigned field_idx = it - fields.begin();

    const object_type &field_type = fields[field_idx].type;
    object_type ptr_type = field_type;
    ptr_type.insert_pointer(false);
    Value fl = make_temp(ptr_type);

    // the index of a field is known statically
    Value idx = make_constant(types.get("uint64_t").make_type(), field_idx);
    push_op(ops::PtrToFl{.dst = fl, .obj = base_ptr, .idx = idx});
    return fl;
}

Value context::lower_expr(node n) {
    const auto &data = n->get_data();

    if (data.is<types::StringLiteral>()) return lower_string(n);
    if (data.is<types::Literal>()) {
        auto &lit = data.get<types::Literal>();
        return make_constant(data.type.value(), lit.value);
    }

    if (data.is<types::ID>()) return lower_id(n);
    if (data.is<types::Declare>()) {
        Value obj = make_object(data.type.value());
        map_id(n, obj);
        return obj;
    }

    if (data.is<types::BinaryOp>()) {
        const auto &bop = data.get<types::BinaryOp>();
        if (bop.op == "&&") return lower_logical_and(n);
        if (bop.op == "||") return lower_logical_or(n);
        return lower_binop(n);
    }
    if (data.is<types::UnaryOp>()) return lower_unop(n);

    if (data.is<types::Addr>()) {
        node value = get_node(n, 0);
        if (is_lvalue_node(value)) return lower_object_address(value);

        Value val = lower_expr(value);
        object_type ptr_type = unit.value_type(val);
        ptr_type.insert_pointer(false);
        Value res = make_temp(ptr_type);
        push_op(ops::PtrTo{.dst = res, .src = val});
        return res;
    }

    if (data.is<types::Deref>()) {
        // A function pointer is called through `(*fp)(...)`; that form is
        // handled directly by call lowering.
        if (is_function_type(data.type.value()))
            return lower_expr(get_node(n, types::Deref::BASE));

        designator d = lower_designator(n);
        return read_designator(d);
    }

    if (data.is<types::Subscript>()) {
        designator d = lower_designator(n);
        return read_designator(d);
    }

    if (data.is<types::Get>()) {
        designator d = lower_designator(n);
        return read_designator(d);
    }

    if (data.is<types::Cast>()) {
        Value src = lower_expr(get_node(n, types::Cast::VALUE));
        Value dst = make_temp(data.type.value());
        push_op(ops::Cast{.dst = dst, .obj = src});
        return dst;
    }

    if (data.is<types::Call>()) return lower_call(n);
    if (data.is<types::Macro>()) return lower_macro(n);
    if (data.is<types::SizeOf>()) return lower_sizeof(n);

    DEBUG_ASSERT_FORMAT(
        false, "cannot lower expression: '{}'", data.repr(types)
    );
    return {};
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

    Value lhs = lower_expr(get_node(n, types::BinaryOp::LEFT));
    Value rhs = lower_expr(get_node(n, types::BinaryOp::RIGHT));
    Value dst = make_temp(data.type.value());
    emit_binop(bop.op, dst, lhs, rhs);

    return dst;
}

Value context::lower_unop(node n) {
    const auto &data = n->get_data();
    const auto &op = data.get<types::UnaryOp>();
    using UnPred = ops::Unary::Pred;

    Value arg = lower_expr(get_node(n, types::UnaryOp::ARG));
    Value dst = make_temp(data.type.value());
    if (op.op == "-")
        push_op(ops::Unary{.pr = UnPred::Neg, .dst = dst, .src = arg});
    else if (op.op == "~")
        push_op(ops::Unary{.pr = UnPred::Inv, .dst = dst, .src = arg});
    else if (op.op == "!")
        push_op(ops::Unary{.pr = UnPred::Not, .dst = dst, .src = arg});
    else DEBUG_ASSERT_FORMAT(false, "Invalid unary operation `{}`", op.op);

    return dst;
}

Value context::lower_logical_and(node n) {
    const object_type &type = n->get_data().type.value();
    Value res = make_temp(type);

    Value zero = make_constant(type, 0);
    push_op(ops::Assign{.dst = res, .src = zero});

    Value l_true = make_label();
    Value l_end = make_label();

    Value cond = lower_expr(get_node(n, types::BinaryOp::LEFT));
    push_op(
        ops::Branch{.cond = cond, .true_label = l_true, .false_label = l_end}
    );
    push_op(ops::Label{.label = l_true});

    Value rhs =
        make_cast(type, lower_expr(get_node(n, types::BinaryOp::RIGHT)));
    push_op(ops::Assign{.dst = res, .src = rhs});
    push_op(ops::Label{.label = l_end});
    return res;
}

Value context::lower_logical_or(node n) {
    const object_type &type = n->get_data().type.value();
    Value res = make_temp(type);

    Value one = make_constant(type, 1);
    push_op(ops::Assign{.dst = res, .src = one});

    Value l_false = make_label();
    Value l_end = make_label();

    Value cond = lower_expr(get_node(n, types::BinaryOp::LEFT));
    push_op(
        ops::Branch{.cond = cond, .true_label = l_end, .false_label = l_false}
    );
    push_op(ops::Label{.label = l_false});

    Value rhs =
        make_cast(type, lower_expr(get_node(n, types::BinaryOp::RIGHT)));
    push_op(ops::Assign{.dst = res, .src = rhs});
    push_op(ops::Label{.label = l_end});

    return res;
}

Value context::lower_call(node n) {
    node callee = get_node(n, types::Call::EXPR);

    Value fn_ptr;
    if (callee->get_data().is<types::Deref>()) {
        fn_ptr = lower_expr(get_node(callee, types::Deref::BASE));
    } else {
        Value callee_val = lower_expr(callee);
        if (callee_val.kind == Value::Kind::func) {
            object_type ptr_type = unit.value_type(callee_val);
            ptr_type.insert_pointer(false);
            fn_ptr = make_temp(ptr_type);
            push_op(ops::PtrTo{.dst = fn_ptr, .src = callee_val});
        } else {
            fn_ptr = callee_val;
        }
    }

    const object_type fn_type = unit.denoted_type(fn_ptr);
    DEBUG_ASSERT(fn_type.is_pointer(types));
    const type_info &signature = types.get(fn_type.type_id);

    Value result = make_temp(n->get_data().type.value());

    ops::Call op;
    op.dst = result;
    op.fn = fn_ptr;

    unsigned i = 0;
    for (auto e : n->forward_edges()) {
        if (e->get_data().data < types::Call::ARG0) continue;
        DEBUG_ASSERT(i < signature.fields.size());

        op.varargs.push_back(
            make_cast(signature.fields[i].type, lower_expr(e->target()))
        );
        i += 1;
    }

    push_op(std::move(op));
    return result;
}

Value context::lower_macro(node n) {
    const auto &macro = n->get_data().get<types::Macro>();

    DEBUG_ASSERT_FORMAT(
        macro.name == "syscall", "unsupported macro `#{}`", macro.name
    );

    ops::Syscall op;
    op.dst = make_temp(n->get_data().type.value());
    for (auto e : node_edges(n, types::Macro::ARG0)) {
        op.varargs.push_back(lower_expr(e->target()));
    }

    const Value result = op.dst;
    push_op(std::move(op));
    return result;
}

Value context::lower_sizeof(node n) {
    auto of = get_node(n, types::SizeOf::OF);
    auto sz = of->get_data().type.value().size_of(types);
    return make_constant(n->get_data().type.value(), sz);
}

Value context::lower_string(node n) {
    auto &lit = n->get_data().get<types::StringLiteral>();
    const object_type &type = n->get_data().type.value();

    return make_constant(type, lit.value);
}

}; // namespace

std::unique_ptr<contract::hir::TranslationUnit> make_hir(const Ast &ast) {
    auto unit = std::make_unique<contract::hir::TranslationUnit>();
    unit->type_table = &ast.types;
    context ctx(*unit, ast.types);
    ctx.build(ast);
    if (!ctx.errors.empty()) {
        for (auto &msg : ctx.errors) {
            std::cerr << "Semantic Error: `" << msg << "`" << std::endl;
        }
        return nullptr;
    }
    return unit;
}

} // namespace contract
