#include "vm/vm64_16.hpp"
#include <cstdint>

#pragma GCC optimize("-O0")

// Printing command-line arguments.
//
// Calling convention (abi_calls.cpp has the full summary):
//   arguments r1..r4, then the stack; return value r5; return
//   address r8 (ra); sp = r6 (full-descending, 16-byte aligned); bp = r7.
//   r12..r15 are callee-saved, r1..r5 and r8..r11 are caller-saved.
//
// The program has two functions:
//
//   print_string(a1 = s) - writes the null-terminated string `s` to stdout.
//                          A leaf: it only issues a syscall, uses caller-saved
//                          registers and keeps no frame.
//   main                 - prints a greeting, then every command-line argument
//                          through print_string. It keeps its loop state in
//                          callee-saved registers (argc in r13, argv in r14),
//                          so a call in the loop cannot clobber them. `main`
//                          never returns (it ends with exit), so it does not
//                          save `ra`.
//
// `offset_to` needs the target function to be declared above, so a jump inside
// a function is written as `offset_ins`, which is relative to the jumping
// instruction itself.

// clang-format off

DATA uint8_t SYMBOL(hello_world) = "Hello World\n";
DATA uint8_t SYMBOL(nl)          = "\n";

// print_string(a1 = s): writes the null-terminated string `s` to stdout.
FUNCTION(print_string) {
    ins(mv,      r9, a1)                    //  0  ptr = s
    ins(mv,      r10, zero)                 //  1  len = 0
    ins(lbu,     r11, r9, 0)                //  2  c = *ptr   <- loop head
    ins(bnez,    r11, offset_ins(2))        //  3  c != 0 -> 5
    ins(jal,     zero, offset_ins(4))       //  4  c == 0 -> 8 (done)
    ins(addi,    r9, r9, 1)                 //  5  ++ptr
    ins(addi,    r10, r10, 1)               //  6  ++len
    ins(jal,     zero, offset_ins(-5))      //  7  -> 2
    ins(mv,      a2, a1)                    //  8  arg2 = s
    ins(mv,      a3, r10)                   //  9  arg3 = len
    ins(mvi,     a1, 1)                     // 10  arg1 = stdout
    ins(syscalli, SYS_write)                // 11  a5 = write(1, s, len)
    ins(jalr,    zero, ra, 0)               // 12  return
};

// main(a1 = argc, a2 = argv)
FUNCTION(main) {
    ins(mv,      r13, a1)                   //  0  argc
    ins(mv,      r14, a2)                   //  1  argv
    // print_string("Hello World\n")
    ins(lui,     a1, symbol_ptr_hi(hello_world))       //  2
    ins(ori,     a1, a1, symbol_ptr_lo(hello_world))   //  3
    ins(jal,     ra, offset_to(main, 4, print_string)) //  4
    // for (; argc != 0; --argc, ++argv) print_string(argv[0]), print_string("\n")
    ins(bnez,    r13, offset_ins(2))        //  5  argc != 0 -> 7
    ins(jal,     zero, offset_ins(9))       //  6  argc == 0 -> 15 (exit)
    ins(ld,      a1, r14, 0)                //  7  s = argv[0]
    ins(jal,     ra, offset_to(main, 8, print_string))  //  8
    ins(lui,     a1, symbol_ptr_hi(nl))     //  9
    ins(ori,     a1, a1, symbol_ptr_lo(nl)) // 10
    ins(jal,     ra, offset_to(main, 11, print_string)) // 11
    ins(addi,    r14, r14, 8)               // 12  ++argv
    ins(addi,    r13, r13, -1)              // 13  --argc
    ins(jal,     zero, offset_ins(-9))      // 14  -> 5
    ins(mvi,     a1, 0)                     // 15  exit(0)
    ins(syscalli, SYS_exit)                 // 16
};

// clang-format on

int main(int argc, char **argv) {
    VM vm((volatile uint64_t *)SYMBOL_NAME(main));
    setup_main_args(vm, argc, argv);

    return vm.run();
}