#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <stdexcept>
#include <string>
#include <variant>

#include <sys/syscall.h>
#include <unistd.h>

#define PTR_SIZE 8

using reg = uint8_t;
using imm32 = int32_t;
using uimm32 = uint32_t;

union Reg {
    uint64_t u64;
    int64_t i64;
    uint32_t u32;
    int32_t i32;
    uint16_t u16;
    int16_t i16;
    uint8_t u8;
    int8_t i8;
};

extern "C" {
extern uint8_t __vm_mem_start[];
extern uint8_t __vm_mem_end[];
extern uint8_t __vm_stack_start[];
extern uint8_t __vm_stack_end[];
extern uint64_t __vm_text_start[];
extern uint64_t __vm_text_end[];
}

// base of all the memory, available for VM
inline volatile uint8_t *s_mem = __vm_mem_start;
inline const uint64_t s_mem_size = __vm_mem_end - __vm_mem_start;

// base of .vm.text section
inline volatile uint64_t *s_text = __vm_text_start;
inline uint64_t s_text_size = __vm_text_end - __vm_text_start;

// base of .vm.stack section
inline volatile uint8_t *s_stack = __vm_stack_start;
inline uint64_t s_stack_size = __vm_stack_end - __vm_stack_start;

/** Brief VM16_64 architecture ABI
 *
 * Register conventions:
 *   0      = zero (hard-wired to 0, write has no effect)
 *   1..4   = general purpose, first 4 integer arguments
 *   5      = general purpose, return value
 *   6      = sp (stack pointer, grows down)
 *   7      = bp (frame pointer)
 *   8      = general purpose, ra, return address
 *   9..15  = general purpose
 *
 * Functon call conventions:
 *
 * Caller-save registers: 1..5, 8..11
 * Callee-save registers: sp, bp, 12..15
 *
 * The caller must preserve caller-saved registers, if it need their values
 * after a call operation; the callee must restore callee-saved registers before
 * return, if it uses it.
 *
 * First 4 integer call arguments are passed into registers 1..4, integer
 * value is returned into r5. other arguments are pushed into the stack with
 * alignment to 8 bytes. If function returnes non-integer type, place for it
 * must be reserved by caller at the top of arguments stack.
 *
 * e.g. function signature:
 *   uint64_t[4] fn(
 *      uint32_t[4] arg1,
 *      int32_t arg2,
 *      bool_t arg3,
 *      uint32_t[4] arg4,
 *      int32_t arg5,
 *      const int8_t *arg5,
 *   );
 *
 * call frame looks like this:
 *
 *        ...
 * --- callee stack ---
 * [[ return value : 32 ]]
 * [[     arg1     : 16 ]]
 * [[     arg4     : 16 ]]
 * [[     arg7     : 8  ]]
 * [[  __padding__ : 8  ]]
 *        ...
 * --- caller stack ---
 *
 * and registers: a1 <= arg2; a2 <= arg3; a3 <= arg5; a4 <= arg6; r5 - not used
 *
 *  (r5 not used but it does not mean it may not be changed by callee)
 *
 * Stack is growing towards lower addresses. Every stack frame base address must
 * be alligned to 16.
 *
 * Call is done by jal, or jalr instruction, saving return address to r8(ra).
 * Callee may store it's value to the stack and use r8 as general-purpose. Also
 * it need to be preserved, if function will call another function.
 *
 * Return is done by jal zero (or jalr zero) to the caller-passed return-address
 */

class VM {
  public:
    enum : reg { ZERO = 0, SP = 6, BP = 7, RA = 8 };

    volatile Reg regs[16] = {};
    volatile uint64_t *pc;
    bool halted = false;
    int exit_code = 0;

    VM(volatile uint64_t *entry) : pc(entry) {
        uint64_t stack_top = (uint64_t)(s_stack + s_stack_size);
        regs[SP].u64 = stack_top;
        regs[BP].u64 = stack_top;
    }

    template <typename IntT> IntT load(uint64_t addr);
    template <typename IntT> void store(uint64_t addr, IntT value);
    void jump(uint64_t addr);

    void syscall(uint32_t opcode);

    void step();
    void halt();
    int run();

    std::string dump() const;

    void fail_if_invalid(void *ptr, const std::string &op, bool wr) const;
};

class vm_error : public std::runtime_error {
  public:
    explicit vm_error(const VM &vm, const std::string &msg) :
        std::runtime_error(
            "Virtual Machine critical: `" + msg + "`\n\n" + vm.dump()
        ) {}
};

#define INSTRUCTION(name, args, body)             \
    struct _##name {                              \
        args;                                     \
        void operator()(VM &vm, uint64_t ip) body \
    } __attribute__((packed));

#define rI(num) vm.regs[num].i64
#define rU(num) vm.regs[num].u64
#define rPC     (uint64_t)vm.pc

// clang-format off

// Loads rd = [rs + off]
INSTRUCTION(lb,   reg rd; reg rs; imm32 off, { rI(rd) = vm.load<int8_t>(rU(rs) + off); })
INSTRUCTION(lh,   reg rd; reg rs; imm32 off, { rI(rd) = vm.load<int16_t>(rU(rs) + off); })
INSTRUCTION(lw,   reg rd; reg rs; imm32 off, { rI(rd) = vm.load<int32_t>(rU(rs) + off); })
INSTRUCTION(lbu,  reg rd; reg rs; imm32 off, { rU(rd) = vm.load<uint8_t>(rU(rs) + off); })
INSTRUCTION(lhu,  reg rd; reg rs; imm32 off, { rU(rd) = vm.load<uint16_t>(rU(rs) + off); })
INSTRUCTION(lwu,  reg rd; reg rs; imm32 off, { rU(rd) = vm.load<uint32_t>(rU(rs) + off); })
INSTRUCTION(ld,   reg rd; reg rs; imm32 off, { rU(rd) = vm.load<uint64_t>(rU(rs) + off); })

// Stores [rd + off] = rs
INSTRUCTION(sb, reg rd; reg rs; imm32 off, { vm.store<uint8_t>(rU(rd) + off, rU(rs)); })
INSTRUCTION(sh, reg rd; reg rs; imm32 off, { vm.store<uint16_t>(rU(rd) + off, rU(rs)); })
INSTRUCTION(sw, reg rd; reg rs; imm32 off, { vm.store<uint32_t>(rU(rd) + off, rU(rs)); })
INSTRUCTION(sd, reg rd; reg rs; imm32 off, { vm.store<uint64_t>(rU(rd) + off, rU(rs)); })

// Reg-Reg ALU
INSTRUCTION(add,  reg rd; reg rs1; reg rs2, { rU(rd) = rU(rs1) + rU(rs2); })
INSTRUCTION(sub,  reg rd; reg rs1; reg rs2, { rU(rd) = rU(rs1) - rU(rs2); })
INSTRUCTION(mul,  reg rd; reg rs1; reg rs2, { rU(rd) = rU(rs1) * rU(rs2); })
INSTRUCTION(div,  reg rd; reg rs1; reg rs2, { rI(rd) = rI(rs1) / rI(rs2); })
INSTRUCTION(divu, reg rd; reg rs1; reg rs2, { rU(rd) = rU(rs1) / rU(rs2); })
INSTRUCTION(rem,  reg rd; reg rs1; reg rs2, { rI(rd) = rI(rs1) % rI(rs2); })
INSTRUCTION(remu, reg rd; reg rs1; reg rs2, { rU(rd) = rU(rs1) % rU(rs2); })
INSTRUCTION(and,  reg rd; reg rs1; reg rs2, { rU(rd) = rU(rs1) & rU(rs2); })
INSTRUCTION(or,   reg rd; reg rs1; reg rs2, { rU(rd) = rU(rs1) | rU(rs2); })
INSTRUCTION(xor,  reg rd; reg rs1; reg rs2, { rU(rd) = rU(rs1) ^ rU(rs2); })
INSTRUCTION(sll,  reg rd; reg rs1; reg rs2, { rU(rd) = rU(rs1) << (rU(rs2) & 63); })
INSTRUCTION(srl,  reg rd; reg rs1; reg rs2, { rU(rd) = rU(rs1) >> (rU(rs2) & 63); })
INSTRUCTION(sra,  reg rd; reg rs1; reg rs2, { rI(rd) = rI(rs1) >> (rU(rs2) & 63); })

// Reg-Imm ALU 
INSTRUCTION(addi, reg rd; reg rs; imm32  imm, { rU(rd) = rU(rs) + (uint64_t)(int64_t)imm; })
INSTRUCTION(andi, reg rd; reg rs; uimm32 imm, { rU(rd) = rU(rs) & (uint64_t)imm; })
INSTRUCTION(ori,  reg rd; reg rs; uimm32 imm, { rU(rd) = rU(rs) | (uint64_t)imm; })
INSTRUCTION(xori, reg rd; reg rs; uimm32 imm, { rU(rd) = rU(rs) ^ (uint64_t)imm; })
INSTRUCTION(slli, reg rd; reg rs; uint8_t sh,  { rU(rd) = rU(rs) << (sh & 63); })
INSTRUCTION(srli, reg rd; reg rs; uint8_t sh,  { rU(rd) = rU(rs) >> (sh & 63); })
INSTRUCTION(srai, reg rd; reg rs; uint8_t sh,  { rI(rd) = rI(rs) >> (sh & 63); })

// Move / constant load
INSTRUCTION(mv,   reg rd; reg rs,     { rU(rd) = rU(rs); })
INSTRUCTION(mvi,  reg rd; imm32  imm, { rI(rd) = (int64_t)imm; })  // sign ext
INSTRUCTION(mviu, reg rd; uimm32 imm, { rU(rd) = (uint64_t)imm; }) // zero ext
INSTRUCTION(lui,  reg rd; uimm32 imm, { rU(rd) = (uint64_t)imm << 32; }) // load upper imm

// Comparisons
INSTRUCTION(cmpeq,  reg rd; reg rs1; reg rs2, { rU(rd) = (rU(rs1) == rU(rs2)); })
INSTRUCTION(cmpne,  reg rd; reg rs1; reg rs2, { rU(rd) = (rU(rs1) != rU(rs2)); })
INSTRUCTION(cmplts, reg rd; reg rs1; reg rs2, { rU(rd) = (rI(rs1) <  rI(rs2)); })
INSTRUCTION(cmpltu, reg rd; reg rs1; reg rs2, { rU(rd) = (rU(rs1) <  rU(rs2)); })
INSTRUCTION(cmpeqi,  reg rd; reg rs; imm32  imm, { rU(rd) = (rI(rs) == (int64_t)imm); })
INSTRUCTION(cmpnei,  reg rd; reg rs; imm32  imm, { rU(rd) = (rI(rs) != (int64_t)imm); })
INSTRUCTION(cmpltsi, reg rd; reg rs; imm32  imm, { rU(rd) = (rI(rs) <  (int64_t)imm); })
INSTRUCTION(cmpltui, reg rd; reg rs; uimm32 imm, { rU(rd) = (rU(rs) <  (uint64_t)imm); })

// Control flow
INSTRUCTION(jmp,  reg target,                { vm.jump(rU(target)); })
INSTRUCTION(br,   reg cond; reg target,      { if (rU(cond) != 0) vm.jump(rU(target)); })
INSTRUCTION(bnez, reg cond; imm32 off,       { if (rU(cond) != 0) vm.jump(ip + off); })
INSTRUCTION(jal,  reg rd; imm32 off,         { rU(rd) = ip + PTR_SIZE; vm.jump(ip + off); })
INSTRUCTION(jalr, reg rd; reg rs; imm32 off, { rU(rd) = ip + PTR_SIZE; vm.jump(rU(rs) + off); })
INSTRUCTION(halt, ,                          { (void)ip; vm.halt(); })
INSTRUCTION(nop,  uint8_t nop[7],            { (void)ip; (void)vm; })

// Syscall convention:
//   num         = immediate operand (any host SYS_* number)
//   args a0..a5 = regs 1, 2, 3, 4, 9, 10
//   return      = reg 5
INSTRUCTION(syscall, reg rop, { vm.syscall(rI(rop)); })
INSTRUCTION(syscalli, imm32 num, { vm.syscall(num); })

using instruction = std::variant<
    _lb, _lbu, _lh, _lhu, _lw, _lwu, _ld,
    _sb, _sh, _sw, _sd,
    _add, _sub, _mul, _div, _divu, _rem, _remu, _and, _or, _xor, _sll, _srl, _sra,
    _addi, _andi, _ori, _xori, _slli, _srli, _srai,
    _mv, _mvi, _mviu, _lui,
    _cmpeq, _cmpne, _cmplts, _cmpltu,
    _cmpeqi, _cmpnei, _cmpltsi, _cmpltui,
    _jmp, _br, _bnez, _jal, _jalr, _halt, _nop, _syscall, _syscalli
>;

// clang-format on

static_assert(sizeof(instruction) == PTR_SIZE);

template <typename IntT> IntT VM::load(uint64_t addr) {
    static const std::string op = "load" + std::to_string(sizeof(IntT));
    volatile IntT *ptr = (volatile IntT *)addr;

    fail_if_invalid((void *)ptr, op, false);
    return *ptr;
}

template <typename IntT> void VM::store(uint64_t addr, IntT value) {
    static const std::string op = "store" + std::to_string(sizeof(IntT));
    volatile IntT *ptr = (volatile IntT *)addr;

    fail_if_invalid((void *)ptr, op, true);
    *ptr = value;
}

inline void VM::jump(uint64_t addr) {
    static const std::string op = "jump";
    volatile uint64_t *ptr = (volatile uint64_t *)addr;

    fail_if_invalid((void *)ptr, op, false);
    pc = ptr;
}

inline void VM::syscall(uint32_t opcode) {
    if (opcode == SYS_exit) {
        std::fflush(nullptr); // flush all oppened streams
        exit_code = regs[1].i32;
        halt();
        return;
    }
    long ret = ::syscall(
        opcode,
        regs[1].u64,
        regs[2].u64,
        regs[3].u64,
        regs[4].u64,
        regs[9].u64,
        regs[10].u64
    );
    regs[5].u64 = ret;
}

inline void
VM::fail_if_invalid(void *ptr, const std::string &op, bool wr) const {
    if ((void *)ptr < s_mem || (void *)ptr >= s_mem + s_mem_size) {
        std::stringstream ss;
        ss << "invalid " << op << " by address " << ptr;
        if ((void *)ptr < s_mem)
            ss << " which is less then " << (void *)s_mem
               << " - minimal allowed";
        else
            ss << " which is more then " << (void *)(s_mem + s_mem_size)
               << " - maximal allowed";
        throw vm_error(*this, ss.str());
    }

    if (wr && (void *)ptr >= s_text && (void *)ptr < s_text + s_text_size) {
        std::stringstream ss;
        ss << "invalid " << op << " by address " << ptr
           << " which is inside the .text section (read-only)";
        throw vm_error(*this, ss.str());
    }
}

inline void VM::step() {
    instruction *insn = (instruction *)pc;
    uint64_t cur = (uint64_t)pc++;
    std::visit([this, cur](auto &i) { i(*this, cur); }, *insn);

    // rg[0] is hardware-driven zero
    regs[ZERO].u64 = 0;
}

inline void VM::halt() { halted = true; }

inline int VM::run() {
    while (!halted) step();
    return exit_code;
}

inline std::string VM::dump() const {
    std::string res = "Dump of vm registers:\n";
    char line[128];

    for (int i = 0; i < 8; ++i) {
        sprintf(
            line,
            "r%d =\t0x%lx,\tr%d =\t0x%lx\n",
            i,
            regs[i].u64,
            i + 8,
            regs[i + 8].u64
        );
        res += line;
    }
    return res;
}

// Copies argv strings into the VM stack, builds the argv pointer array,
// and sets regs[1] = argc, regs[2] = argv.
inline uint64_t setup_main_args(VM &vm, int argc, char **argv) {
    uint64_t strings_size = 0;
    for (int i = 0; i < argc; ++i) strings_size += std::strlen(argv[i]) + 1;

    const uint64_t argv_array_size = (uint64_t)(argc + 1) * PTR_SIZE; // + NULL

    uint64_t total = argv_array_size + strings_size;
    total = (total + 15) & ~uint64_t(0b1111);

    uint64_t sp = vm.regs[VM::SP].u64 - total;
    vm.regs[VM::SP].u64 = sp;

    uint8_t *base = (uint8_t *)sp;
    memset(base, 0, total);

    uint64_t argv_off = 0;
    uint64_t str_off = argv_array_size;
    uint64_t str_addr = sp + str_off;

    for (int i = 0; i < argc; ++i) {
        size_t len = std::strlen(argv[i]) + 1;
        memcpy(base + str_off, argv[i], len);
        memcpy(base + argv_off + i * PTR_SIZE, &str_addr, PTR_SIZE);
        str_off += len;
        str_addr += len;
    }

    vm.regs[1].u64 = (uint64_t)argc;
    vm.regs[2].u64 = sp + argv_off;
    return sp;
}

#undef INSTRUCTION
#undef rI
#undef rU
#undef rPC

/**
 * Use DATA <type> symbol_name [= <init>] to place a global variable symbol
 * Use TEXT instruction symbol_name[] = { ... } to place function symbol
 *
 * Jumps to the labels are done relatively to PC, so there is need in soft
 * offest-counting macro.
 *
 * Use offset_ins(N) to jump N instructions forward and offset_ins(-N)
 * to jump N instruction backwards.
 *
 * Use offset(this_fn, N, other_fn) to count an offset between N-th instruction
 * of this_fn to the first instruction of other_fn.
 *
 * To make instructions placement more redable, use ins(instr, r1, r2, r3)
 * which is same as _instr{r1, r2, r3}.
 *
 * Use names zero, a1-a5, sp, bp, ra for special registers, when it is used
 * in it's ABI purpose. Use r1-r15, when register is used for general purpose.
 *
 * Do not use r0 instead of zero without a strict reason.
 */

#define zero 0
#define a1   1
#define a2   2
#define a3   3
#define a4   4
#define a5   5
#define sp   6
#define bp   7
#define ra   8

#define r0  0
#define r1  1
#define r2  2
#define r3  3
#define r4  4
#define r5  5
#define r6  6
#define r7  7
#define r8  8
#define r9  9
#define r10 10
#define r11 11
#define r12 12
#define r13 13
#define r14 14
#define r15 15

#define DATA __attribute__((section(".vm.data"), aligned(PTR_SIZE)))
#define TEXT __attribute__((section(".vm.text"), aligned(PTR_SIZE)))
#define SYMBOL_NAME(name) vm64_16__##name

#define SYMBOL(name)   vm64_16__##name[]
#define FUNCTION(name) TEXT instruction SYMBOL(name) =

#define ins(name, ...) _##name{__VA_ARGS__},

#define symbol_size(name)   ((uimm32)sizeof(SYMBOL_NAME(name)))
#define symbol_ptr(name)    ((uint64_t)&SYMBOL_NAME(name))
#define symbol_ptr_hi(name) (uimm32)(symbol_ptr(name) >> 32)
#define symbol_ptr_lo(name) (uimm32)(symbol_ptr(name))

#define offset_ins(ins_cnt) (imm32)(ins_cnt * sizeof(instruction))
#define offset_to(l_cur, ins_cur, l_jmp)       \
    (imm32)(                                   \
        (symbol_ptr(l_jmp) - symbol_ptr(l_cur) \
         - (ins_cur * sizeof(instruction)))    \
    )
