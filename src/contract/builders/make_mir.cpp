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

class UnitContext;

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

// Maps the values of a function (or of the whole program) to their places.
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

    // the symbols of global objects, functions and string literals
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

    // The symbol a global object, a function or a string literal is stored in.
    std::optional<mir::SymbolAddr> global_symbol(hir::Value val) const {
        const auto loc = globals.get_value(val);
        if (!loc || !loc->is<mir::SymbolAddr>()) return std::nullopt;
        return loc->get<mir::SymbolAddr>();
    }

    bool is_global_object(hir::Value val) const {
        return hir_unit.value_is<hir::Object>(val) && globals.has(val);
    }

    // The value a reference was built from. An indirect reference shares the
    // id of its pointer, so the kind of the content tells which kind of value
    // the id belongs to.
    hir::Value pointer_value(hir::Value val) const {
        DEBUG_ASSERT(!val.is_direct);
        if (hir_unit.value_is<hir::Object>(hir::Value::obj(val.id, true)))
            return hir::Value::obj(val.id, true);
        if (hir_unit.value_is<hir::Constant>(hir::Value::cst(val.id)))
            return hir::Value::cst(val.id);
        if (hir_unit.value_is<hir::Function>(hir::Value::fn(val.id)))
            return hir::Value::fn(val.id);
        DEBUG_ASSERT_FORMAT(false, "value {} is not a reference", val.id);
        return val;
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
    mir::RVal pointer_of(hir::Value val);
    mir::RVal address_value(const mir::RVal &addr);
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
    // map every value that resides in the global scope
    for (const auto &[name, val] : hir_unit.globals) {
        if (!hir_unit.value_is<hir::Object>(val)) continue;
        const hir::Object &obj = hir_unit.get<hir::Object>(val);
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

    // the functions are declared in the order they are written
    for (const hir::FunctionData &data : hir_unit.functions) {
        const auto addr = mir_unit.add_symbol<mir::Function>({
            .name = data.name,
            .ret_size = data.return_type.is_void(types)
                          ? 0
                          : (unsigned)data.return_type.size_of(types),
        });
        globals.insert_value(data.function_value, mir::Imm::of_symbol(addr));
    }

    // string literals have no source name of their own
    for (const auto &[literal, val] : hir_unit.strings) {
        const unsigned size = literal.size() + 1; // with the null terminator
        const auto addr = mir_unit.add_symbol<mir::GlobalObject>(
            {.name = std::nullopt, .size = size, .initializer = literal}
        );
        globals.insert_value(val, mir::Imm::of_symbol(addr));
    }

    // lower the body of every function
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

    // search for virtual registers, the address of which was ever taken
    for (const hir::Operation &op : data.ops) {
        // search for addrOf instruction
        if (!op.is<hops::AddrOf>()) continue;

        // only addresses of objects are searched
        const auto &addr_op = op.get<hops::AddrOf>();
        if (!unit.hir_unit.value_is<hir::Object>(addr_op.src)) continue;

        // taking address of indirect value is value itself
        if (!addr_op.src.is_direct) continue;

        address_taken.insert(addr_op.src);
    }

    // The results of address computations and of constant loads are not
    // objects of their own: their place is the address or the value itself, so
    // they need no storage.
    std::unordered_set<hir::Value> computed_temporaries;
    for (const hir::Operation &op : data.ops) {
        if (op.is<hops::AddrOf>())
            computed_temporaries.insert(op.get<hops::AddrOf>().dst);
        else if (op.is<hops::ElemPtr>())
            computed_temporaries.insert(op.get<hops::ElemPtr>().dst);
        else if (op.is<hops::FieldPtr>())
            computed_temporaries.insert(op.get<hops::FieldPtr>().dst);
        else if (op.is<hops::Const>())
            computed_temporaries.insert(op.get<hops::Const>().dst);
    }

    size_t size_used = 0;

    // get the hir::Value and map it into the place in function context
    auto allocate = [&](hir::Value obj) -> mir::RVal {
        // check if passed value is local of the function
        DEBUG_ASSERT(!unit.globals.has(obj));

        // the value is expected to be an object (not a constant or a function)
        DEBUG_ASSERT(unit.hir_unit.value_is<hir::Object>(obj));

        // the value is expected to be a direct object (not a reference)
        DEBUG_ASSERT(obj.is_direct);

        // if object is already registered, return it's place
        if (auto obj_opt = locals.get_value(obj)) return obj_opt->where;

        // if object is not registered then place it somewhere
        const object_type &type = unit.hir_unit.value_type(obj);

        // if object is not an aggregate and no pointers on it were taken
        // allocate virtual register for it
        if (!type.is_aggregate(unit.types) && !address_taken.contains(obj))
            return locals.insert_value(obj, mir::Reg::virt(next_reg++)).where;

        // otherwise count the size of object and allocate it to stack frame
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

    // map function parameters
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

    // map function locals, except for the computed temporaries
    for (hir::Value local : data.locals) {
        if (!computed_temporaries.contains(local)) allocate(local);
    }

    func.locals_size = (unsigned)align_up(size_used, 16);
}

mir::RVal to_place(const mir::RVal &val) {
    return std::visit([](const auto &v) -> mir::RVal { return v; }, val);
}

// The place of a value: a register holds the value of a scalar, memory holds
// an aggregate or an object whose address was taken, and a symbol is the
// address of a function or of a string literal.
Place FunctionContext::place(hir::Value val) {
    // an indirect reference denotes what its pointer points to, so its place is
    // the place of the pointer value itself
    if (!val.is_direct) return place(unit.pointer_value(val));

    if (auto loc = locals.get_value(val)) return *loc;

    if (unit.hir_unit.value_is<hir::Object>(val)) {
        if (const auto symbol = unit.global_symbol(val)) {
            // the base of the object is loaded once per function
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
        // a function or a string literal is known by its address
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

    // a value that has no place yet gets a register of its own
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

    // the value of an array is the address of its first element, both when the
    // array is named directly and when it is reached through a pointer
    if (type.is_array(unit.types)) return address_of(val);

    // an indirect reference is read through the pointer it is built from
    if (!val.is_direct) return copy_reg(place_of(val));

    // an aggregate has no value; it is copied as an object
    DEBUG_ASSERT(!unit.is_aggregate(type));

    const Place p = place(val);
    if (p.is<mir::Reg>() || p.is<mir::Imm>()) return p.get<mir::RVal>();

    return copy_reg(p.get<mir::Mem>());
}

void FunctionContext::write_place(hir::Value val, const mir::RVal &src) {
    if (!val.is_direct) {
        emit(mops::Assign{place_of(val), src});
        return;
    }

    const Place p = place(val);
    const uint32_t size = (uint32_t)unit.denoted_size(val);

    if (const auto *reg = std::get_if<mir::Reg>(&p.where)) {
        // a value is never copied into the register that already holds it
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

    // the object is known only by a constant, so it needs a register from now
    // on
    const mir::Reg reg = new_reg();
    locals.insert_value(val, reg);
    emit(mops::Assign{reg, src});
}

mir::Mem FunctionContext::place_of(hir::Value val) {
    const uint32_t size = (uint32_t)unit.denoted_size(val);

    if (!val.is_direct) {
        // the pointer holds the address of the object
        return mir::Mem{copy_reg(pointer_of(val)), 0, size};
    }

    const Place p = place(val);
    if (const auto *mem = std::get_if<mir::Mem>(&p.where))
        return mir::Mem{mem->base_ptr, mem->offset, size};

    DEBUG_ASSERT_FORMAT(false, "value {} has no place in memory", val.id);
    return mir::Mem{mir::Reg::bp(), 0, size};
}

mir::RVal FunctionContext::address_of(hir::Value val) {
    if (!val.is_direct) return pointer_of(val);

    const Place p = place(val);
    if (const auto *mem = std::get_if<mir::Mem>(&p.where))
        return address_value(*mem);
    if (const auto *imm = std::get_if<mir::Imm>(&p.where)) return *imm;

    // a register holds the value of an object, and an object whose address is
    // needed lives in memory
    DEBUG_ASSERT_FORMAT(false, "value {} has no address", val.id);
    return mir::Imm::of(0);
}

mir::RVal FunctionContext::pointer_of(hir::Value val) {
    DEBUG_ASSERT(!val.is_direct);
    const Place p = place(val);

    // a pointer that lives in memory is loaded before it is dereferenced
    if (const auto *mem = std::get_if<mir::Mem>(&p.where))
        return copy_reg(mir::Mem{mem->base_ptr, mem->offset, mir::word_size});
    return address_value(p.where);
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

    // the offset of a memory object is a link-time constant, so it is folded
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
    // an object that has a place of its own receives the address
    if (locals.has(dst) || unit.is_global_object(dst)) {
        write_place(dst, address_value(addr));
        return;
    }

    // a temporary that has none needs no storage at all: the value *is* the
    // address, so the place it names is remembered instead of being computed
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
        return std::nullopt;
    }

    // a constant that was stored into an object is known by its register
    if (const auto loc = locals.get_value(val); loc && loc->is<mir::Imm>()) {
        const mir::Imm &imm = loc->get<mir::Imm>();
        if (imm.is<int64_t>()) return (uint64_t)imm.get<int64_t>();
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

LOWERAGE(Assign) {
    // an object that does not fit into a register is moved as a whole
    if (unit.is_aggregate(unit.denoted_type(op.dst))) {
        copy_object(
            place_of(op.dst),
            place_of(op.obj),
            (uint32_t)unit.denoted_size(op.dst)
        );
        return;
    }

    write_place(op.dst, read_place(op.obj));
}

LOWERAGE(Const) {
    // a temporary object needs no storage: the constant itself is remembered
    if (!locals.has(op.dst) && !unit.is_global_object(op.dst)) {
        const Place cst = place(op.value);
        if (const auto *imm = std::get_if<mir::Imm>(&cst.where)) {
            locals.insert_value(op.dst, *imm);
            return;
        }
    }

    write_place(op.dst, read_place(op.value));
}

LOWERAGE(AddrOf) {
    // the address of an object, of a function or of a string literal; an object
    // that is already known by its address needs no instruction at all
    store_address(op.dst, to_place(address_of(op.src)));
}

LOWERAGE(ElemPtr) {
    const object_type arr_type = unit.denoted_type(op.arr);
    const object_type elem_type =
        unit.denoted_type(op.dst).pointee_type(unit.types);
    const size_t scale = unit.size_of(elem_type);

    // an index that is known statically is folded into the address. The base of
    // a directly named array is its own storage, so the offset of an element is
    // folded into it as well.
    if (const auto idx = constant_of(op.idx)) {
        const mir::RVal base = arr_type.is_array(unit.types) && op.arr.is_direct
                                 ? place(op.arr).where
                                 : to_place(read_place(op.arr));
        store_address(op.dst, offset(base, (int64_t)(*idx * scale)));
        return;
    }

    // an array decays to a pointer to its first element
    const mir::RVal base = read_place(op.arr);

    // `base + index * scale`, with the index scaled by the size of an element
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

LOWERAGE(FieldPtr) {
    const object_type struct_type =
        unit.denoted_type(op.obj).pointee_type(unit.types);
    DEBUG_ASSERT(struct_type.is_struct(unit.types));

    // the index of a field does not change at run time, so the offset of the
    // field is folded into the address of the struct
    const auto index = constant_of(op.idx);
    DEBUG_ASSERT(index.has_value());
    const size_t delta =
        struct_type.field_offset(unit.types, index.value_or(0));

    store_address(op.dst, offset(to_place(read_place(op.obj)), (int64_t)delta));
}

LOWERAGE(Cast) {
    const object_type dst_type = unit.denoted_type(op.dst);
    const object_type src_type = unit.denoted_type(op.obj);

    // an array of the same total size is reinterpreted, so the bytes of the
    // source are copied into the destination
    if (unit.is_aggregate(dst_type)) {
        const auto size = (uint32_t)unit.size_of(dst_type);
        DEBUG_ASSERT(size == unit.size_of(src_type));
        copy_object(place_of(op.dst), place_of(op.obj), size);
        return;
    }

    // an array decays to a pointer to its first element; a scalar is moved
    // through a register
    write_place(op.dst, read_place(op.obj));
}

LOWERAGE(Call) {
    const object_type callee_type = unit.denoted_type(op.fn);
    const type_info &signature = unit.types.get(callee_type.type_id);

    // arguments are passed by value, so every place is passed as it is
    std::vector<mir::RVal> args;
    args.reserve(op.varargs.size());
    for (hir::Value arg : op.varargs) args.push_back(place(arg).where);

    // an aggregate result is written into its place by the callee itself
    std::optional<mir::LVal> result;
    if (!signature.return_type.is_void(unit.types))
        result = as_lvalue(place(op.dst).where);

    emit(mops::Call{read_place(op.fn), std::move(args), result});
}

LOWERAGE(Syscall) {
    // the machine takes every value of a syscall from a register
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

    // the returned value is either a scalar, an address or an aggregate the
    // caller reads out of memory
    emit(mops::Ret{place(op.varargs[0]).where});
}

LOWERAGE(Branch) {
    // the branch falls through when the condition is false
    emit(mops::Branch{read_place(op.cond), op.true_label.id});
    emit(mops::Jmp{op.false_label.id});
}

LOWERAGE(Label) { emit(mops::Label{op.label.id}); }
LOWERAGE(Jump) { emit(mops::Jmp{op.label.id}); }

LOWERAGE(Add) { emit_op(mops::Add{}, op.dst, op.lhs, op.rhs); }
LOWERAGE(Sub) { emit_op(mops::Sub{}, op.dst, op.lhs, op.rhs); }
LOWERAGE(Mul) { emit_op(mops::Mul{}, op.dst, op.lhs, op.rhs); }
LOWERAGE(Div) { emit_op(mops::Div{}, op.dst, op.lhs, op.rhs); }
LOWERAGE(Mod) { emit_op(mops::Mod{}, op.dst, op.lhs, op.rhs); }
LOWERAGE(And) { emit_op(mops::And{}, op.dst, op.lhs, op.rhs); }
LOWERAGE(Or) { emit_op(mops::Or{}, op.dst, op.lhs, op.rhs); }
LOWERAGE(Xor) { emit_op(mops::Xor{}, op.dst, op.lhs, op.rhs); }
LOWERAGE(Shl) { emit_op(mops::Shl{}, op.dst, op.lhs, op.rhs); }
LOWERAGE(Shr) { emit_op(mops::Shr{}, op.dst, op.lhs, op.rhs); }

LOWERAGE(Neg) { emit_op(mops::Neg{}, op.dst, op.src); }
LOWERAGE(Not) { emit_op(mops::Not{}, op.dst, op.src); }
LOWERAGE(Inv) { emit_op(mops::Inv{}, op.dst, op.src); }

LOWERAGE(Eq) {
    emit_op(mops::Cmp{.pred = mops::Cmp::Pred::eq}, op.dst, op.lhs, op.rhs);
}
LOWERAGE(Ne) {
    emit_op(mops::Cmp{.pred = mops::Cmp::Pred::ne}, op.dst, op.lhs, op.rhs);
}
LOWERAGE(Lt) {
    emit_op(mops::Cmp{.pred = mops::Cmp::Pred::lt}, op.dst, op.lhs, op.rhs);
}
LOWERAGE(Le) {
    emit_op(mops::Cmp{.pred = mops::Cmp::Pred::le}, op.dst, op.lhs, op.rhs);
}
LOWERAGE(Gt) {
    emit_op(mops::Cmp{.pred = mops::Cmp::Pred::gt}, op.dst, op.lhs, op.rhs);
}
LOWERAGE(Ge) {
    emit_op(mops::Cmp{.pred = mops::Cmp::Pred::ge}, op.dst, op.lhs, op.rhs);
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

}; // namespace contract