#include "backend/vm64_16.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <initializer_list>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#include "contract/lir/lir.hpp"
#include "contract/lir/operations.hpp"
#include "tools/macro_template.hpp"

namespace backend {

namespace {

namespace lops = contract::lir::ops;

using contract::lir::AnyPlace;
using contract::lir::Function;
using contract::lir::Imm;
using contract::lir::Instruction;
using contract::lir::Mem;
using contract::lir::Reg;
using contract::lir::rval;
using contract::lir::TranslationUnit;

// `id`s below this one are reserved by the lir for the special registers.
constexpr unsigned FIRST_VREG = Reg::VIRTUAL0;

// Symbols the generated file defines for the two data sections.
constexpr std::string_view DATA_SYMBOL = "vm_data";
constexpr std::string_view BSS_SYMBOL = "vm_bss";

// Base of the text section, declared by the header of the virtual machine.
constexpr std::string_view TEXT_SYMBOL = "__vm_text_start";

// Registers with a fixed meaning.
constexpr std::string_view R_ZERO = "zero";
constexpr std::string_view R_SP = "sp";
constexpr std::string_view R_BP = "bp";
constexpr std::string_view R_RA = "ra";
constexpr std::string_view R_RET = "a5";

// Scratch registers. Only `R_TMP` is callee-saved, so it is saved in the
// prologue of every function; the other two are caller-saved and a call may
// clobber them.
constexpr std::string_view R_SC0 = "r11";
constexpr std::string_view R_SC1 = "r12";
constexpr std::string_view R_TMP = "r13";
constexpr std::string_view R_BP_COPY = "r9";

// Registers of the first six arguments, in declaration order.
constexpr std::array<std::string_view, 6> ARG_REGS = {
    "a1", "a2", "a3", "a4", "r9", "r10"
};

// Size of the register save area at the bottom of every frame, see
// `lib/vm/examples/fibonaci.cpp`. Outgoing stack arguments are located right
// above it, i.e. the i-th of them (counting from the seventh argument) lives at
// [bp + SAVED_REGS_SIZE + 8 * i].
constexpr int32_t SAVED_REGS_SIZE = 32;

// Largest value that fits into a register.
constexpr uint32_t WORD_SIZE = contract::lir::word_size;

uint64_t align_up(uint64_t value, uint64_t align) noexcept {
    return (value + align - 1) / align * align;
}

// Alignment of an object inside a data section
uint8_t section_align(uint8_t size) noexcept {
    if (size >= 8) return 8;
    if (size >= 4) return 4;
    if (size >= 2) return 2;
    return 1;
}

std::string symbol_name(std::string_view name) {
    std::string result;
    result.reserve(name.size() + 1);
    for (char symbol : name) {
        const bool is_id = (symbol >= 'a' && symbol <= 'z')
                        || (symbol >= 'A' && symbol <= 'Z')
                        || (symbol >= '0' && symbol <= '9') || symbol == '_';
        result += is_id ? symbol : '_';
    }
    if (result.empty() || (result.front() >= '0' && result.front() <= '9'))
        result.insert(result.begin(), '_');
    return result;
}

// Argument of `LABEL`: `LABEL(x)` declares the array `_l_##x`. Functions are
// prefixed so that the entry point, which `LABEL(main)` declares, does not
// collide with the body of the source-level `main`.
std::string function_symbol(std::string_view name) {
    return "fn_" + symbol_name(name);
}

// Identifier of the array of instructions of a function.
std::string function_label(std::string_view name) {
    return "_l_" + function_symbol(name);
}

template <typename T> constexpr bool is_binop() {
    return std::is_same_v<T, lops::Add> || std::is_same_v<T, lops::Sub>
        || std::is_same_v<T, lops::Mul> || std::is_same_v<T, lops::Div>
        || std::is_same_v<T, lops::Mod> || std::is_same_v<T, lops::And>
        || std::is_same_v<T, lops::Or> || std::is_same_v<T, lops::Xor>
        || std::is_same_v<T, lops::Shl> || std::is_same_v<T, lops::Shr>;
}

template <typename T> constexpr bool is_unop() {
    return std::is_same_v<T, lops::Neg> || std::is_same_v<T, lops::Not>
        || std::is_same_v<T, lops::Inv>;
}

// Whether a register names the base of a section rather than holds a value.
constexpr bool is_section_base(const Reg &reg) noexcept {
    return reg.id == Reg::DATA || reg.id == Reg::BSS || reg.id == Reg::TEXT;
}

// Calls `fn` with every register an operand refers to. An operand is a variant
// of the places a value of the given kind may live in.
template <typename Place, typename F>
void visit_operand(const Place &val, F &&fn) {
    std::visit(
        [&fn](const auto &v) {
            using T = std::decay_t<decltype(v)>;
            if constexpr (std::is_same_v<T, Reg>) fn(v);
            else if constexpr (std::is_same_v<T, Mem>) fn(v.base_ptr);
        },
        val
    );
}

// Calls `fn` with every register referenced by an instruction.
template <typename F> void for_each_reg(const Instruction &instr, F &&fn) {
    std::visit(
        [&fn](const auto &o) {
            using T = std::decay_t<decltype(o)>;
            if constexpr (is_binop<T>()) {
                fn(o.dst);
                fn(o.lhs);
                visit_operand(o.rhs, fn);
            } else if constexpr (is_unop<T>()) {
                fn(o.dst);
                fn(o.src);
            } else if constexpr (std::is_same_v<T, lops::Cmp>) {
                fn(o.dst);
                fn(o.lhs);
                visit_operand(o.rhs, fn);
            } else if constexpr (std::is_same_v<T, lops::Assign>) {
                fn(o.dst);
                visit_operand(o.src, fn);
            } else if constexpr (std::is_same_v<T, lops::Load>) {
                fn(o.dst);
                fn(o.src.base_ptr);
            } else if constexpr (std::is_same_v<T, lops::Store>) {
                fn(o.dst.base_ptr);
                fn(o.src);
            } else if constexpr (std::is_same_v<T, lops::Branch>) {
                visit_operand(o.cond, fn);
            } else if constexpr (std::is_same_v<T, lops::Call>) {
                visit_operand(o.callee, fn);
                for (const AnyPlace &arg : o.args) visit_operand(arg, fn);
                if (o.result) visit_operand(*o.result, fn);
            } else if constexpr (std::is_same_v<T, lops::Ret>) {
                if (o.value) visit_operand(*o.value, fn);
            } else if constexpr (std::is_same_v<T, lops::Syscall>) {
                for (const Reg &arg : o.args) fn(arg);
                fn(o.dst);
            }
        },
        instr.val
    );
}

// ---------------------------------------------------------------------------
// one entry of the instruction stream of a function
// ---------------------------------------------------------------------------

struct entry {
    // An entry with `is_label` set only marks a position in the stream.
    bool is_label = false;
    std::string name;
    std::vector<std::string> args;
    // Index of the operand that refers to a label: it is replaced with the
    // distance, in bytes, from the jumping instruction to that label.
    int label_arg = -1;
    std::string note;
};

// One register-sized part of a call argument. An aggregate is passed by value,
// so it is split into the parts the callee expects.
struct call_part {
    const AnyPlace *val = nullptr;
    uint32_t offset = 0;
    uint32_t size = WORD_SIZE;
    // The part is not a value but the address of the object the callee builds
    // its result in.
    bool is_return_addr = false;
};

// ---------------------------------------------------------------------------
// function emitter
// ---------------------------------------------------------------------------

class function_emitter {
  public:
    function_emitter(
        const TranslationUnit &unit,
        const Function &fn,
        const detail::function_state &state
    ) noexcept : unit(unit), fn(fn), state(state) {}

    // Fills the instruction stream of the function.
    void generate() {
        prologue();
        for (const Instruction &instr : fn.ops) {
            note = instr.repr();
            lower(instr);
        }
        if (fn.ops.empty() || !fn.ops.back().is<lops::Ret>())
            epilogue(std::nullopt);
    }

    const std::string &symbol() const noexcept { return state.fn_symbol; }

    void write(std::ostream &out) const {
        std::unordered_map<std::string, long> labels;
        long position = 0;
        for (const entry &item : stream) {
            if (item.is_label) labels.emplace(item.name, position);
            else ++position;
        }

        position = 0;
        out << "\nLABEL(" << state.fn_symbol << ")\n";
        for (const entry &item : stream) {
            if (item.is_label) {
                // A function is one array of instructions, so a label inside
                // it is only a comment: a jump names the byte distance to the
                // target, which `labels` holds. Splitting a function between
                // arrays is not an option, because the compiler is free to
                // order the arrays of a section as it likes.
                out << "    // label " << item.name << "\n";
                continue;
            }
            if (!item.note.empty()) out << "    // " << item.note << "\n";
            out << "    ins(" << item.name;
            for (size_t i = 0; i < item.args.size(); ++i) {
                out << ", ";
                if ((int)i == item.label_arg) {
                    const long target = labels.at(item.args[i]);
                    out << (target - position) * 8;
                } else {
                    out << item.args[i];
                }
            }
            out << ")\n";
            ++position;
        }
    }

  private:
    // --- instruction stream ---

    void op(std::string mnem, std::initializer_list<std::string_view> args) {
        entry item;
        item.name = std::move(mnem);
        for (std::string_view arg : args) item.args.emplace_back(arg);
        if (!note.empty()) item.note = std::exchange(note, "");
        stream.push_back(std::move(item));
    }

    // `mnem` takes `first` and a reference to `label` as its operands.
    void jump(std::string mnem, std::string_view first, std::string target) {
        entry item;
        item.name = std::move(mnem);
        item.args = {std::string(first), std::move(target)};
        item.label_arg = 1;
        if (!note.empty()) item.note = std::exchange(note, "");
        stream.push_back(std::move(item));
    }

    void label_at(std::string name) {
        entry item;
        item.is_label = true;
        item.name = std::move(name);
        stream.push_back(std::move(item));
        note.clear();
    }

    std::string label_name(unsigned id) const {
        return std::format("{}L{}", state.prefix, id);
    }

    // --- registers and frame slots ---

    int32_t slot_of(Reg reg) const {
        DEBUG_ASSERT(reg.id >= FIRST_VREG);
        return state.layout.slots[reg.id - FIRST_VREG];
    }

    // Offset of the `id`-th argument the calling convention does not pass in
    // a register.
    static int32_t arg_offset(unsigned id) noexcept {
        return SAVED_REGS_SIZE + (int32_t)(8 * (id - ARG_REGS.size()));
    }

    // Loads the value of a register into `dst`.
    void load_reg(Reg reg, std::string_view dst) {
        if (reg.id >= FIRST_VREG) {
            op("ld", {dst, R_BP, std::to_string(slot_of(reg))});
            return;
        }
        switch (reg.id) {
        case Reg::SP: op("mv", {dst, R_SP}); return;
        case Reg::BP: op("mv", {dst, R_BP}); return;
        case Reg::DATA: emit_symbol(dst, DATA_SYMBOL, 0); return;
        case Reg::BSS: emit_symbol(dst, BSS_SYMBOL, 0); return;
        case Reg::TEXT: emit_symbol(dst, TEXT_SYMBOL, 0); return;
        default: DEBUG_ASSERT_FORMAT(false, "no register with id {}", reg.id);
        }
    }

    // Stores `src` into a register. Only the registers of the lir and the two
    // stack pointers are writable: the bases of the sections are constants.
    void store_reg(Reg reg, std::string_view src) {
        if (reg.id >= FIRST_VREG) {
            op("sd", {R_BP, src, std::to_string(slot_of(reg))});
            return;
        }
        switch (reg.id) {
        case Reg::SP: op("mv", {R_SP, src}); return;
        case Reg::BP: op("mv", {R_BP, src}); return;
        default: DEBUG_ASSERT_FORMAT(false, "register {} is read-only", reg.id);
        }
    }

    // Loads the `id`-th argument into `dst`.
    void load_arg(unsigned id, std::string_view dst) {
        if (id < ARG_REGS.size()) {
            op("mv", {dst, ARG_REGS[id]});
            return;
        }
        op("ld", {dst, R_BP, std::to_string(arg_offset(id))});
    }

    void emit_literal(std::string_view dst, int64_t value) {
        if (value == 0) {
            op("mv", {dst, R_ZERO});
            return;
        }
        if (value >= INT32_MIN && value <= INT32_MAX) {
            op("mvi", {dst, std::to_string(value)});
            return;
        }
        if (value >= 0 && value <= UINT32_MAX) {
            op("mviu", {dst, std::to_string((uint64_t)value)});
            return;
        }
        const uint64_t bits = (uint64_t)value;
        op("lui", {dst, std::format("0x{:x}u", bits >> 32)});
        op("ori", {dst, dst, std::format("0x{:x}u", bits & 0xffffffff)});
    }

    // A literal and the address of a function are both constants: the lir
    // computes with them, and the backend resolves the address of a function
    // into the address of its code.
    void emit_imm(std::string_view dst, const Imm &value) {
        std::visit(
            [this, dst](const auto &v) {
                using T = std::decay_t<decltype(v)>;
                if constexpr (std::is_same_v<T, int64_t>) {
                    emit_literal(dst, v);
                } else {
                    DEBUG_ASSERT(v.id < unit.functions.size());
                    emit_symbol(
                        dst, function_label(unit.functions[v.id].name), 0
                    );
                }
            },
            value.value
        );
    }

    // Materializes the address of a symbol plus an offset.
    void
    emit_symbol(std::string_view dst, std::string_view symbol, int32_t offset) {
        op("lui", {dst, std::format("(uimm32)((uint64_t){} >> 32)", symbol)});
        op("ori", {dst, dst, std::format("(uimm32)(uint64_t){}", symbol)});
        if (offset != 0) op("addi", {dst, dst, std::to_string(offset)});
    }

    // Loads the absolute address of a memory location into `dst`.
    void address_to(std::string_view dst, const Mem &mem) {
        const Reg base = mem.base_ptr;
        if (base.id >= FIRST_VREG) {
            op("ld", {dst, R_BP, std::to_string(slot_of(base))});
            if (mem.offset != 0)
                op("addi", {dst, dst, std::to_string(mem.offset)});
            return;
        }
        switch (base.id) {
        case Reg::SP: op("mv", {dst, R_SP}); break;
        case Reg::BP: op("mv", {dst, R_BP}); break;
        case Reg::DATA: emit_symbol(dst, DATA_SYMBOL, mem.offset); return;
        case Reg::BSS: emit_symbol(dst, BSS_SYMBOL, mem.offset); return;
        case Reg::TEXT: {
            DEBUG_ASSERT(mem.offset >= 0);
            DEBUG_ASSERT((size_t)mem.offset < unit.functions.size());
            emit_symbol(
                dst, function_label(unit.functions[mem.offset].name), 0
            );
            return;
        }
        default:
            DEBUG_ASSERT_FORMAT(false, "no address in register {}", base.id);
        }
        if (mem.offset != 0) op("addi", {dst, dst, std::to_string(mem.offset)});
    }

    // --- loading and storing values ---

    // Number of bytes of a block that a single instruction moves.
    static uint8_t chunk_size(uint32_t remaining) noexcept {
        if (remaining >= 8) return 8;
        if (remaining >= 4) return 4;
        if (remaining >= 2) return 2;
        return 1;
    }

    // Loads `size` bytes from [base + offset] into `dst`. Sizes of one, two,
    // four and eight bytes have a dedicated instruction; any other size (a part
    // of an aggregate passed by value, for instance) is assembled byte by byte,
    // least significant byte first.
    void emit_load(
        std::string_view dst,
        std::string_view base,
        int32_t offset,
        uint8_t size
    ) {
        const std::string addr = std::to_string(offset);
        switch (size) {
        case 8: op("ld", {dst, base, addr}); return;
        case 4: op("lw", {dst, base, addr}); return;
        case 2: op("lh", {dst, base, addr}); return;
        case 1: op("lb", {dst, base, addr}); return;
        default: break;
        }

        DEBUG_ASSERT(size > 0 && size < 8);
        op("mv", {dst, R_ZERO});
        for (int i = size - 1; i >= 0; --i) {
            if (i + 1 != size) op("slli", {dst, dst, "8"});
            op("lbu", {R_TMP, base, std::to_string(offset + i)});
            op("or", {dst, dst, R_TMP});
        }
    }

    // Stores `size` bytes of `src` at [base + offset].
    void emit_store(
        std::string_view base,
        int32_t offset,
        std::string_view src,
        uint8_t size
    ) {
        const std::string addr = std::to_string(offset);
        switch (size) {
        case 8: op("sd", {base, src, addr}); return;
        case 4: op("sw", {base, src, addr}); return;
        case 2: op("sh", {base, src, addr}); return;
        case 1: op("sb", {base, src, addr}); return;
        default: break;
        }

        DEBUG_ASSERT(size > 0 && size < 8);
        op("mv", {R_TMP, src});
        for (int i = 0; i < size; ++i) {
            op("sb", {base, R_TMP, std::to_string(offset + i)});
            if (i + 1 != size) op("srli", {R_TMP, R_TMP, "8"});
        }
    }

    // Loads `size` bytes of the memory location `mem`, shifted by `delta`, into
    // `dst`, which must not be `R_SC1`: the scratch register holds the address
    // of a location that is not addressed by the frame or by a section.
    void load_mem(
        const Mem &mem, int32_t delta, std::string_view dst, uint8_t size
    ) {
        const Reg base = mem.base_ptr;
        const int32_t offset = mem.offset + delta;

        if (base.id >= FIRST_VREG) {
            op("ld", {R_SC1, R_BP, std::to_string(slot_of(base))});
            emit_load(dst, R_SC1, offset, size);
            return;
        }
        if (base.id == Reg::BP || base.id == Reg::SP) {
            emit_load(dst, base.id == Reg::BP ? R_BP : R_SP, offset, size);
            return;
        }
        address_to(R_SC1, mem);
        emit_load(dst, R_SC1, delta, size);
    }

    // Stores `src` at `mem`, shifted by `delta`.
    void store_mem(
        const Mem &mem, int32_t delta, std::string_view src, uint8_t size
    ) {
        const Reg base = mem.base_ptr;
        const int32_t offset = mem.offset + delta;

        if (base.id >= FIRST_VREG) {
            op("ld", {R_SC1, R_BP, std::to_string(slot_of(base))});
            emit_store(R_SC1, offset, src, size);
            return;
        }
        if (base.id == Reg::BP || base.id == Reg::SP) {
            emit_store(base.id == Reg::BP ? R_BP : R_SP, offset, src, size);
            return;
        }
        address_to(R_SC1, mem);
        emit_store(R_SC1, delta, src, size);
    }

    // Loads the value of an operand into `dst`.
    void load_operand(const AnyPlace &val, std::string_view dst) {
        std::visit(
            [this, dst](const auto &value) {
                using T = std::decay_t<decltype(value)>;
                if constexpr (std::is_same_v<T, Reg>) {
                    load_reg(value, dst);
                } else if constexpr (std::is_same_v<T, Imm>) {
                    emit_imm(dst, value);
                } else {
                    // an object is moved by the instructions of a call and of a
                    // return, not as a single value
                    DEBUG_ASSERT(false);
                }
            },
            val
        );
    }

    // Loads a value into `dst`.
    void load_rval(const rval &val, std::string_view dst) {
        std::visit(
            [this, dst](const auto &value) {
                using T = std::decay_t<decltype(value)>;
                if constexpr (std::is_same_v<T, Reg>) load_reg(value, dst);
                else emit_imm(dst, value);
            },
            val
        );
    }

    // Stores the value held by `src` into a destination.
    void store_place(const AnyPlace &dst, std::string_view src) {
        std::visit(
            [this, src](const auto &value) {
                using T = std::decay_t<decltype(value)>;
                if constexpr (std::is_same_v<T, Reg>) {
                    store_reg(value, src);
                } else if constexpr (std::is_same_v<T, Mem>) {
                    DEBUG_ASSERT(value.size != 0 && value.size <= WORD_SIZE);
                    store_mem(value, 0, src, (uint8_t)value.size);
                } else {
                    // a literal is not a place
                    DEBUG_ASSERT(false);
                }
            },
            dst
        );
    }

    // Copies the object `src` into the memory at the address held by
    // `dst_addr`.
    void copy_block(std::string_view dst_addr, const Mem &src, uint32_t size) {
        address_to(R_SC0, src);
        uint32_t done = 0;
        while (done < size) {
            const uint8_t width = chunk_size(size - done);
            emit_load(R_TMP, R_SC0, (int32_t)done, width);
            emit_store(dst_addr, (int32_t)done, R_TMP, width);
            done += width;
        }
    }

    // --- prologue and epilogue ---

    // Receives the parameters of the function. The body of a function contains
    // no instruction that passes a parameter, so the mapping from the calling
    // convention onto the locations the lir assigned happens here.
    void receive_parameters() {
        unsigned index = fn.ret_size > WORD_SIZE ? 1 : 0;

        // the address of the result is a hidden first argument
        if (index != 0) {
            op("sd",
               {R_BP, ARG_REGS[0], std::to_string(state.layout.sret_slot)});
        }

        for (const contract::lir::Param &param : fn.params) {
            if (const auto *reg = std::get_if<Reg>(&param.value)) {
                load_arg(index++, R_SC0);
                store_reg(*reg, R_SC0);
                continue;
            }
            const Mem &home = std::get<Mem>(param.value);
            for (uint32_t offset = 0; offset < param.size;
                 offset += WORD_SIZE) {
                const uint8_t width = chunk_size(param.size - offset);
                load_arg(index++, R_SC0);
                store_mem(home, (int32_t)offset, R_SC0, width);
            }
        }
    }

    void prologue() {
        op("addi", {R_SP, R_SP, std::to_string(-SAVED_REGS_SIZE)});
        op("sd", {R_SP, R_BP, "0"});
        op("sd", {R_SP, R_RA, "8"});
        op("sd", {R_SP, R_TMP, "16"});
        op("mv", {R_BP, R_SP});
        if (state.layout.frame_size != 0)
            op("addi", {R_SP, R_SP, std::to_string(-state.layout.frame_size)});

        receive_parameters();
    }

    // Hands the returned value to the caller. An aggregate is built in the
    // memory the caller allocated for it, an address the callee receives as a
    // hidden argument.
    void return_value(const AnyPlace &value) {
        if (const auto *mem = std::get_if<Mem>(&value);
            mem != nullptr && mem->size != 0) {
            if (mem->size > WORD_SIZE) {
                op("ld", {R_SC1, R_BP, std::to_string(state.layout.sret_slot)});
                copy_block(R_SC1, *mem, mem->size);
                return;
            }
            // a small aggregate travels in a register
            load_mem(*mem, 0, R_RET, (uint8_t)mem->size);
            return;
        }
        load_operand(value, R_RET);
    }

    void epilogue(const std::optional<AnyPlace> &value) {
        if (value) return_value(*value);
        op("ld", {R_TMP, R_BP, "16"});
        op("ld", {R_RA, R_BP, "8"});
        op("ld", {R_BP_COPY, R_BP, "0"});
        op("addi", {R_SP, R_BP, std::to_string(SAVED_REGS_SIZE)});
        op("mv", {R_BP, R_BP_COPY});
        op("jalr", {R_ZERO, R_RA, "0"});
    }

    // --- instructions ---

    void lower(const Instruction &instr) {
        std::visit(
            [this](const auto &o) {
                using T = std::decay_t<decltype(o)>;
                if constexpr (is_binop<T>()) {
                    lower_binop<T>(o);
                } else if constexpr (is_unop<T>()) {
                    lower_unop<T>(o);
                } else if constexpr (std::is_same_v<T, lops::Cmp>) {
                    lower_cmp(o);
                } else if constexpr (std::is_same_v<T, lops::Assign>) {
                    lower_assign(o);
                } else if constexpr (std::is_same_v<T, lops::Load>) {
                    load_mem(o.src, 0, R_SC0, (uint8_t)o.src.size);
                    store_reg(o.dst, R_SC0);
                } else if constexpr (std::is_same_v<T, lops::Store>) {
                    load_reg(o.src, R_SC0);
                    store_mem(o.dst, 0, R_SC0, (uint8_t)o.dst.size);
                } else if constexpr (std::is_same_v<T, lops::Label>) {
                    label_at(label_name(o.id));
                } else if constexpr (std::is_same_v<T, lops::Jmp>) {
                    jump("jal", R_ZERO, label_name(o.label));
                } else if constexpr (std::is_same_v<T, lops::Branch>) {
                    load_rval(o.cond, R_SC0);
                    jump("bnez", R_SC0, label_name(o.label));
                } else if constexpr (std::is_same_v<T, lops::Call>) {
                    lower_call(o);
                } else if constexpr (std::is_same_v<T, lops::Syscall>) {
                    lower_syscall(o);
                } else if constexpr (std::is_same_v<T, lops::Ret>) {
                    epilogue(o.value);
                }
            },
            instr.val
        );
    }

    void lower_assign(const lops::Assign &o) {
        // an operand is either a value or an address, so the destination of an
        // assignment is always a register
        load_rval(o.src, R_SC0);
        store_reg(o.dst, R_SC0);
    }

    template <typename T> void lower_binop(const T &o) {
        // The base of a section is not a value: it names the section itself,
        // and the only address computed from it is the address of a symbol in
        // it. So `base + offset` is emitted as the address of the symbol.
        if constexpr (std::is_same_v<T, lops::Add>) {
            if (const auto *imm = std::get_if<Imm>(&o.rhs)) {
                if (const auto *value = std::get_if<int64_t>(&imm->value);
                    value != nullptr && is_section_base(o.lhs)) {
                    address_to(R_SC0, Mem{o.lhs, (int32_t)*value});
                    store_reg(o.dst, R_SC0);
                    return;
                }
            }
        }

        load_reg(o.lhs, R_SC0);
        load_rval(o.rhs, R_SC1);

        if constexpr (std::is_same_v<T, lops::Add>)
            op("add", {R_SC0, R_SC0, R_SC1});
        else if constexpr (std::is_same_v<T, lops::Sub>)
            op("sub", {R_SC0, R_SC0, R_SC1});
        else if constexpr (std::is_same_v<T, lops::Mul>)
            op("mul", {R_SC0, R_SC0, R_SC1});
        else if constexpr (std::is_same_v<T, lops::Div>)
            op("div", {R_SC0, R_SC0, R_SC1});
        else if constexpr (std::is_same_v<T, lops::Mod>)
            op("rem", {R_SC0, R_SC0, R_SC1});
        else if constexpr (std::is_same_v<T, lops::And>)
            op("and", {R_SC0, R_SC0, R_SC1});
        else if constexpr (std::is_same_v<T, lops::Or>)
            op("or", {R_SC0, R_SC0, R_SC1});
        else if constexpr (std::is_same_v<T, lops::Xor>)
            op("xor", {R_SC0, R_SC0, R_SC1});
        else if constexpr (std::is_same_v<T, lops::Shl>)
            op("sll", {R_SC0, R_SC0, R_SC1});
        else if constexpr (std::is_same_v<T, lops::Shr>)
            op("sra", {R_SC0, R_SC0, R_SC1});

        store_reg(o.dst, R_SC0);
    }

    template <typename T> void lower_unop(const T &o) {
        load_reg(o.src, R_SC0);

        if constexpr (std::is_same_v<T, lops::Neg>) {
            op("sub", {R_SC0, R_ZERO, R_SC0});
        } else if constexpr (std::is_same_v<T, lops::Not>) {
            op("cmpeqi", {R_SC0, R_SC0, "0"});
        } else if constexpr (std::is_same_v<T, lops::Inv>) {
            op("mvi", {R_SC1, "-1"});
            op("xor", {R_SC0, R_SC0, R_SC1});
        }

        store_reg(o.dst, R_SC0);
    }

    void lower_cmp(const lops::Cmp &o) {
        load_reg(o.lhs, R_SC0);
        load_rval(o.rhs, R_SC1);

        switch (o.pred) {
        case lops::Cmp::Pred::eq: op("cmpeq", {R_SC0, R_SC0, R_SC1}); break;
        case lops::Cmp::Pred::ne: op("cmpne", {R_SC0, R_SC0, R_SC1}); break;
        case lops::Cmp::Pred::lt: op("cmplts", {R_SC0, R_SC0, R_SC1}); break;
        case lops::Cmp::Pred::gt: op("cmplts", {R_SC0, R_SC1, R_SC0}); break;
        case lops::Cmp::Pred::le:
            op("cmplts", {R_SC0, R_SC1, R_SC0});
            op("xori", {R_SC0, R_SC0, "1"});
            break;
        case lops::Cmp::Pred::ge:
            op("cmplts", {R_SC0, R_SC0, R_SC1});
            op("xori", {R_SC0, R_SC0, "1"});
            break;
        }

        store_reg(o.dst, R_SC0);
    }

    void lower_call(const lops::Call &o) {
        // A result that does not fit into a register is built in place, so the
        // address of the object is passed as a hidden first argument.
        const auto *result_obj =
            o.result ? std::get_if<Mem>(&*o.result) : nullptr;
        const bool indirect =
            result_obj != nullptr && result_obj->size > WORD_SIZE;

        std::vector<call_part> parts;
        if (indirect) parts.push_back({.is_return_addr = true});

        for (const AnyPlace &arg : o.args) {
            // an object of non-zero size is passed by value
            if (const auto *mem = std::get_if<Mem>(&arg);
                mem != nullptr && mem->size != 0) {
                for (uint32_t offset = 0; offset < mem->size;
                     offset += WORD_SIZE)
                    parts.push_back(
                        {.val = &arg,
                         .offset = offset,
                         .size =
                             std::min<uint32_t>(WORD_SIZE, mem->size - offset)}
                    );
                continue;
            }
            parts.push_back({.val = &arg});
        }

        const size_t count = parts.size();
        const size_t on_stack =
            count > ARG_REGS.size() ? count - ARG_REGS.size() : 0;
        // the return address is kept right above the outgoing arguments
        const int32_t saved_ra = (int32_t)(8 * on_stack);
        const int32_t space = (int32_t)align_up((size_t)saved_ra + 8, 16);

        op("addi", {R_SP, R_SP, std::to_string(-space)});
        op("sd", {R_SP, R_RA, std::to_string(saved_ra)});

        // The arguments that go on the stack are stored first: reading the
        // other ones into the registers of the arguments may take a register
        // that is still occupied by a pending value.
        for (size_t i = ARG_REGS.size(); i < count; ++i) {
            load_part(parts[i], result_obj, R_SC0);
            emit_store(
                R_SP,
                (int32_t)(8 * (i - ARG_REGS.size())),
                R_SC0,
                (uint8_t)parts[i].size
            );
        }
        for (size_t i = 0; i < count && i < ARG_REGS.size(); ++i)
            load_part(parts[i], result_obj, ARG_REGS[i]);

        load_rval(o.callee, R_SC0);

        op("jalr", {R_RA, R_SC0, "0"});
        op("ld", {R_RA, R_SP, std::to_string(saved_ra)});
        op("addi", {R_SP, R_SP, std::to_string(space)});

        if (!o.result) return;
        if (indirect) return; // the callee stored the result itself
        store_place(*o.result, R_RET);
    }

    // Loads a part of the arguments of a call into `dst`.
    void
    load_part(const call_part &part, const Mem *result, std::string_view dst) {
        if (part.is_return_addr) {
            DEBUG_ASSERT(result != nullptr);
            address_to(dst, *result);
            return;
        }
        if (const auto *mem = std::get_if<Mem>(part.val);
            mem != nullptr && mem->size != 0) {
            load_mem(*mem, (int32_t)part.offset, dst, (uint8_t)part.size);
            return;
        }
        load_operand(*part.val, dst);
    }

    // The machine takes the number of a syscall from the register named by the
    // instruction operand and the arguments from the registers of the first
    // arguments of a call. The result is left in the register of the return
    // value, so the instruction is expanded like a call to a function of the
    // target. The first lir argument is the syscall number, the rest are its
    // arguments.
    void lower_syscall(const lops::Syscall &o) {
        DEBUG_ASSERT(!o.args.empty());
        DEBUG_ASSERT(o.args.size() - 1 <= ARG_REGS.size());

        // the number is loaded last: loading a value may take a scratch
        // register, so nothing may be loaded after it
        for (size_t i = 1; i < o.args.size(); ++i)
            load_reg(o.args[i], ARG_REGS[i - 1]);
        load_reg(o.args[0], R_SC1);

        op("syscall", {R_SC1});
        store_reg(o.dst, R_RET);
    }

    const TranslationUnit &unit;
    const Function &fn;
    const detail::function_state &state;
    std::vector<entry> stream;
    std::string note;
};

} // namespace

// ---------------------------------------------------------------------------
// stage 1: initialization from the lir
// ---------------------------------------------------------------------------

void Vm64_16::load(const contract::lir::TranslationUnit &unit) {
    this->unit = &unit;
    has_main = false;

    functions.clear();
    functions.reserve(unit.functions.size());
    for (unsigned i = 0; i < unit.functions.size(); ++i) {
        const Function &fn = unit.functions[i];

        detail::function_state state;
        state.prefix = std::format("fn{}_", i);
        state.fn_symbol = function_symbol(fn.name);

        unsigned max_id = FIRST_VREG - 1;
        auto note_reg = [&max_id](Reg reg) {
            if (reg.id >= FIRST_VREG) max_id = std::max(max_id, reg.id);
        };
        for (const Instruction &instr : fn.ops) for_each_reg(instr, note_reg);
        // the prologue writes the parameters, so the registers they live in are
        // used by the frame as well
        for (const contract::lir::Param &param : fn.params)
            visit_operand(param.value, note_reg);
        state.used = max_id >= FIRST_VREG ? max_id - FIRST_VREG + 1 : 0;

        functions.push_back(std::move(state));
    }

    layout_globals();
}

// ---------------------------------------------------------------------------
// stage 2: allocation of registers
// ---------------------------------------------------------------------------

void Vm64_16::allocate_registers() {
    DEBUG_ASSERT(unit != nullptr);

    for (size_t i = 0; i < functions.size(); ++i) {
        detail::function_state &state = functions[i];
        const Function &fn = unit->functions[i];

        // A result that does not fit into a register is returned through an
        // address the caller passes, which the prologue keeps in the frame.
        const bool indirect = fn.ret_size > WORD_SIZE;

        // Virtual registers are spilled into the frame right above the local
        // objects, eight bytes each, as required by the vm64_16 ABI.
        const int32_t base =
            (int32_t)align_up(fn.locals_size, 8) + (indirect ? 8 : 0);
        state.layout.slot_base = base;
        state.layout.sret_slot = indirect ? -base : 0;
        state.layout.slots.resize(state.used);
        for (unsigned reg = 0; reg < state.used; ++reg) {
            state.layout.slots[reg] = -(base + (int32_t)(8 * (reg + 1)));
        }
        state.layout.frame_size =
            (int32_t)align_up(base + 8 * (size_t)state.used, 16);
    }
}

// ---------------------------------------------------------------------------
// stage 3: generation of the target code
// ---------------------------------------------------------------------------

void Vm64_16::generate(std::ostream &out) {
    DEBUG_ASSERT(unit != nullptr);

    out << "// Generated by r04c for the vm64_16 virtual machine.\n"
           "// Do not edit.\n"
           "\n"
           "#include \"vm/vm64_16.hpp\"\n"
           "\n"
           "#include <cstdint>\n"
           "#include <cstdio>\n"
           "\n"
           "// clang-format off\n\n";

    emit_sections(out);

    out << "\nTEXT_BEGIN\n";
    for (size_t i = 0; i < functions.size(); ++i) {
        function_emitter emitter(*unit, unit->functions[i], functions[i]);
        emitter.generate();
        emitter.write(out);
    }
    emit_entry_point(out);
    out << "TEXT_END;\n\n// clang-format on\n\n";
    emit_driver(out);
}

// ---------------------------------------------------------------------------
// data and bss layout
// ---------------------------------------------------------------------------

void Vm64_16::layout_globals() {
    data.clear();
    bss_size = 0;

    // The lir decides where an object lies inside its section, so the buffers
    // of the sections only grow to the size the objects occupy.
    for (const contract::lir::GlobalObject &global : unit->globals) {
        const size_t end = global.offset + (size_t)global.size;
        if (std::holds_alternative<std::monostate>(global.initializer)) {
            bss_size = std::max(bss_size, end);
            continue;
        }

        if (data.size() < end) data.resize(end, 0);
        assign_initializer(global, global.offset);
    }
}

void Vm64_16::assign_initializer(
    const contract::lir::GlobalObject &global, size_t base
) {
    if (const auto *value = std::get_if<uint64_t>(&global.initializer)) {
        const size_t width = std::min<std::size_t>(8, global.size);
        for (size_t i = 0; i < width; ++i)
            data[base + i] = (uint8_t)(*value >> (8 * i));
        return;
    }
    if (const auto *str = std::get_if<std::string>(&global.initializer)) {
        const size_t width = std::min<size_t>(global.size, str->size());
        for (size_t i = 0; i < width; ++i) data[base + i] = (uint8_t)(*str)[i];
        return;
    }
    const auto &bytes = std::get<std::vector<uint8_t>>(global.initializer);
    const size_t width = std::min<size_t>(global.size, bytes.size());
    for (size_t i = 0; i < width; ++i) data[base + i] = bytes[i];
}

void Vm64_16::emit_sections(std::ostream &out) const {
    const size_t data_bytes = data.empty() ? 1 : data.size();
    out << "// initialized globals\n";
    out << "DATA alignas(8) uint8_t " << DATA_SYMBOL << "[" << data_bytes
        << "] = {";
    for (size_t i = 0; i < data.size(); ++i) {
        if (i % 16 == 0) out << "\n    ";
        out << (unsigned)data[i] << ",";
    }
    if (!data.empty()) out << "\n";
    out << "};\n";

    const size_t bss_bytes = bss_size == 0 ? 1 : bss_size;
    out << "\n// zero-initialized globals\n";
    out << "DATA alignas(8) uint8_t " << BSS_SYMBOL << "[" << bss_bytes
        << "] = {};\n";
}

// The body of `main` is an ordinary function: the entry point calls it and
// exits the virtual machine with the value it returns.
void Vm64_16::emit_entry_point(std::ostream &out) {
    const auto it = std::find_if(
        unit->functions.begin(), unit->functions.end(), [](const Function &fn) {
            return fn.name == "main";
        }
    );
    if (it == unit->functions.end()) return;
    has_main = true;

    const std::string body = function_label(it->name);
    out << "\n// entry point of the program\n";
    out << "LABEL(main)\n";
    out << "    ins(lui, " << R_SC0 << ", (uimm32)((uint64_t)" << body
        << " >> 32))\n";
    out << "    ins(ori, " << R_SC0 << ", " << R_SC0 << ", (uimm32)(uint64_t)"
        << body << ")\n";
    out << "    ins(jalr, " << R_RA << ", " << R_SC0 << ", 0)\n";
    out << "    ins(mv, a1, " << R_RET << ")\n";
    out << "    ins(syscalli, SYS_exit)\n";
}

void Vm64_16::emit_driver(std::ostream &out) const {
    if (!has_main) {
        out << "int main() {\n"
               "    std::fprintf(stderr, \"the program has no main "
               "function\\n\");\n"
               "    return 1;\n"
               "}\n";
        return;
    }
    // A program prints its result itself, through the syscall instruction,
    // so the driver only has to run the machine and pass the status of the
    // program to the process.
    out << "int main(int argc, char ** argv) {\n"
           "    VM vm((volatile uint64_t *)_l_main);\n"
           "    setup_main_args(vm, argc, argv);\n"
           "    return vm.run();\n"
           "}\n";
}

}; // namespace backend
