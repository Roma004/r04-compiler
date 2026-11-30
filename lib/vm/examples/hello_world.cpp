#include "vm/vm64_16.hpp"
#include <cstdint>

#pragma GCC optimize("-O0")

// clang-format off
DATA uint8_t hello_world[] = "Hello World\n";
DATA uint8_t nl[]          = "\n";

TEXT_BEGIN

LABEL(done)
    // exit(0)
    ins(mvi,     a1, 0)
    ins(syscalli, SYS_exit)

LABEL(main)
    // r10 = argc; r11 = argv
    ins(mv,      r10, a1)
    ins(mv,      r11, a2)

    // r12 = &hello_world
    ins(lui,     r12, (uimm32)((uint64_t)hello_world >> 32))
    ins(ori,     r12, r12, (uimm32)(uint64_t)hello_world)

    // write(1, "Hello World\n", 12)
    ins(mvi,     a1, stdout->_fileno)
    ins(mv,      a2, r12)
    ins(mvi,     a3, 12)
    ins(syscalli, SYS_write)

    // if argc == 0 goto done
    ins(bnez,    r10, offset_ins(2))
    ins(jal,     zero, offset_to(main, 9, done))

LABEL(loop)
    // if argc == 0 goto done
    ins(bnez,    r10, offset_ins(2))
    ins(jal,     zero, offset_to(loop, 1, done))

LABEL(body)
    // r13 = argv[i]; r9 = len = 0; r14 = ptr = argv[i]
    ins(ld,      r13, r11, 0)
    ins(mv,      r9, zero)
    ins(mv,      r14, r13)

LABEL(len_loop)
    // if (*ptr != 0) goto len_cont; else goto len_done
    ins(lbu,     r15, r14, 0)
    ins(bnez,    r15, offset_ins(2))
    ins(jal,     zero, offset_ins(4))

LABEL(len_cont)
    // ptr++; len++; goto len_loop
    ins(addi,    r14, r14, 1)
    ins(addi,    r9, r9, 1)
    ins(jal,     zero, offset_to(len_cont, 2, len_loop))

LABEL(len_done)
    // write(1, argv[i], len)
    ins(mvi,     a1, stdout->_fileno)
    ins(mv,      a2, r13)
    ins(mv,      a3, r9)
    ins(syscalli, SYS_write)

    // r15 = &nl
    ins(lui,     r15, (uimm32)((uint64_t)nl >> 32))
    ins(ori,     r15, r15, (uimm32)(uint64_t)nl)

    // write(1, "\n", 1)
    ins(mvi,     a1, stdout->_fileno)
    ins(mv,      a2, r15)
    ins(mvi,     a3, 1)
    ins(syscalli, SYS_write)

    // argv++; argc--; goto loop
    ins(addi,    r11, r11, 8)
    ins(addi,    r10, r10, -1)
    ins(jal,     zero, offset_to(len_done, 12, loop))
TEXT_END;
// clang-format on

int main(int argc, char **argv) {
    VM vm((volatile uint64_t *)_l_main);
    setup_main_args(vm, argc, argv);

    return vm.run();
}