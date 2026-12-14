#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <format>
#include <memory>
#include <optional>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

#include "contract/builders.hpp"
#include "contract/hir/hir.hpp"
#include "contract/hir/operations.hpp"
#include "contract/hir/value.hpp"
#include "contract/mir/mir.hpp"
#include "contract/mir/operations.hpp"
#include "contract/type_info.hpp"
#include "tools/macro_template.hpp"

namespace contract {

namespace hops = hir::ops;
namespace mops = mir::ops;

namespace {

size_t align_up(size_t value, size_t align) {
    return (value + align - 1) / align * align;
}

// The place a value has in the code being lowered.
struct Place {
    template <typename T> constexpr bool is() const {
        if constexpr (std::is_same_v<T, mir::RVal>) return true;
        if constexpr (
            std::is_same_v<T, mir::Reg> || std::is_same_v<T, mir::Imm>
            || std::is_same_v<T, mir::Mem>
        ) {
            return std::holds_alternative<T>(where);
        }
        if constexpr (std::is_same_v<T, mir::SymbolAddr>) {
            return is<mir::Imm>() && get<mir::Imm>().is<T>();
        }
    }

    template <typename T> T get() {
        DEBUG_ASSERT(is<T>());
        if constexpr (std::is_same_v<T, mir::RVal>) return where;
        if constexpr (
            std::is_same_v<T, mir::Reg> || std::is_same_v<T, mir::Imm>
            || std::is_same_v<T, mir::Mem>
        ) {
            return std::get<T>(where);
        }
        if constexpr (std::is_same_v<T, mir::SymbolAddr>) {
            return get<mir::Imm>().get<T>();
        }
    }

    template <typename T> T get() const {
        return const_cast<Place *>(this)->get<T>();
    }

    mir::RVal where;
};

struct ValueTable {
    std::optional<Place> get_value(hir::Value val) const {
        const auto it = mapping.find(val);
        if (it == mapping.end()) return std::nullopt;
        return it->second;
    }

    Place insert_value(hir::Value val, mir::RVal where) {
        const auto it =
            mapping.insert_or_assign(val, Place{std::move(where)}).first;
        return it->second;
    }

    bool has(hir::Value val) const { return mapping.contains(val); }

    std::unordered_map<hir::Value, Place> mapping;
};

struct UnitContext {
    UnitContext(
        mir::TranslationUnit &out, const hir::TranslationUnit &hir_unit
    ) : mir_unit(out), hir_unit(hir_unit), types(*hir_unit.type_table) {}

    mir::TranslationUnit &mir_unit;
    const hir::TranslationUnit &hir_unit;
    const TypeTable &types;
    ValueTable globals;

    void build();

    const object_type &value_type(hir::Value val) const {
        return hir_unit.value_type(val);
    }

    object_type denoted_type(hir::Value val) const {
        return hir_unit.denoted_type(val);
    }

    uint64_t size_of(const object_type &type) const {
        return type.size_of(types);
    }

    uint64_t denoted_size(hir::Value val) const {
        return denoted_type(val).size_of(types);
    }

    bool is_aggregate(const object_type &type) const {
        return type.is_aggregate(types);
    }

    std::optional<mir::SymbolAddr> global_symbol(hir::Value val) const {
        const auto loc = globals.get_value(val);
        if (!loc || !loc->is<mir::SymbolAddr>()) return std::nullopt;
        return loc->get<mir::SymbolAddr>();
    }

    bool is_global_object(hir::Value val) const {
        return hir_unit.value_is<hir::GlobalObject>(val) && globals.has(val);
    }
};

struct FunctionContext {
    FunctionContext(
        UnitContext &unit, mir::Function &fn, const hir::FunctionData &data
    ) : unit(unit), func(fn), data(data) {}

    UnitContext &unit;
    mir::Function &func;
    const hir::FunctionData &data;

    ValueTable locals;
    std::unordered_map<hir::Value, mir::Reg> global_regs;
    uint32_t next_reg = 0;

    void allocate_objects();
    void lower_instructions();

    mir::Reg new_reg() { return mir::Reg::virt(next_reg++); }

    Place place(hir::Value val);
    mir::RVal read_place(hir::Value val);
    void write_place(hir::Value val, const mir::RVal &src);
    mir::Mem place_of(hir::Value val);
    mir::RVal address_of(hir::Value val);
    mir::RVal address_value(const mir::RVal &addr);
    mir::RVal memory_addr(mir::RVal base);
    mir::RVal offset(mir::RVal base, int64_t delta);
    void store_address(hir::Value dst, const mir::RVal &addr);
    mir::Reg copy_reg(const mir::RVal &val);
    void copy_object(const mir::Mem &dst, const mir::Mem &src, uint32_t size);
    std::optional<uint64_t> constant_of(hir::Value val) const;

    template <typename OpT> void emit(OpT op);
    template <typename LirOp, typename... Hirs>
    void emit_op(LirOp op, const Hirs &...hirs);

    template <typename HirOp> void lower(const HirOp &op);
};

void UnitContext::build() {
    for (const auto &[name, val] : hir_unit.globals) {
        if (!hir_unit.value_is<hir::GlobalObject>(val)) continue;
        const hir::GlobalObject &obj = hir_unit.get<hir::GlobalObject>(val);
        const size_t size = obj.type.size_of(types);

        mir::GlobalObject global{
            .name = name,
            .size = (unsigned)size,
        };
        if (!obj.initializer.empty()) global.initializer = obj.initializer;

        const auto addr =
            mir_unit.add_symbol<mir::GlobalObject>(std::move(global));
        globals.insert_value(val, mir::Imm::of_symbol(addr));
    }

    for (const hir::FunctionData &data : hir_unit.functions) {
        const auto addr = mir_unit.add_symbol<mir::Function>({
            .name = data.name,
            .ret_size = data.return_type.is_void(types)
                          ? 0
                          : (unsigned)data.return_type.size_of(types),
        });
        globals.insert_value(data.function_value, mir::Imm::of_symbol(addr));
    }

    for (const auto &[literal, val] : hir_unit.strings) {
        const unsigned size = literal.size() + 1;
        const auto addr = mir_unit.add_symbol<mir::GlobalObject>(
            {.name = std::nullopt, .size = size, .initializer = literal}
        );
        globals.insert_value(val, mir::Imm::of_symbol(addr));
    }

    for (const hir::FunctionData &data : hir_unit.functions) {
        FunctionContext fn(
            *this,
            mir_unit.get_symbol<mir::Function>(
                *global_symbol(data.function_value)
            ),
            data
        );
        fn.allocate_objects();
        fn.lower_instructions();
    }
}

void FunctionContext::allocate_objects() {
    std::unordered_set<hir::Value> address_taken;

    for (const hir::Operation &op : data.ops) {
        if (!op.is<hops::PtrTo>()) continue;
        const auto &addr_op = op.get<hops::PtrTo>();
        if (unit.hir_unit.value_is<hir::Object>(addr_op.src)
            || unit.hir_unit.value_is<hir::Temporary>(addr_op.src))
            address_taken.insert(addr_op.src);
    }

    std::unordered_set<hir::Value> computed_temporaries;
    for (const hir::Operation &op : data.ops) {
        if (op.is<hops::PtrTo>())
            computed_temporaries.insert(op.get<hops::PtrTo>().dst);
        else if (op.is<hops::PtrToEl>())
            computed_temporaries.insert(op.get<hops::PtrToEl>().dst);
        else if (op.is<hops::PtrToFl>())
            computed_temporaries.insert(op.get<hops::PtrToFl>().dst);
    }

    size_t size_used = 0;

    auto allocate = [&](hir::Value obj) -> mir::RVal {
        DEBUG_ASSERT(!unit.globals.has(obj));
        DEBUG_ASSERT(
            unit.hir_unit.value_is<hir::Object>(obj)
            || unit.hir_unit.value_is<hir::Temporary>(obj)
        );

        if (auto obj_opt = locals.get_value(obj)) return obj_opt->where;

        const object_type &type = unit.hir_unit.value_type(obj);

        if (!type.is_aggregate(unit.types) && !address_taken.contains(obj))
            return locals.insert_value(obj, mir::Reg::virt(next_reg++)).where;

        const size_t size = type.size_of(unit.types);
        size_used = align_up(size_used, type.align_of(unit.types));
        size_used += size;
        return locals
            .insert_value(
                obj,
                mir::Mem{
                    .base_ptr = mir::Reg::bp(),
                    .offset = -(int32_t)size_used,
                    .size = (uint32_t)size
                }
            )
            .where;
    };

    for (hir::Value param : data.params) {
        const mir::RVal where = allocate(param);
        mir::LVal slot;
        if (const auto *reg = std::get_if<mir::Reg>(&where)) slot = *reg;
        else slot = std::get<mir::Mem>(where);
        func.params.push_back({
            .value = std::move(slot),
            .size =
                (unsigned)unit.hir_unit.value_type(param).size_of(unit.types),
        });
    }

    for (hir::Value local : data.locals) {
        if (!computed_temporaries.contains(local)) allocate(local);
    }

    func.locals_size = (unsigned)align_up(size_used, 16);
}

mir::RVal to_place(const mir::RVal &val) {
    return std::visit([](const auto &v) -> mir::RVal { return v; }, val);
}

Place FunctionContext::place(hir::Value val) {
    if (auto loc = locals.get_value(val)) return *loc;

    if (unit.hir_unit.value_is<hir::GlobalObject>(val)) {
        if (const auto symbol = unit.global_symbol(val)) {
            if (auto it = global_regs.find(val); it != global_regs.end())
                return Place{
                    mir::Mem{it->second, 0, (uint32_t)unit.denoted_size(val)}
                };
            const mir::Reg reg = new_reg();
            emit(mops::Assign{reg, mir::Imm::of_symbol(*symbol)});
            global_regs.emplace(val, reg);
            return Place{mir::Mem{reg, 0, (uint32_t)unit.denoted_size(val)}};
        }
    } else if (auto loc = unit.globals.get_value(val)) {
        return *loc;
    }

    if (unit.hir_unit.value_is<hir::Constant>(val)) {
        const auto &konst = unit.hir_unit.get<hir::Constant>(val);
        if (const auto *v = std::get_if<uint64_t>(&konst.value))
            return Place{mir::Imm::of((int64_t)*v)};
        if (const auto *g =
                std::get_if<hir::Constant::GlobalAddr>(&konst.value)) {
            if (const auto symbol = unit.global_symbol(g->global))
                return Place{mir::Imm::of_symbol(*symbol)};
            return Place{place(g->global).where};
        }
        DEBUG_ASSERT_FORMAT(false, "constant {} has no place", val.id);
    }

    const mir::Reg reg = new_reg();
    locals.insert_value(val, reg);
    return Place{reg};
}

namespace {

mir::LVal as_lvalue(const mir::RVal &val) {
    if (const auto *reg = std::get_if<mir::Reg>(&val)) return *reg;
    if (const auto *mem = std::get_if<mir::Mem>(&val)) return *mem;
    DEBUG_ASSERT_FORMAT(false, "{}", "an immediate is not a destination");
    return mir::Reg::virt(0);
}

}; // namespace

mir::RVal FunctionContext::read_place(hir::Value val) {
    const object_type type = unit.denoted_type(val);

    if (type.is_array(unit.types)) return address_of(val);

    DEBUG_ASSERT(!unit.is_aggregate(type));

    const Place p = place(val);
    if (p.is<mir::Reg>() || p.is<mir::Imm>()) return p.get<mir::RVal>();

    return copy_reg(p.get<mir::Mem>());
}

void FunctionContext::write_place(hir::Value val, const mir::RVal &src) {
    const Place p = place(val);
    const uint32_t size = (uint32_t)unit.denoted_size(val);

    if (const auto *reg = std::get_if<mir::Reg>(&p.where)) {
        if (const auto *s = std::get_if<mir::Reg>(&src);
            s != nullptr && s->id == reg->id) {
            return;
        }
        emit(mops::Assign{*reg, src});
        return;
    }

    if (const auto *mem = std::get_if<mir::Mem>(&p.where)) {
        emit(mops::Assign{mir::Mem{mem->base_ptr, mem->offset, size}, src});
        return;
    }

    const mir::Reg reg = new_reg();
    locals.insert_value(val, reg);
    emit(mops::Assign{reg, src});
}

mir::Mem FunctionContext::place_of(hir::Value val) {
    const uint32_t size = (uint32_t)unit.denoted_size(val);
    const Place p = place(val);
    if (const auto *mem = std::get_if<mir::Mem>(&p.where))
        return mir::Mem{mem->base_ptr, mem->offset, size};

    DEBUG_ASSERT_FORMAT(false, "value {} has no place in memory", val.id);
    return mir::Mem{mir::Reg::bp(), 0, size};
}

mir::RVal FunctionContext::address_of(hir::Value val) {
    const Place p = place(val);
    if (const auto *mem = std::get_if<mir::Mem>(&p.where))
        return address_value(*mem);
    if (const auto *imm = std::get_if<mir::Imm>(&p.where)) return *imm;

    DEBUG_ASSERT_FORMAT(false, "value {} has no address", val.id);
    return mir::Imm::of(0);
}

mir::RVal FunctionContext::address_value(const mir::RVal &addr) {
    if (const auto *reg = std::get_if<mir::Reg>(&addr)) return *reg;
    if (const auto *imm = std::get_if<mir::Imm>(&addr)) return *imm;

    const mir::Mem &mem = std::get<mir::Mem>(addr);
    if (mem.offset == 0) return mem.base_ptr;

    const mir::Reg reg = new_reg();
    emit(mops::Add{reg, mem.base_ptr, mir::Imm::of(mem.offset)});
    return reg;
}

mir::RVal FunctionContext::offset(mir::RVal base, int64_t delta) {
    if (delta == 0) return base;

    if (const auto *mem = std::get_if<mir::Mem>(&base)) {
        return mir::Mem{
            mem->base_ptr, (int32_t)(mem->offset + delta), mem->size
        };
    }

    const mir::Reg res = new_reg();
    emit(mops::Add{res, copy_reg(address_value(base)), mir::Imm::of(delta)});
    return res;
}

void FunctionContext::store_address(hir::Value dst, const mir::RVal &addr) {
    if (locals.has(dst) || unit.is_global_object(dst)) {
        write_place(dst, address_value(addr));
        return;
    }

    const mir::RVal value = address_value(addr);
    locals.insert_value(dst, to_place(value));
}

mir::Reg FunctionContext::copy_reg(const mir::RVal &val) {
    if (const auto *reg = std::get_if<mir::Reg>(&val)) return *reg;

    const mir::Reg reg = new_reg();
    emit(mops::Assign{reg, val});
    return reg;
}

void FunctionContext::copy_object(
    const mir::Mem &dst, const mir::Mem &src, uint32_t size
) {
    emit(mops::MemMove{dst, src, mir::Imm::of((int64_t)size)});
}

std::optional<uint64_t> FunctionContext::constant_of(hir::Value val) const {
    if (unit.hir_unit.value_is<hir::Constant>(val)) {
        const auto &konst = unit.hir_unit.get<hir::Constant>(val);
        if (const auto *v = std::get_if<uint64_t>(&konst.value)) return *v;
    }
    return std::nullopt;
}

template <typename OpT> void FunctionContext::emit(OpT op) {
    func.ops.push_back(mir::Instruction::make<OpT>(std::move(op)));
}

template <typename LirOp, typename... Hirs>
void FunctionContext::emit_op(LirOp op, const Hirs &...hirs) {
    std::array<hir::Value, sizeof...(Hirs)> args{hirs...};
    std::size_t index = 0;

    op.for_each_operand([&](auto &field, auto tag) {
        using Tag = std::decay_t<decltype(tag)>;
        constexpr mir::access category = Tag::value;
        if constexpr (category == mir::access::value)
            field = read_place(args[index++]);
        else if constexpr (category == mir::access::lvalue)
            field = as_lvalue(place(args[index++]).where);
        else static_assert(category == mir::access::none);
    });

    emit(std::move(op));
}

#define LOWERAGE(hir_op) \
    template <>          \
    void FunctionContext::lower<hops::hir_op>(const hops::hir_op &op)

LOWERAGE(Object) { (void)op; }
LOWERAGE(Const) { (void)op; }
LOWERAGE(Phi) { (void)op; }

LOWERAGE(Assign) {
    if (unit.is_aggregate(unit.denoted_type(op.dst))) {
        copy_object(
            place_of(op.dst),
            place_of(op.src),
            (uint32_t)unit.denoted_size(op.dst)
        );
        return;
    }

    write_place(op.dst, read_place(op.src));
}

LOWERAGE(PtrTo) { store_address(op.dst, to_place(address_of(op.src))); }

LOWERAGE(PtrToEl) {
    const object_type elem_type =
        unit.denoted_type(op.dst).pointee_type(unit.types);
    const size_t scale = unit.size_of(elem_type);

    if (const auto idx = constant_of(op.idx)) {
        const mir::RVal base = to_place(read_place(op.arr));
        store_address(op.dst, offset(base, (int64_t)(*idx * scale)));
        return;
    }

    const mir::RVal base = read_place(op.arr);
    mir::Reg index = copy_reg(read_place(op.idx));
    if (scale != 1) {
        const mir::Reg scaled = new_reg();
        if (std::has_single_bit(scale)) {
            emit(
                mops::Shl{
                    scaled,
                    index,
                    mir::Imm::of((int64_t)std::countr_zero(scale))
                }
            );
        } else {
            emit(mops::Mul{scaled, index, mir::Imm::of((int64_t)scale)});
        }
        index = scaled;
    }

    const mir::Reg address = new_reg();
    emit(mops::Add{address, copy_reg(base), index});
    store_address(op.dst, address);
}

LOWERAGE(PtrToFl) {
    const object_type struct_type =
        unit.denoted_type(op.obj).pointee_type(unit.types);
    DEBUG_ASSERT(struct_type.is_struct(unit.types));

    const auto index = constant_of(op.idx);
    DEBUG_ASSERT(index.has_value());
    const size_t delta =
        struct_type.field_offset(unit.types, index.value_or(0));

    store_address(op.dst, offset(to_place(read_place(op.obj)), (int64_t)delta));
}

LOWERAGE(Load) {
    const object_type dst_type = unit.denoted_type(op.dst);
    const uint32_t size = (uint32_t)unit.size_of(dst_type);
    const mir::Reg base = copy_reg(read_place(op.addr));
    const mir::Mem source{base, 0, size};

    if (unit.is_aggregate(dst_type)) {
        copy_object(place_of(op.dst), source, size);
        return;
    }

    write_place(op.dst, copy_reg(source));
}

LOWERAGE(Store) {
    const object_type src_type = unit.denoted_type(op.src);
    const uint32_t size = (uint32_t)unit.size_of(src_type);
    const mir::Reg base = copy_reg(read_place(op.addr));
    const mir::Mem target{base, 0, size};

    if (unit.is_aggregate(src_type)) {
        copy_object(target, place_of(op.src), size);
        return;
    }

    emit(mops::Assign{target, read_place(op.src)});
}

LOWERAGE(Cast) {
    const object_type dst_type = unit.denoted_type(op.dst);
    const object_type src_type = unit.denoted_type(op.obj);

    if (unit.is_aggregate(dst_type)) {
        const auto size = (uint32_t)unit.size_of(dst_type);
        DEBUG_ASSERT(size == unit.size_of(src_type));
        copy_object(place_of(op.dst), place_of(op.obj), size);
        return;
    }

    write_place(op.dst, read_place(op.obj));
}

LOWERAGE(Call) {
    const object_type callee_type = unit.denoted_type(op.fn);
    const type_info &signature = unit.types.get(callee_type.type_id);

    std::vector<mir::RVal> args;
    args.reserve(op.varargs.size());
    for (hir::Value arg : op.varargs) args.push_back(place(arg).where);

    std::optional<mir::LVal> result;
    if (!signature.return_type.is_void(unit.types))
        result = as_lvalue(place(op.dst).where);

    emit(mops::Call{read_place(op.fn), std::move(args), result});
}

LOWERAGE(Syscall) {
    std::vector<mir::RVal> args;
    args.reserve(op.varargs.size());
    for (hir::Value arg : op.varargs) args.push_back(read_place(arg));

    emit(mops::Syscall{as_lvalue(place(op.dst).where), std::move(args)});
}

LOWERAGE(Return) {
    if (op.varargs.empty()) {
        emit(mops::Ret{std::nullopt});
        return;
    }

    emit(mops::Ret{place(op.varargs[0]).where});
}

LOWERAGE(Branch) {
    emit(mops::Branch{read_place(op.cond), op.true_label.id});
    emit(mops::Jmp{op.false_label.id});
}

LOWERAGE(Label) { emit(mops::Label{op.label.id}); }
LOWERAGE(Jump) { emit(mops::Jmp{op.label.id}); }

LOWERAGE(Binary) {
    using Pred = hops::Binary::Pred;
    switch (op.pr) {
    case Pred::Add: emit_op(mops::Add{}, op.dst, op.lhs, op.rhs); break;
    case Pred::Sub: emit_op(mops::Sub{}, op.dst, op.lhs, op.rhs); break;
    case Pred::Mul: emit_op(mops::Mul{}, op.dst, op.lhs, op.rhs); break;
    case Pred::Div: emit_op(mops::Div{}, op.dst, op.lhs, op.rhs); break;
    case Pred::Mod: emit_op(mops::Mod{}, op.dst, op.lhs, op.rhs); break;
    case Pred::And: emit_op(mops::And{}, op.dst, op.lhs, op.rhs); break;
    case Pred::Or: emit_op(mops::Or{}, op.dst, op.lhs, op.rhs); break;
    case Pred::Xor: emit_op(mops::Xor{}, op.dst, op.lhs, op.rhs); break;
    case Pred::Shl: emit_op(mops::Shl{}, op.dst, op.lhs, op.rhs); break;
    case Pred::Shr: emit_op(mops::Shr{}, op.dst, op.lhs, op.rhs); break;
    }
}

LOWERAGE(Unary) {
    using Pred = hops::Unary::Pred;
    switch (op.pr) {
    case Pred::Neg: emit_op(mops::Neg{}, op.dst, op.src); break;
    case Pred::Not: emit_op(mops::Not{}, op.dst, op.src); break;
    case Pred::Inv: emit_op(mops::Inv{}, op.dst, op.src); break;
    }
}

LOWERAGE(Compare) {
    using Pred = hops::Compare::Pred;
    using MPred = mops::Cmp::Pred;
    auto cmp = [&](MPred pred) {
        emit_op(mops::Cmp{.pred = pred}, op.dst, op.lhs, op.rhs);
    };
    switch (op.pr) {
    case Pred::Eq: cmp(MPred::eq); break;
    case Pred::Ne: cmp(MPred::ne); break;
    case Pred::Lt: cmp(MPred::lt); break;
    case Pred::Le: cmp(MPred::le); break;
    case Pred::Gt: cmp(MPred::gt); break;
    case Pred::Ge: cmp(MPred::ge); break;
    }
}

void FunctionContext::lower_instructions() {
    for (const hir::Operation &op : data.ops)
        std::visit([this](const auto &o) { lower(o); }, op.op);
}

}; // namespace

std::unique_ptr<mir::TranslationUnit>
make_mir(const hir::TranslationUnit &unit) {
    if (unit.type_table == nullptr) return nullptr;

    auto result = std::make_unique<mir::TranslationUnit>();
    UnitContext ctx(*result, unit);
    ctx.build();

    return result;
}

} // namespace contract
