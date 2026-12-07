#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "backend/vm64_16/backend.hpp"
#include "backend/vm64_16/lir.hpp"
#include "contract/mir/mir.hpp"
#include "contract/mir/operations.hpp"
#include "tools/macro_template.hpp"

namespace backend::vm64_16 {

namespace {

namespace mops = mir::ops;

using mir::Function;
using mir::Imm;
using mir::Instruction;
using mir::LVal;
using mir::Mem;
using mir::Reg;
using mir::RVal;
using mir::TranslationUnit;

// `id`s below this one are reserved by the MIR for the special registers.
constexpr unsigned FIRST_VREG = Reg::VIRTUAL0;

// Registers with a fixed meaning.
constexpr lir::Reg R_ZERO{0};
constexpr lir::Reg R_A1{1};
constexpr lir::Reg R_SP{6};
constexpr lir::Reg R_BP{7};
constexpr lir::Reg R_RA{8};
constexpr lir::Reg R_RET{5};

// Scratch registers. Only `R_TMP` is callee-saved, so it is saved in the
// prologue of every function; the other two are caller-saved and a call may
// clobber them.
constexpr lir::Reg R_SC0{11};
constexpr lir::Reg R_SC1{12};
constexpr lir::Reg R_TMP{13};
constexpr lir::Reg R_BP_COPY{9};

// Registers of the first six arguments, in declaration order.
constexpr std::array<lir::Reg, 6> ARG_REGS = {
    lir::Reg{1},
    lir::Reg{2},
    lir::Reg{3},
    lir::Reg{4},
    lir::Reg{9},
    lir::Reg{10}
};

// Size of the register save area at the bottom of every frame, see
// `lib/vm/examples/fibonaci.cpp`. Outgoing stack arguments are located right
// above it, i.e. the i-th of them (counting from the seventh argument) lives at
// [bp + SAVED_REGS_SIZE + 8 * i].
constexpr int32_t SAVED_REGS_SIZE = 32;

// Largest value that fits into a register.
constexpr uint32_t WORD_SIZE = mir::word_size;

uint64_t align_up(uint64_t value, uint64_t align) noexcept {
    return (value + align - 1) / align * align;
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

// Name of the source symbol the translation unit refers to. An object that has
// no source name of its own (a string literal, for example) is named after the
// id of its symbol.
std::string
symbol_source_name(const TranslationUnit &unit, mir::SymbolAddr addr) {
    return std::visit(
        [](const auto &symbol) -> std::string {
            using T = std::decay_t<decltype(symbol)>;
            if constexpr (std::is_same_v<T, Function>) {
                return symbol.name;
            } else {
                if (symbol.name) return *symbol.name;
                return std::format("__anon{}", symbol.id);
            }
        },
        unit.symbols[addr.id]
    );
}

template <typename T> constexpr bool is_binop() {
    return std::is_same_v<T, mops::Add> || std::is_same_v<T, mops::Sub>
        || std::is_same_v<T, mops::Mul> || std::is_same_v<T, mops::Div>
        || std::is_same_v<T, mops::Mod> || std::is_same_v<T, mops::And>
        || std::is_same_v<T, mops::Or> || std::is_same_v<T, mops::Xor>
        || std::is_same_v<T, mops::Shl> || std::is_same_v<T, mops::Shr>;
}

template <typename T> constexpr bool is_unop() {
    return std::is_same_v<T, mops::Neg> || std::is_same_v<T, mops::Not>
        || std::is_same_v<T, mops::Inv>;
}

// Calls `visitor` with every virtual register of a function. The set is
// discovered by walking the operands of the operations, so the ids are treated
// as a name space rather than a dense index.
template <typename Visitor>
void for_each_vreg(const Function &func, Visitor &&visitor) {
    auto visit = [&visitor](Reg reg, mir::role) {
        if (reg.id >= FIRST_VREG) visitor(reg);
    };
    for (const mir::Param &param : func.params)
        mir::visit_field<mir::access::lvalue>(param.value, visit);
    for (const Instruction &instr : func.ops) instr.visit_operands(visit);
}

// ---------------------------------------------------------------------------
// one entry of the instruction stream of a function
// ---------------------------------------------------------------------------

// One register-sized part of a call argument. An aggregate is passed by value,
// so it is split into the parts the callee expects.
struct call_part {
    const RVal *val = nullptr;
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
        if (fn.ops.empty() || !fn.ops.back().is<mops::Ret>())
            epilogue(std::nullopt);
    }

    const std::string &symbol() const noexcept { return state.fn_symbol; }

    lir::Function finish() {
        lir::Function result;
        result.name = state.fn_symbol;
        result.ops = std::move(stream);
        result.frame_size = (unsigned)state.layout.frame_size;
        result.locals_size = fn.locals_size;
        return result;
    }

  private:
    // --- instruction stream ---

    template <typename Op> void emit(Op op) {
        stream.push_back(
            lir::Instruction{std::move(op), std::exchange(note, std::string{})}
        );
    }

    void jump(std::string target) {
        emit(lir::ops::Jump{lir::Label{std::move(target)}});
    }

    void cond_jump(lir::Reg condition, std::string target) {
        emit(lir::ops::CondJump{condition, lir::Label{std::move(target)}});
    }

    void call(lir::Reg target) { emit(lir::ops::Call{target}); }

    void label_at(std::string name) {
        stream.push_back(
            lir::Instruction{lir::ops::Label{std::move(name)}, {}}
        );
        note.clear();
    }

    std::string label_name(unsigned id) const {
        return std::format("{}L{}", state.prefix, id);
    }

    // --- registers and frame slots ---

    int32_t slot_of(Reg reg) const {
        DEBUG_ASSERT(reg.id >= FIRST_VREG);
        return state.layout.slots.at(reg.id);
    }

    // Offset of the `id`-th argument the calling convention does not pass in
    // a register.
    static int32_t arg_offset(unsigned id) noexcept {
        return SAVED_REGS_SIZE + (int32_t)(8 * (id - ARG_REGS.size()));
    }

    // Loads the value of a register into `dst`.
    void load_reg(Reg reg, lir::Reg dst) {
        if (reg.id >= FIRST_VREG) {
            emit(lir::ops::Ld{dst, lir::Mem{R_BP, slot_of(reg)}});
            return;
        }
        switch (reg.id) {
        case Reg::SP: emit(lir::ops::Mv{dst, R_SP}); return;
        case Reg::BP: emit(lir::ops::Mv{dst, R_BP}); return;
        default: DEBUG_ASSERT_FORMAT(false, "no register with id {}", reg.id);
        }
    }

    // Stores `src` into a register. Only the registers of the MIR and the two
    // stack pointers are writable.
    void store_reg(Reg reg, lir::Reg src) {
        if (reg.id >= FIRST_VREG) {
            emit(lir::ops::Sd{lir::Mem{R_BP, slot_of(reg)}, src});
            return;
        }
        switch (reg.id) {
        case Reg::SP: emit(lir::ops::Mv{R_SP, src}); return;
        case Reg::BP: emit(lir::ops::Mv{R_BP, src}); return;
        default: DEBUG_ASSERT_FORMAT(false, "register {} is read-only", reg.id);
        }
    }

    // Loads the `id`-th argument into `dst`.
    void load_arg(unsigned id, lir::Reg dst) {
        if (id < ARG_REGS.size()) {
            emit(lir::ops::Mv{dst, ARG_REGS[id]});
            return;
        }
        emit(lir::ops::Ld{dst, lir::Mem{R_BP, arg_offset(id)}});
    }

    void emit_literal(lir::Reg dst, int64_t value) {
        if (value == 0) {
            emit(lir::ops::Mv{dst, R_ZERO});
            return;
        }
        if (value >= INT32_MIN && value <= INT32_MAX) {
            emit(lir::ops::Mvi{dst, lir::Imm::of(value)});
            return;
        }
        if (value >= 0 && value <= UINT32_MAX) {
            emit(lir::ops::Mviu{dst, lir::Imm::of(value)});
            return;
        }
        const uint64_t bits = (uint64_t)value;
        emit(lir::ops::Lui{dst, lir::Imm::of((int64_t)(bits >> 32))});
        emit(
            lir::ops::Ori{dst, dst, lir::Imm::of((int64_t)(bits & 0xffffffff))}
        );
    }

    // A literal and the address of a symbol are both constants: the MIR
    // computes with them, and the backend lets the linker resolve the address
    // of a symbol.
    void emit_imm(lir::Reg dst, const Imm &value) {
        std::visit(
            [this, dst](const auto &v) {
                using T = std::decay_t<decltype(v)>;
                if constexpr (std::is_same_v<T, int64_t>) {
                    emit_literal(dst, v);
                } else {
                    DEBUG_ASSERT(v.id < unit.symbols.size());
                    emit_symbol(
                        dst, symbol_name(symbol_source_name(unit, v)), 0
                    );
                }
            },
            value.value
        );
    }

    // Materializes the address of a symbol plus an offset.
    void emit_symbol(lir::Reg dst, std::string_view symbol, int32_t offset) {
        emit(lir::ops::Lui{dst, lir::Imm::of_hi(std::string(symbol))});
        emit(lir::ops::Ori{dst, dst, lir::Imm::of_lo(std::string(symbol))});
        if (offset != 0) emit(lir::ops::Addi{dst, dst, lir::Imm::of(offset)});
    }

    // Loads the absolute address of a memory location into `dst`.
    void address_to(lir::Reg dst, const Mem &mem) {
        const Reg base = mem.base_ptr;
        if (base.id >= FIRST_VREG) {
            emit(lir::ops::Ld{dst, lir::Mem{R_BP, slot_of(base)}});
            if (mem.offset != 0)
                emit(lir::ops::Addi{dst, dst, lir::Imm::of(mem.offset)});
            return;
        }
        switch (base.id) {
        case Reg::SP: emit(lir::ops::Mv{dst, R_SP}); break;
        case Reg::BP: emit(lir::ops::Mv{dst, R_BP}); break;
        default:
            DEBUG_ASSERT_FORMAT(false, "no address in register {}", base.id);
        }
        if (mem.offset != 0)
            emit(lir::ops::Addi{dst, dst, lir::Imm::of(mem.offset)});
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
    void emit_load(lir::Reg dst, lir::Reg base, int32_t offset, uint8_t size) {
        const lir::Mem addr{base, offset};
        switch (size) {
        case 8: emit(lir::ops::Ld{dst, addr}); return;
        case 4: emit(lir::ops::Lw{dst, addr}); return;
        case 2: emit(lir::ops::Lh{dst, addr}); return;
        case 1: emit(lir::ops::Lb{dst, addr}); return;
        default: break;
        }

        DEBUG_ASSERT(size > 0 && size < 8);
        emit(lir::ops::Mv{dst, R_ZERO});
        for (int i = size - 1; i >= 0; --i) {
            if (i + 1 != size) emit(lir::ops::Slli{dst, dst, lir::Imm::of(8)});
            emit(lir::ops::Lbu{R_TMP, lir::Mem{base, offset + i}});
            emit(lir::ops::Or{dst, dst, R_TMP});
        }
    }

    // Stores `size` bytes of `src` at [base + offset].
    void emit_store(lir::Reg base, int32_t offset, lir::Reg src, uint8_t size) {
        const lir::Mem addr{base, offset};
        switch (size) {
        case 8: emit(lir::ops::Sd{addr, src}); return;
        case 4: emit(lir::ops::Sw{addr, src}); return;
        case 2: emit(lir::ops::Sh{addr, src}); return;
        case 1: emit(lir::ops::Sb{addr, src}); return;
        default: break;
        }

        DEBUG_ASSERT(size > 0 && size < 8);
        emit(lir::ops::Mv{R_TMP, src});
        for (int i = 0; i < size; ++i) {
            emit(lir::ops::Sb{lir::Mem{base, offset + i}, R_TMP});
            if (i + 1 != size)
                emit(lir::ops::Srli{R_TMP, R_TMP, lir::Imm::of(8)});
        }
    }

    // Loads `size` bytes of the memory location `mem`, shifted by `delta`, into
    // `dst`, which must not be `R_SC1`: the scratch register holds the address
    // of a location that is not addressed by the frame or by a section.
    void load_mem(const Mem &mem, int32_t delta, lir::Reg dst, uint8_t size) {
        const Reg base = mem.base_ptr;
        const int32_t offset = mem.offset + delta;

        if (base.id >= FIRST_VREG) {
            emit(lir::ops::Ld{R_SC1, lir::Mem{R_BP, slot_of(base)}});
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
    void store_mem(const Mem &mem, int32_t delta, lir::Reg src, uint8_t size) {
        const Reg base = mem.base_ptr;
        const int32_t offset = mem.offset + delta;

        if (base.id >= FIRST_VREG) {
            emit(lir::ops::Ld{R_SC1, lir::Mem{R_BP, slot_of(base)}});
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
    void load_operand(const RVal &val, lir::Reg dst) {
        std::visit(
            [this, dst](const auto &value) {
                using T = std::decay_t<decltype(value)>;
                if constexpr (std::is_same_v<T, Reg>) {
                    load_reg(value, dst);
                } else if constexpr (std::is_same_v<T, Imm>) {
                    emit_imm(dst, value);
                } else {
                    const uint8_t size = value.size == 0 ? (uint8_t)WORD_SIZE
                                                         : (uint8_t)value.size;
                    load_mem(value, 0, dst, size);
                }
            },
            val
        );
    }

    // Loads a value into `dst`.
    void load_rval(const RVal &val, lir::Reg dst) { load_operand(val, dst); }

    // Stores the value held by `src` into a destination.
    void store_place(const LVal &dst, lir::Reg src) {
        std::visit(
            [this, src](const auto &value) {
                using T = std::decay_t<decltype(value)>;
                if constexpr (std::is_same_v<T, Reg>) {
                    store_reg(value, src);
                } else {
                    DEBUG_ASSERT(value.size != 0 && value.size <= WORD_SIZE);
                    store_mem(value, 0, src, (uint8_t)value.size);
                }
            },
            dst
        );
    }

    // Copies the object `src` into the memory at the address held by
    // `dst_addr`.
    void copy_block(lir::Reg dst_addr, const Mem &src, uint32_t size) {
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
    // convention onto the locations the MIR assigned happens here.
    void receive_parameters() {
        unsigned index = fn.ret_size > WORD_SIZE ? 1 : 0;

        // the address of the result is a hidden first argument
        if (index != 0) {
            emit(
                lir::ops::Sd{
                    lir::Mem{R_BP, state.layout.sret_slot}, ARG_REGS[0]
                }
            );
        }

        for (const mir::Param &param : fn.params) {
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
        emit(lir::ops::Addi{R_SP, R_SP, lir::Imm::of(-SAVED_REGS_SIZE)});
        emit(lir::ops::Sd{lir::Mem{R_SP, 0}, R_BP});
        emit(lir::ops::Sd{lir::Mem{R_SP, 8}, R_RA});
        emit(lir::ops::Sd{lir::Mem{R_SP, 16}, R_TMP});
        emit(lir::ops::Mv{R_BP, R_SP});
        if (state.layout.frame_size != 0)
            emit(
                lir::ops::Addi{
                    R_SP, R_SP, lir::Imm::of(-state.layout.frame_size)
                }
            );

        receive_parameters();
    }

    // Hands the returned value to the caller. An aggregate is built in the
    // memory the caller allocated for it, an address the callee receives as a
    // hidden argument.
    void return_value(const RVal &value) {
        if (const auto *mem = std::get_if<Mem>(&value);
            mem != nullptr && mem->size != 0) {
            if (mem->size > WORD_SIZE) {
                emit(
                    lir::ops::Ld{R_SC1, lir::Mem{R_BP, state.layout.sret_slot}}
                );
                copy_block(R_SC1, *mem, mem->size);
                return;
            }
            // a small aggregate travels in a register
            load_mem(*mem, 0, R_RET, (uint8_t)mem->size);
            return;
        }
        load_operand(value, R_RET);
    }

    void epilogue(const std::optional<RVal> &value) {
        if (value) return_value(*value);
        emit(lir::ops::Ld{R_TMP, lir::Mem{R_BP, 16}});
        emit(lir::ops::Ld{R_RA, lir::Mem{R_BP, 8}});
        emit(lir::ops::Ld{R_BP_COPY, lir::Mem{R_BP, 0}});
        emit(lir::ops::Addi{R_SP, R_BP, lir::Imm::of(SAVED_REGS_SIZE)});
        emit(lir::ops::Mv{R_BP, R_BP_COPY});
        emit(lir::ops::Ret{});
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
                } else if constexpr (std::is_same_v<T, mops::Cmp>) {
                    lower_cmp(o);
                } else if constexpr (std::is_same_v<T, mops::Assign>) {
                    lower_assign(o);
                } else if constexpr (std::is_same_v<T, mops::MemCpy>) {
                    lower_memcpy(o);
                } else if constexpr (std::is_same_v<T, mops::MemMove>) {
                    lower_memmove(o);
                } else if constexpr (std::is_same_v<T, mops::MemSet>) {
                    lower_memset(o);
                } else if constexpr (std::is_same_v<T, mops::Label>) {
                    label_at(label_name(o.id));
                } else if constexpr (std::is_same_v<T, mops::Jmp>) {
                    jump(label_name(o.label));
                } else if constexpr (std::is_same_v<T, mops::Branch>) {
                    load_rval(o.cond, R_SC0);
                    cond_jump(R_SC0, label_name(o.label));
                } else if constexpr (std::is_same_v<T, mops::Call>) {
                    lower_call(o);
                } else if constexpr (std::is_same_v<T, mops::Syscall>) {
                    lower_syscall(o);
                } else if constexpr (std::is_same_v<T, mops::Ret>) {
                    epilogue(o.value);
                }
            },
            instr.val
        );
    }

    void lower_assign(const mops::Assign &o) {
        load_rval(o.src, R_SC0);
        store_place(o.dst, R_SC0);
    }

    std::optional<uint64_t> constant_size(const RVal &value) const {
        const auto *imm = std::get_if<Imm>(&value);
        if (imm == nullptr) return std::nullopt;
        const auto *integer = std::get_if<int64_t>(&imm->value);
        if (integer == nullptr || *integer < 0) return std::nullopt;
        return (uint64_t)*integer;
    }

    // Loads the address a destination or a source denotes.
    void address_of(const LVal &value, lir::Reg dst) {
        if (const auto *reg = std::get_if<Reg>(&value)) {
            load_reg(*reg, dst);
            return;
        }
        address_to(dst, std::get<Mem>(value));
    }

    // Calls a leaf routine of the target runtime. Its arguments are already in
    // the argument registers when the routine is called.
    void call_runtime(std::string_view name) {
        constexpr int32_t space = 16;
        emit(lir::ops::Addi{R_SP, R_SP, lir::Imm::of(-space)});
        emit(lir::ops::Sd{lir::Mem{R_SP, 0}, R_RA});
        emit_symbol(R_SC0, name, 0);
        call(R_SC0);
        emit(lir::ops::Ld{R_RA, lir::Mem{R_SP, 0}});
        emit(lir::ops::Addi{R_SP, R_SP, lir::Imm::of(space)});
    }

    void lower_memcpy(const mops::MemCpy &o) {
        const auto size = constant_size(o.size);
        if (!size || *size > 64) {
            address_of(o.dst, ARG_REGS[0]);
            address_of(o.src, ARG_REGS[1]);
            load_rval(o.size, ARG_REGS[2]);
            call_runtime("memcpy");
            return;
        }

        address_of(o.dst, R_SC0);
        address_of(o.src, R_SC1);
        uint64_t done = 0;
        while (done < *size) {
            const uint8_t width = chunk_size((uint32_t)(*size - done));
            emit_load(R_TMP, R_SC1, (int32_t)done, width);
            emit_store(R_SC0, (int32_t)done, R_TMP, width);
            done += width;
        }
    }

    void lower_memmove(const mops::MemMove &o) {
        const auto size = constant_size(o.size);
        if (size && *size == 0) return;
        address_of(o.dst, ARG_REGS[0]);
        address_of(o.src, ARG_REGS[1]);
        load_rval(o.size, ARG_REGS[2]);
        call_runtime("memmove");
    }

    void lower_memset(const mops::MemSet &o) {
        const auto size = constant_size(o.size);
        const auto *value = std::get_if<Imm>(&o.value);
        const bool small_constant =
            size && *size <= 64 && value != nullptr
            && std::holds_alternative<int64_t>(value->value);

        if (!small_constant) {
            address_of(o.dst, ARG_REGS[0]);
            load_rval(o.value, ARG_REGS[1]);
            load_rval(o.size, ARG_REGS[2]);
            call_runtime("memset");
            return;
        }

        address_of(o.dst, R_SC0);
        const auto byte = (unsigned)std::get<int64_t>(value->value) & 0xffu;
        emit(lir::ops::Mvi{R_TMP, lir::Imm::of(byte)});
        for (uint64_t i = 0; i < *size; ++i)
            emit_store(R_SC0, (int32_t)i, R_TMP, 1);
    }

    template <typename T> void lower_binop(const T &o) {
        load_rval(o.lhs, R_SC0);
        load_rval(o.rhs, R_SC1);

        if constexpr (std::is_same_v<T, mops::Add>)
            emit(lir::ops::Add{R_SC0, R_SC0, R_SC1});
        else if constexpr (std::is_same_v<T, mops::Sub>)
            emit(lir::ops::Sub{R_SC0, R_SC0, R_SC1});
        else if constexpr (std::is_same_v<T, mops::Mul>)
            emit(lir::ops::Mul{R_SC0, R_SC0, R_SC1});
        else if constexpr (std::is_same_v<T, mops::Div>)
            emit(lir::ops::Div{R_SC0, R_SC0, R_SC1});
        else if constexpr (std::is_same_v<T, mops::Mod>)
            emit(lir::ops::Rem{R_SC0, R_SC0, R_SC1});
        else if constexpr (std::is_same_v<T, mops::And>)
            emit(lir::ops::And{R_SC0, R_SC0, R_SC1});
        else if constexpr (std::is_same_v<T, mops::Or>)
            emit(lir::ops::Or{R_SC0, R_SC0, R_SC1});
        else if constexpr (std::is_same_v<T, mops::Xor>)
            emit(lir::ops::Xor{R_SC0, R_SC0, R_SC1});
        else if constexpr (std::is_same_v<T, mops::Shl>)
            emit(lir::ops::Sll{R_SC0, R_SC0, R_SC1});
        else if constexpr (std::is_same_v<T, mops::Shr>)
            emit(lir::ops::Sra{R_SC0, R_SC0, R_SC1});

        store_place(o.dst, R_SC0);
    }

    template <typename T> void lower_unop(const T &o) {
        load_rval(o.src, R_SC0);

        if constexpr (std::is_same_v<T, mops::Neg>) {
            emit(lir::ops::Sub{R_SC0, R_ZERO, R_SC0});
        } else if constexpr (std::is_same_v<T, mops::Not>) {
            emit(lir::ops::Cmpeqi{R_SC0, R_SC0, lir::Imm::of(0)});
        } else if constexpr (std::is_same_v<T, mops::Inv>) {
            emit(lir::ops::Mvi{R_SC1, lir::Imm::of(-1)});
            emit(lir::ops::Xor{R_SC0, R_SC0, R_SC1});
        }

        store_place(o.dst, R_SC0);
    }

    void lower_cmp(const mops::Cmp &o) {
        load_rval(o.lhs, R_SC0);
        load_rval(o.rhs, R_SC1);

        switch (o.pred) {
        case mops::Cmp::Pred::eq:
            emit(lir::ops::Cmpeq{R_SC0, R_SC0, R_SC1});
            break;
        case mops::Cmp::Pred::ne:
            emit(lir::ops::Cmpne{R_SC0, R_SC0, R_SC1});
            break;
        case mops::Cmp::Pred::lt:
            emit(lir::ops::Cmplts{R_SC0, R_SC0, R_SC1});
            break;
        case mops::Cmp::Pred::gt:
            emit(lir::ops::Cmplts{R_SC0, R_SC1, R_SC0});
            break;
        case mops::Cmp::Pred::le:
            emit(lir::ops::Cmplts{R_SC0, R_SC1, R_SC0});
            emit(lir::ops::Xori{R_SC0, R_SC0, lir::Imm::of(1)});
            break;
        case mops::Cmp::Pred::ge:
            emit(lir::ops::Cmplts{R_SC0, R_SC0, R_SC1});
            emit(lir::ops::Xori{R_SC0, R_SC0, lir::Imm::of(1)});
            break;
        }

        store_place(o.dst, R_SC0);
    }

    void lower_call(const mops::Call &o) {
        // A result that does not fit into a register is built in place, so the
        // address of the object is passed as a hidden first argument.
        const auto *result_obj =
            o.result ? std::get_if<Mem>(&*o.result) : nullptr;
        const bool indirect =
            result_obj != nullptr && result_obj->size > WORD_SIZE;

        std::vector<call_part> parts;
        if (indirect) parts.push_back({.is_return_addr = true});

        for (const RVal &arg : o.args) {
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

        emit(lir::ops::Addi{R_SP, R_SP, lir::Imm::of(-space)});
        emit(lir::ops::Sd{lir::Mem{R_SP, saved_ra}, R_RA});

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

        call(R_SC0);

        emit(lir::ops::Ld{R_RA, lir::Mem{R_SP, saved_ra}});
        emit(lir::ops::Addi{R_SP, R_SP, lir::Imm::of(space)});

        if (!o.result) return;
        if (indirect) return; // the callee stored the result itself
        store_place(*o.result, R_RET);
    }

    // Loads a part of the arguments of a call into `dst`.
    void load_part(const call_part &part, const Mem *result, lir::Reg dst) {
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

    void lower_syscall(const mops::Syscall &o) {
        DEBUG_ASSERT(!o.args.empty());
        DEBUG_ASSERT(o.args.size() - 1 <= ARG_REGS.size());

        // the number is loaded last: loading a value may take a scratch
        // register, so nothing may be loaded after it
        for (size_t i = 1; i < o.args.size(); ++i)
            load_rval(o.args[i], ARG_REGS[i - 1]);
        load_rval(o.args[0], R_SC1);

        emit(lir::ops::Syscall{R_SC1});
        store_place(o.dst, R_RET);
    }

    const TranslationUnit &unit;
    const Function &fn;
    const detail::function_state &state;
    std::vector<lir::Instruction> stream;
    std::string note;
};

} // namespace

void Vm64_16::load(const mir::TranslationUnit &unit) {
    this->unit = &unit;
    has_main = false;
    entry_symbol.clear();

    functions.clear();
    for (unsigned i = 0; i < unit.symbols.size(); ++i) {
        const auto *fn = std::get_if<Function>(&unit.symbols[i]);
        if (fn == nullptr) continue;

        detail::function_state state;
        state.prefix = std::format("fn{}_", i);
        state.fn_symbol = symbol_name(fn->name);
        state.fn = fn;

        functions.push_back(std::move(state));
    }
}

void Vm64_16::allocate_registers() {
    DEBUG_ASSERT(unit != nullptr);

    for (size_t i = 0; i < functions.size(); ++i) {
        detail::function_state &state = functions[i];
        const Function &fn = *state.fn;

        // The ids of the virtual registers are a name space rather than a dense
        // index, so the set is discovered by walking the operands.
        std::vector<unsigned> vregs;
        for_each_vreg(fn, [&vregs](Reg reg) { vregs.push_back(reg.id); });
        std::sort(vregs.begin(), vregs.end());
        vregs.erase(std::unique(vregs.begin(), vregs.end()), vregs.end());

        // A result that does not fit into a register is returned through an
        // address the caller passes, which the prologue keeps in the frame.
        const bool indirect = fn.ret_size > WORD_SIZE;

        // Virtual registers are spilled into the frame right above the local
        // objects, eight bytes each, as required by the vm64_16 ABI.
        const int32_t base =
            (int32_t)align_up(fn.locals_size, 8) + (indirect ? 8 : 0);
        state.layout.slot_base = base;
        state.layout.sret_slot = indirect ? -base : 0;
        for (size_t reg = 0; reg < vregs.size(); ++reg)
            state.layout.slots.emplace(
                vregs[reg], -(base + (int32_t)(8 * (reg + 1)))
            );
        state.layout.frame_size =
            (int32_t)align_up(base + 8 * (size_t)vregs.size(), 16);
    }
}

void Vm64_16::generate(std::ostream &out) {
    DEBUG_ASSERT(unit != nullptr);

    out << "// Generated by r04c for the vm64_16 virtual machine.\n"
           "// Do not edit.\n"
           "\n"
           "#include \"vm/vm64_16.hpp\"\n"
           "#include \"stdlib/vm64_16/memcpy.hpp\"\n"
           "#include \"stdlib/vm64_16/memmove.hpp\"\n"
           "#include \"stdlib/vm64_16/memset.hpp\"\n"
           "\n"
           "#include <cstdint>\n"
           "#include <cstdio>\n"
           "\n"
           "// clang-format off\n\n";

    emit_globals(out);

    for (size_t i = 0; i < functions.size(); ++i) {
        function_emitter emitter(*unit, *functions[i].fn, functions[i]);
        emitter.generate();
        lir::write_function(out, emitter.finish());
    }
    emit_entry_point(out);
    out << "\n// clang-format on\n\n";
    emit_driver(out);
}

void Vm64_16::emit_globals(std::ostream &out) const {
    const bool has_globals =
        std::ranges::any_of(unit->symbols, [](const auto &symbol) {
            return std::holds_alternative<mir::GlobalObject>(symbol);
        });
    if (!has_globals) return;

    out << "// global objects\n";
    for (const auto &symbol : unit->symbols) {
        const auto *global = std::get_if<mir::GlobalObject>(&symbol);
        if (global == nullptr) continue;

        // `SYMBOL` prefixes the name, so `symbol_ptr_hi` of the same symbol
        // resolves to this object
        out << "DATA uint8_t SYMBOL("
            << symbol_name(symbol_source_name(*unit, global->address))
            << ") = ";
        emit_initializer(out, *global);
        out << ";\n";
    }
}

void Vm64_16::emit_initializer(
    std::ostream &out, const mir::GlobalObject &global
) const {
    // `SYMBOL` deduces the size of the array, so an object needs at least one
    // element to be defined
    std::vector<uint8_t> bytes(std::max<size_t>(1, global.size), 0);
    if (const auto *value = std::get_if<uint64_t>(&global.initializer)) {
        const size_t width = std::min<size_t>(8, bytes.size());
        for (size_t i = 0; i < width; ++i)
            bytes[i] = (uint8_t)(*value >> (8 * i));
    } else if (
        const auto *str = std::get_if<std::string>(&global.initializer)
    ) {
        const size_t width = std::min<size_t>(bytes.size(), str->size());
        for (size_t i = 0; i < width; ++i) bytes[i] = (uint8_t)(*str)[i];
    } else if (
        const auto *src = std::get_if<std::vector<uint8_t>>(&global.initializer)
    ) {
        const size_t width = std::min<size_t>(bytes.size(), src->size());
        for (size_t i = 0; i < width; ++i) bytes[i] = (*src)[i];
    }

    out << "{";
    for (size_t i = 0; i < bytes.size(); ++i) {
        if (i % 16 == 0) out << "\n    ";
        out << (unsigned)bytes[i] << ",";
    }
    if (!bytes.empty()) out << "\n";
    out << "}";
}

// The body of `main` is an ordinary function: the entry point calls it and
// exits the virtual machine with the value it returns.
void Vm64_16::emit_entry_point(std::ostream &out) {
    const auto it = std::ranges::find_if(unit->symbols, [](const auto &symbol) {
        const auto *fn = std::get_if<Function>(&symbol);
        return fn != nullptr && fn->name == "main";
    });
    if (it == unit->symbols.end()) return;
    has_main = true;

    // the entry point is a symbol of the generated file, so its name must not
    // be used by the program
    entry_symbol = "__vm_entry";
    for (unsigned suffix = 0;; ++suffix) {
        const bool taken =
            std::ranges::any_of(unit->symbols, [this](const auto &symbol) {
                return std::visit(
                    [this](const auto &sym) {
                        return sym.name == entry_symbol;
                    },
                    symbol
                );
            });
        if (!taken) break;
        entry_symbol = std::format("__vm_entry{}", suffix);
    }

    const std::string body = symbol_name(std::get<Function>(*it).name);
    out << "\n// entry point of the program\n";

    lir::Function entry;
    entry.name = entry_symbol;
    entry.ops = {
        lir::Instruction::make(lir::ops::Lui{R_SC0, lir::Imm::of_hi(body)}),
        lir::Instruction::make(
            lir::ops::Ori{R_SC0, R_SC0, lir::Imm::of_lo(body)}
        ),
        lir::Instruction::make(lir::ops::Call{R_SC0}),
        lir::Instruction::make(lir::ops::Mv{R_A1, R_RET}),
        lir::Instruction::make(
            lir::ops::Syscalli{lir::Imm::of_symbol("SYS_exit")}
        ),
    };
    lir::write_function(out, entry);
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
           "    VM vm((volatile uint64_t *)symbol_ptr("
        << entry_symbol
        << "));\n"
           "    setup_main_args(vm, argc, argv);\n"
           "    return vm.run();\n"
           "}\n";
}

}; // namespace backend::vm64_16
