#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

#include "contract/builders.hpp"
#include "contract/hir/hir.hpp"
#include "contract/hir/operations.hpp"
#include "contract/lir/lir.hpp"
#include "contract/lir/operations.hpp"
#include "contract/type_info.hpp"
#include "tools/macro_template.hpp"

namespace contract {

namespace {

namespace hops = hir::ops;
namespace lops = lir::ops;

using lir::AnyPlace;
using lir::Imm;
using lir::Instruction;
using lir::Mem;
using lir::Reg;
using lir::rval;

// A place an operation writes into: the register that holds the object or the
// memory object itself.
using place_t = std::variant<Reg, Mem>;

// Where the value of a hir value lives.
struct Place {
    AnyPlace op;
    bool is_address = false;
};

AnyPlace as_operand(const rval &val) {
    if (const auto *reg = std::get_if<Reg>(&val)) return *reg;
    return std::get<Imm>(val);
}

AnyPlace as_operand(const place_t &val) {
    if (const auto *reg = std::get_if<Reg>(&val)) return *reg;
    return std::get<Mem>(val);
}

size_t align_up(size_t value, size_t align) {
    return (value + align - 1) / align * align;
}

uint8_t section_align(size_t size) {
    if (size >= 8) return 8;
    if (size >= 4) return 4;
    if (size >= 2) return 2;
    return 1;
}

// Number of bytes a single load or store moves when an object is copied.
uint32_t chunk_size(uint32_t remaining) {
    if (remaining >= 8) return 8;
    if (remaining >= 4) return 4;
    if (remaining >= 2) return 2;
    return 1;
}

class LoweringUnit;

// Where the value of every hir::hir::Value lives at the LIR stage.
class ValueTable {
  public:
    explicit ValueTable(const LoweringUnit &unit) : unit(unit) {}

    // records the place a value lives in
    void insert_value(hir::Value val, AnyPlace op, bool is_address = false);

    // whether a stage has already given the value a place
    bool has(hir::Value val) const { return values.contains(val.id); }

    // the place of the value, or the value itself when it is a constant
    Place get_palce(hir::Value val) const;

    std::optional<Place> find(hir::Value val) const;

  private:
    const LoweringUnit &unit;
    std::unordered_map<unsigned, Place> values;
};

// State of the whole translation unit.
class LoweringUnit {
  public:
    LoweringUnit(
        lir::TranslationUnit &out, const hir::TranslationUnit &hir_unit
    ) : out(out), hir(hir_unit), types(*hir_unit.type_table), table(*this) {}

    void build();

    const object_type &value_type(hir::Value val) const {
        return hir.value_type(val);
    }

    // the type of the object a reference denotes
    object_type denoted_type(hir::Value val) const {
        return hir.denoted_type(val);
    }

    size_t size_of(const object_type &type) const {
        return type.size_of(types);
    }

    bool is_aggregate(const object_type &type) const noexcept {
        return type.is_array(types) || type.is_struct(types);
    }

    lir::TranslationUnit &out;
    const hir::TranslationUnit &hir;
    const TypeTable &types;

    ValueTable table;

    // hir function id -> id of the lir function
    std::unordered_map<unsigned, unsigned> fn_ids;

    // layout of the data section
    helpers::string_map<int32_t> strings;
    size_t data_size = 0;

  private:
    void collect_strings();
    void emit_globals();
    void declare_functions();

    int32_t add_string(std::string_view value);
};

// State of the function being lowered.
class LoweringFunction {
  public:
    LoweringFunction(LoweringUnit &unit, lir::Function &out) :
        unit(unit), out(out) {}

    void allocate_objects(const hir::FunctionData &data);
    void lower_instructions(const hir::FunctionData &data);

    const object_type &value_type(hir::Value val) const {
        return unit.value_type(val);
    }

    object_type denoted_type(hir::Value val) const {
        return unit.denoted_type(val);
    }

    size_t size_of(const object_type &type) const { return unit.size_of(type); }

    uint32_t pointed_size(const object_type &type) const;

    size_t denoted_size(hir::Value val) const {
        return unit.size_of(unit.denoted_type(val));
    }

    bool is_aggregate(const object_type &type) const {
        return unit.is_aggregate(type);
    }

    void insert_value(hir::Value val, AnyPlace op, bool is_address = false) {
        unit.table.insert_value(val, op, is_address);
    }

    template <typename OpT> void emit(OpT op) {
        out.ops.emplace_back(Instruction{std::move(op)});
    }

    // convert hir::Value into one of lir reference abstractions
    rval value_of(hir::Value val);
    Mem place_of(hir::Value val);
    place_t dest_of(hir::Value val);
    AnyPlace pointer_of(hir::Value val);
    AnyPlace address_of(hir::Value val);
    AnyPlace argument_of(hir::Value val);
    std::optional<uint64_t> constant_of(hir::Value val) const;

    // The address an operand that names a place stands for, as a value.
    rval address_value(const AnyPlace &addr);

    // `base + delta`, with the offset folded into the address.
    AnyPlace offset_value(const AnyPlace &base, int64_t delta);

    // Records the address an operation computed for `dst`: an object that has a
    // place of its own receives it, and a temporary that has none is the
    // address, so no instruction is emitted in that case.
    void store_address(hir::Value dst, const AnyPlace &addr);

    // Writes a value into the place of an object.
    void store_into(hir::Value dst, const rval &val);

    // A load and a store move the object the operand names, so neither of them
    // moves more than a machine word: a larger object is copied with a chain of
    // loads and stores.
    Reg load_object(const Mem &src);
    void copy_object(const Mem &dst, const Mem &src, uint32_t size);

    // Reads a value into a register, which may take an instruction.
    Reg new_reg() { return Reg::virt(next_reg++); }
    Reg copy_reg(const rval &val);

    void emit_store(const Mem &dst, const rval &src);

    LoweringUnit &unit;
    lir::Function &out;

  private:
    // the place of the value, a register is given on demand
    Place get_place(hir::Value val);

    unsigned next_reg = Reg::VIRTUAL0;
};

void ValueTable::insert_value(hir::Value val, AnyPlace op, bool is_address) {
    values.insert_or_assign(val.id, Place{std::move(op), is_address});
}

std::optional<Place> ValueTable::find(hir::Value val) const {
    const auto it = values.find(val.id);
    if (it == values.end()) return std::nullopt;
    return it->second;
}

Place ValueTable::get_palce(hir::Value val) const {
    if (auto palce = find(val)) return *palce;

    if (val.kind == hir::Value::Kind::constant) {
        const hir::Constant &konst = unit.hir.get<hir::Constant>(val);

        // an integer constant needs no storage: the value is the constant
        if (const auto *value = std::get_if<uint64_t>(&konst.value))
            return Place{Imm::of((int64_t)*value)};

        // the value of a global object is the address of its first byte
        if (const auto *global =
                std::get_if<hir::Constant::GlobalAddr>(&konst.value))
            return Place{get_palce(global->global).op, true};
    }

    DEBUG_ASSERT_FORMAT(false, "value {} has no location assigned", val.id);
    return Place{Imm::of(0)};
}

Place LoweringFunction::get_place(hir::Value val) {
    if (auto palce = unit.table.find(val)) return *palce;

    // a constant is its own value
    if (val.kind != hir::Value::Kind::object) return unit.table.get_palce(val);

    const Reg reg = new_reg();
    insert_value(val, reg);
    return Place{reg};
}

rval LoweringFunction::value_of(hir::Value val) {
    // an indirect reference reaches its object through the pointer it is built
    // from, so the object is read through that pointer
    if (val.kind == hir::Value::Kind::object && !val.is_direct)
        return load_object(place_of(val));

    const Place palce = get_place(val);

    // the value of a pointer that is known statically is the address of the
    // place it names
    if (palce.is_address) return address_value(palce.op);

    // a value that lives in a register or is a literal is the value itself
    if (const auto *reg = std::get_if<Reg>(&palce.op)) return *reg;
    if (const auto *imm = std::get_if<Imm>(&palce.op)) return *imm;

    // an object that lives in memory is read into a register
    return load_object(place_of(val));
}

Mem LoweringFunction::place_of(hir::Value val) {
    const auto size = (uint32_t)denoted_size(val);
    const Place palce = get_place(val);

    if (const auto *mem = std::get_if<Mem>(&palce.op)) {
        // the memory object is reached without computing the pointer first when
        // the place is named by the table itself
        if (palce.is_address || val.is_direct)
            return Mem{mem->base_ptr, mem->offset, size};

        // the operand is a pointer that lives in memory, so it is read first
        const Reg pointer =
            load_object(Mem{mem->base_ptr, mem->offset, lir::word_size});
        return Mem{pointer, 0, size};
    }

    // an indirect reference reaches its object through the pointer that is the
    // value of the object it is built from
    if (!val.is_direct) {
        if (const auto *reg = std::get_if<Reg>(&palce.op))
            return Mem{*reg, 0, size};
        return Mem{copy_reg(std::get<Imm>(palce.op)), 0, size};
    }

    // a direct reference that names no memory object lives in a register, and a
    // register has no address
    DEBUG_ASSERT_FORMAT(false, "value {} has no place in memory", val.id);
    return Mem{Reg::bp(), 0, size};
}

AnyPlace LoweringFunction::pointer_of(hir::Value val) {
    const Place palce = get_place(val);

    // a pointer that is known statically is the place it names
    if (palce.is_address) return palce.op;

    // a value in a register or a literal is the pointer itself
    if (const auto *reg = std::get_if<Reg>(&palce.op)) return *reg;
    if (const auto *imm = std::get_if<Imm>(&palce.op)) return *imm;

    // the pointer lives in memory, so it is read from there
    const auto &home = std::get<Mem>(palce.op);
    return load_object(Mem{home.base_ptr, home.offset, lir::word_size});
}

AnyPlace LoweringFunction::address_of(hir::Value val) {
    // the value of a function is the address of its code
    if (val.kind != hir::Value::Kind::object)
        return unit.table.get_palce(val).op;

    // an object behind a pointer is reached through the value of that pointer
    if (!val.is_direct) return pointer_of(val);

    // the address of an object is the place it lives in
    const Place palce = get_place(val);
    const auto *mem = std::get_if<Mem>(&palce.op);
    DEBUG_ASSERT_FORMAT(
        mem != nullptr, "value {} has no place in memory", val.id
    );
    if (mem == nullptr) return Imm::of(0);
    return Mem{mem->base_ptr, mem->offset, (uint32_t)denoted_size(val)};
}

rval LoweringFunction::address_value(const AnyPlace &addr) {
    if (const auto *reg = std::get_if<Reg>(&addr)) return *reg;
    if (const auto *imm = std::get_if<Imm>(&addr)) return *imm;

    const Mem &mem = std::get<Mem>(addr);

    // the base of the place is the address itself when the offset is zero
    if (mem.offset == 0) return mem.base_ptr;

    // `base + offset`: the address of a place is computed from the register the
    // place is relative to
    const Reg reg = new_reg();
    emit(lops::Add{reg, mem.base_ptr, Imm::of(mem.offset)});
    return reg;
}

place_t LoweringFunction::dest_of(hir::Value val) {
    // the object an indirect reference denotes is written through its pointer
    if (!val.is_direct) return place_t{place_of(val)};

    const Place palce = get_place(val);
    if (const auto *reg = std::get_if<Reg>(&palce.op)) return place_t{*reg};

    const auto *mem = std::get_if<Mem>(&palce.op);
    DEBUG_ASSERT_FORMAT(mem != nullptr, "value {} has no place", val.id);
    if (mem == nullptr) return place_t{new_reg()};
    return place_t{
        Mem{mem->base_ptr, mem->offset, (uint32_t)denoted_size(val)}
    };
}

void LoweringFunction::store_into(hir::Value dst, const rval &val) {
    const place_t target = dest_of(dst);

    if (const auto *reg = std::get_if<Reg>(&target)) {
        // a value is never copied into the register that already holds it
        if (const auto *src = std::get_if<Reg>(&val);
            src != nullptr && src->id == reg->id) {
            return;
        }
        emit(lops::Assign{*reg, val});
        return;
    }

    emit_store(std::get<Mem>(target), val);
}

void LoweringFunction::store_address(hir::Value dst, const AnyPlace &addr) {
    // an object that has a place of its own receives the address
    if (unit.table.has(dst)) {
        store_into(dst, address_value(addr));
        return;
    }

    // a temporary that has none needs no storage at all: the value *is* the
    // address, so the place it names is remembered instead of being computed
    if (const auto *mem = std::get_if<Mem>(&addr)) {
        insert_value(
            dst,
            Mem{mem->base_ptr, mem->offset, pointed_size(denoted_type(dst))},
            /*is_address=*/true
        );
        return;
    }
    insert_value(dst, addr);
}

AnyPlace LoweringFunction::offset_value(const AnyPlace &base, int64_t delta) {
    // an address that is known statically absorbs the offset
    if (const auto *mem = std::get_if<Mem>(&base))
        return Mem{mem->base_ptr, mem->offset + (int32_t)delta, mem->size};

    if (const auto *imm = std::get_if<Imm>(&base)) {
        if (const auto *value = std::get_if<int64_t>(&imm->value))
            return Imm::of(*value + delta);
        // the address of a function does not take part in arithmetic
        return base;
    }

    return Mem{std::get<Reg>(base), (int32_t)delta, 0};
}

void LoweringFunction::copy_object(
    const Mem &dst, const Mem &src, uint32_t size
) {
    // one register carries every part of the object: no instruction may read
    // it between the two that move a part
    const Reg part = new_reg();

    uint32_t done = 0;
    while (done < size) {
        const auto width = chunk_size(size - done);
        const Mem from{src.base_ptr, src.offset + (int32_t)done, width};
        const Mem to{dst.base_ptr, dst.offset + (int32_t)done, width};
        emit(lops::Load{part, from});
        emit(lops::Store{to, part});
        done += width;
    }
}

AnyPlace LoweringFunction::argument_of(hir::Value val) {
    if (is_aggregate(denoted_type(val))) return place_of(val);
    return as_operand(value_of(val));
}

uint32_t LoweringFunction::pointed_size(const object_type &type) const {
    const object_type pointee = type.pointee_type(unit.types);

    // a function has no size, so the address of one carries none
    if (pointee.is_function(unit.types)) return 0;

    return (uint32_t)size_of(pointee);
}

std::optional<uint64_t> LoweringFunction::constant_of(hir::Value val) const {
    if (val.kind == hir::Value::Kind::constant) {
        const hir::Constant &konst = unit.hir.get<hir::Constant>(val);
        if (const auto *value = std::get_if<uint64_t>(&konst.value))
            return *value;
        return std::nullopt;
    }

    // a value that holds a constant is the constant itself
    if (const auto palce = unit.table.find(val)) {
        if (const auto *imm = std::get_if<Imm>(&palce->op)) {
            if (const auto *value = std::get_if<int64_t>(&imm->value))
                return (uint64_t)*value;
        }
    }
    return std::nullopt;
}

Reg LoweringFunction::load_object(const Mem &src) {
    DEBUG_ASSERT_FORMAT(
        src.size != 0 && src.size <= lir::word_size,
        "load of {} bytes",
        src.size
    );
    const Reg reg = new_reg();
    emit(lops::Load{reg, src});
    return reg;
}

void LoweringFunction::emit_store(const Mem &dst, const rval &src) {
    DEBUG_ASSERT_FORMAT(
        dst.size != 0 && dst.size <= lir::word_size,
        "store of {} bytes",
        dst.size
    );
    emit(lops::Store{dst, copy_reg(src)});
}

Reg LoweringFunction::copy_reg(const rval &val) {
    if (const auto *reg = std::get_if<Reg>(&val)) return *reg;

    const Reg reg = new_reg();
    emit(lops::Assign{reg, std::get<Imm>(val)});
    return reg;
}

void LoweringUnit::collect_strings() {
    for (const hir::FunctionData &data : hir.functions) {
        for (const hir::Operation &op : data.ops) {
            const auto *konst_op = std::get_if<hops::Const>(&op.op);
            if (konst_op == nullptr) continue;

            const auto &konst = hir.get<hir::Constant>(konst_op->value);
            const auto *str = std::get_if<std::string>(&konst.value);
            if (str == nullptr) continue;

            // the value of a string literal is the address of its first byte
            table.insert_value(
                konst_op->value,
                Mem{Reg::data(), add_string(*str), (uint32_t)(str->size() + 1)},
                /*is_address=*/true
            );
        }
    }
}

// TODO: the right side of a global initializer is not lowered yet, so every
// global object is zero-initialized for now.
void LoweringUnit::emit_globals() {
    std::vector<hir::Value> objects;
    for (const auto &[name, val] : hir.globals) {
        (void)name;
        if (val.kind == hir::Value::Kind::object) objects.push_back(val);
    }
    // std::ranges::sort(objects, {}, [](hir::Value val) { return val.id; });

    size_t size_used = 0;
    for (hir::Value obj : objects) {
        const size_t size = size_of(value_type(obj));
        size_used = align_up(size_used, section_align(size));

        const unsigned offset = size_used;
        size_used += size;

        out.add_global(
            {.size = (unsigned)size,
             .offset = offset,
             .initializer = std::monostate{}}
        );
        table.insert_value(
            obj,
            Mem{.base_ptr = Reg::bss(),
                .offset = (int32_t)offset,
                .size = (uint32_t)size}
        );
    }
}

void LoweringUnit::declare_functions() {
    for (const hir::FunctionData &data : hir.functions) {
        lir::Function func;
        func.name = data.name;
        func.ret_size =
            data.return_type.is_void(types) ? 0 : size_of(data.return_type);

        fn_ids.emplace(data.id, out.add_function(std::move(func)));
    }

    // the value of a function is the address of its code
    for (unsigned id = 0; id < hir.content.size(); ++id) {
        if (!std::holds_alternative<hir::Function>(hir.content[id])) continue;

        const hir::Function &func = std::get<hir::Function>(hir.content[id]);
        table.insert_value(
            hir::Value::fn(id), Imm::of_function(fn_ids.at(func.function_id))
        );
    }
}

void LoweringUnit::build() {
    collect_strings();
    emit_globals();
    declare_functions();

    for (const hir::FunctionData &data : hir.functions) {
        lir::Function &func = out.get_function(fn_ids.at(data.id));
        LoweringFunction fn(*this, func);
        fn.allocate_objects(data);
        fn.lower_instructions(data);
    }
}

int32_t LoweringUnit::add_string(std::string_view value) {
    const auto it = strings.find(value);
    if (it != strings.end()) return it->second;

    const int32_t offset = data_size;
    const unsigned size = value.size() + 1; // with the null terminator

    out.add_global(
        {.size = size,
         .offset = (unsigned)offset,
         .initializer = std::string(value)}
    );
    data_size += size;
    strings.emplace(std::string(value), offset);

    return offset;
}

// Objects whose address is taken somewhere in the body are kept in memory for
// the whole life of the function. An indirect reference denotes the object of
// another value, so its address is not a place of its own.
std::unordered_set<unsigned>
collect_address_taken(const hir::FunctionData &data) {
    std::unordered_set<unsigned> result;
    for (const hir::Operation &op : data.ops) {
        const auto *addr = std::get_if<hops::AddrOf>(&op.op);
        if (addr != nullptr && addr->src.kind == hir::Value::Kind::object
            && addr->src.is_direct) {
            result.insert(addr->src.id);
        }
    }
    return result;
}

void LoweringFunction::allocate_objects(const hir::FunctionData &data) {
    const std::unordered_set<unsigned> address_taken =
        collect_address_taken(data);

    size_t size_used = 0;

    auto place = [&](hir::Value obj) {
        if (!obj.is_direct) return;

        const object_type &type = value_type(obj);
        if (!is_aggregate(type) && !address_taken.contains(obj.id)) return;

        const size_t size = size_of(type);
        size_used = align_up(size_used, type.align_of(unit.types));
        size_used += size;
        insert_value(
            obj,
            Mem{.base_ptr = Reg::bp(),
                .offset = -(int32_t)size_used,
                .size = (uint32_t)size}
        );
    };

    for (hir::Value param : data.params) place(param);
    for (hir::Value local : data.locals) place(local);

    out.locals_size = (unsigned)align_up(size_used, 16);

    // the body receives its parameters from the frame the backend builds
    for (hir::Value param : data.params) {
        out.params.push_back(
            {.value = dest_of(param),
             .size = (uint32_t)size_of(value_type(param))}
        );
    }
}

template <typename LirOp, typename HirOp>
void lower_binop(LoweringFunction &fn, const HirOp &op) {
    // an operand that lives in memory is read into a register beforehand
    const rval lhs = fn.value_of(op.lhs);
    const rval rhs = fn.value_of(op.rhs);

    const Reg dst = fn.new_reg();
    fn.emit(LirOp{dst, fn.copy_reg(lhs), rhs});
    fn.store_into(op.dst, dst);
}

template <typename LirOp, typename HirOp>
void lower_unop(LoweringFunction &fn, const HirOp &op) {
    const Reg dst = fn.new_reg();
    fn.emit(LirOp{dst, fn.copy_reg(fn.value_of(op.src))});
    fn.store_into(op.dst, dst);
}

template <lops::Cmp::Pred Pred, typename HirOp>
void lower_cmp(LoweringFunction &fn, const HirOp &op) {
    const rval lhs = fn.value_of(op.lhs);
    const rval rhs = fn.value_of(op.rhs);

    const Reg dst = fn.new_reg();
    fn.emit(lops::Cmp{Pred, dst, fn.copy_reg(lhs), rhs});
    fn.store_into(op.dst, dst);
}

template <typename HirOp> void lower(LoweringFunction &fn, const HirOp &op);

#define LOWERAGE(hir_op) \
    template <>          \
    void lower<hops::hir_op>(LoweringFunction & fn, const hops::hir_op &op)

LOWERAGE(Assign) {
    // both sides of an assignment refer to objects of the same type
    const auto size = (uint32_t)fn.denoted_size(op.dst);

    // an object that does not fit into a register is moved as a whole
    if (size > lir::word_size) {
        fn.copy_object(fn.place_of(op.dst), fn.place_of(op.obj), size);
        return;
    }

    fn.store_into(op.dst, fn.value_of(op.obj));
}

LOWERAGE(Const) {
    const rval value = fn.value_of(op.value);
    if (const auto *imm = std::get_if<Imm>(&value);
        imm != nullptr && !fn.unit.table.has(op.dst)) {
        fn.insert_value(op.dst, *imm);
        return;
    }

    fn.store_into(op.dst, value);
}

LOWERAGE(AddrOf) {
    // the address of an object, of a function or of a string literal; an object
    // that is already known by its address needs no instruction at all
    fn.store_address(op.dst, fn.address_of(op.src));
}

LOWERAGE(ElemPtr) {
    const object_type elem_type =
        fn.denoted_type(op.dst).pointee_type(fn.unit.types);
    const size_t scale = fn.size_of(elem_type);

    // the value of an array is the address of its first element
    const AnyPlace base = fn.denoted_type(op.arr).is_array(fn.unit.types)
                            ? fn.address_of(op.arr)
                            : fn.pointer_of(op.arr);

    // an index that is known statically is folded into the address
    if (const auto idx = fn.constant_of(op.idx)) {
        fn.store_address(
            op.dst, fn.offset_value(base, (int64_t)(*idx * scale))
        );
        return;
    }

    // `base + index * scale`, with the index scaled by the size of an element
    Reg index = fn.copy_reg(fn.value_of(op.idx));
    if (scale != 1) {
        const Reg scaled = fn.new_reg();
        if (std::has_single_bit(scale)) {
            fn.emit(
                lops::Shl{
                    scaled, index, Imm::of((int64_t)std::countr_zero(scale))
                }
            );
        } else {
            fn.emit(lops::Mul{scaled, index, Imm::of((int64_t)scale)});
        }
        index = scaled;
    }

    const Reg address = fn.new_reg();
    fn.emit(lops::Add{address, fn.copy_reg(fn.address_value(base)), index});
    fn.store_address(op.dst, address);
}

LOWERAGE(FieldPtr) {
    const object_type struct_type =
        fn.denoted_type(op.obj).pointee_type(fn.unit.types);
    DEBUG_ASSERT(struct_type.is_struct(fn.unit.types));

    // the index of a field does not change at run time, so the offset of the
    // field is folded into the address of the struct
    const auto index = fn.constant_of(op.idx);
    DEBUG_ASSERT(index.has_value());
    const size_t delta =
        struct_type.field_offset(fn.unit.types, index.value_or(0));

    fn.store_address(
        op.dst, fn.offset_value(fn.pointer_of(op.obj), (int64_t)delta)
    );
}

LOWERAGE(Cast) {
    const object_type dst_type = fn.denoted_type(op.dst);
    const object_type src_type = fn.denoted_type(op.obj);

    // an array of the same total size is reinterpreted, so the bytes of the
    // source are copied into the destination
    if (fn.is_aggregate(dst_type)) {
        const auto size = (uint32_t)fn.size_of(dst_type);
        DEBUG_ASSERT(size == fn.size_of(src_type));
        fn.copy_object(fn.place_of(op.dst), fn.place_of(op.obj), size);
        return;
    }

    // an array decays to a pointer to its first element
    if (fn.is_aggregate(src_type)) {
        fn.store_into(op.dst, fn.address_value(fn.address_of(op.obj)));
        return;
    }

    fn.store_into(op.dst, fn.value_of(op.obj));
}

LOWERAGE(Call) {
    const object_type callee_type = fn.denoted_type(op.fn);
    const type_info &signature = fn.unit.types.get(callee_type.type_id);

    std::vector<AnyPlace> args;
    for (hir::Value arg : op.varargs) args.push_back(fn.argument_of(arg));

    // an aggregate result is written into its place by the callee itself
    std::optional<AnyPlace> result;
    if (!signature.return_type.is_void(fn.unit.types))
        result = as_operand(fn.dest_of(op.dst));

    fn.emit(lops::Call{fn.value_of(op.fn), std::move(args), result});
}

LOWERAGE(Syscall) {
    // the machine takes every value of a syscall from a register
    std::vector<Reg> args;
    for (hir::Value arg : op.varargs)
        args.push_back(fn.copy_reg(fn.value_of(arg)));

    const place_t target = fn.dest_of(op.dst);
    if (const auto *reg = std::get_if<Reg>(&target)) {
        fn.emit(lops::Syscall{*reg, std::move(args)});
        return;
    }

    // the result of a syscall is a value, so it goes through a register when
    // the object it belongs to lives in memory
    const Reg result = fn.new_reg();
    fn.emit(lops::Syscall{result, std::move(args)});
    fn.store_into(op.dst, result);
}

LOWERAGE(Return) {
    if (op.varargs.empty()) {
        fn.emit(lops::Ret{std::nullopt});
        return;
    }

    // the returned value is either a scalar, an address or an aggregate the
    // caller reads out of memory
    fn.emit(lops::Ret{fn.argument_of(op.varargs[0])});
}

LOWERAGE(Branch) {
    // the branch falls through when the condition is false
    fn.emit(lops::Branch{fn.value_of(op.cond), op.true_label.id});
    fn.emit(lops::Jmp{op.false_label.id});
}

LOWERAGE(Label) { fn.emit(lops::Label{op.label.id}); }
LOWERAGE(Jump) { fn.emit(lops::Jmp{op.label.id}); }


LOWERAGE(Add) { lower_binop<lops::Add>(fn, op); }
LOWERAGE(Sub) { lower_binop<lops::Add>(fn, op); }
LOWERAGE(Mul) { lower_binop<lops::Mul>(fn, op); }
LOWERAGE(Div) { lower_binop<lops::Div>(fn, op); }
LOWERAGE(Mod) { lower_binop<lops::Mod>(fn, op); }
LOWERAGE(And) { lower_binop<lops::And>(fn, op); }
LOWERAGE(Or ) { lower_binop<lops::Or >(fn, op); }
LOWERAGE(Xor) { lower_binop<lops::Xor>(fn, op); }
LOWERAGE(Shl) { lower_binop<lops::Shl>(fn, op); }
LOWERAGE(Shr) { lower_binop<lops::Shr>(fn, op); }

LOWERAGE(Neg) { lower_unop<lops::Neg>(fn, op); }
LOWERAGE(Not) { lower_unop<lops::Not>(fn, op); }
LOWERAGE(Inv) { lower_unop<lops::Inv>(fn, op); }

LOWERAGE(Eq) { lower_cmp<lops::Cmp::Pred::eq>(fn, op); }
LOWERAGE(Ne) { lower_cmp<lops::Cmp::Pred::ne>(fn, op); }
LOWERAGE(Lt) { lower_cmp<lops::Cmp::Pred::lt>(fn, op); }
LOWERAGE(Le) { lower_cmp<lops::Cmp::Pred::le>(fn, op); }
LOWERAGE(Gt) { lower_cmp<lops::Cmp::Pred::gt>(fn, op); }
LOWERAGE(Ge) { lower_cmp<lops::Cmp::Pred::ge>(fn, op); }

void LoweringFunction::lower_instructions(const hir::FunctionData &data) {
    for (const hir::Operation &op : data.ops) {
        std::visit([this](const auto &o) { lower(*this, o); }, op.op);
    }
}

} // namespace

std::unique_ptr<lir::TranslationUnit>
make_lir(const hir::TranslationUnit &unit) {
    if (unit.type_table == nullptr) return nullptr;

    auto result = std::make_unique<lir::TranslationUnit>();
    LoweringUnit ctx(*result, unit);
    ctx.build();

    return result;
}

} // namespace contract
