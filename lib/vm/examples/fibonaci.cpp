#include "vm/vm64_16.hpp"
#include <cstdint>

#pragma GCC optimize("-O0")

// Stack frames and recursion.
//
// Calling convention (abi_calls.cpp has the full summary):
//   arguments r1..r4, then the stack; return value r5; return
//   address r8 (ra); sp = r6 (full-descending, 16-byte aligned); bp = r7.
//   r12..r15 are callee-saved, r1..r5 and r8..r11 are caller-saved.
//
// A function that calls another one has to save `ra`, and `fact` keeps `n` in
// a callee-saved register that has to survive the recursive call, so it builds
// a frame:
//
//        bp +  0   saved bp of the caller
//        bp +  8   saved ra
//        bp + 16   saved r13 (s0 = n)
//        bp + 24   free local slot
//        bp + 32   sp of the caller, i.e. where its outgoing arguments live
//
//   prologue:  addi sp, sp, -32
//              sd   sp, bp, 0 / sd sp, ra, 8 / sd sp, r13, 16
//              mv   bp, sp
//   epilogue:  ld   r13, bp, 16 / ld ra, bp, 8 / ld r9, bp, 0
//              addi sp, bp, 32 / mv bp, r9 / jalr zero, ra, 0
//
// `main` keeps the loop counter in r13 and the addresses of the two strings in
// r14/r15 - all three are callee-saved, so they survive the calls in the loop.
// The program prints 0! .. 10!.
//
// `offset_to` needs the target label to be declared above, so a jump to a label
// of the same function is written as `offset_ins`, which is relative to the
// jumping instruction itself.

// clang-format off

DATA uint8_t SYMBOL(s_eq) = "! = ";
DATA uint8_t SYMBOL(s_nl) = "\n";

// write_buf(a1 = buffer, a2 = length) -> a5 = result of write()
FUNCTION(write_buf) {
    ins(mv,      a3, a2)                    //  0  arg3 = length
    ins(mv,      a2, a1)                    //  1  arg2 = buffer
    ins(mvi,     a1, 1)                     //  2  arg1 = stdout
    ins(syscalli, SYS_write)                //  3  a5 = write(...)
    ins(jalr,    zero, ra, 0)               //  4  return
};

// print_uint(a1 = value): writes the decimal value, no trailing newline
// Not a leaf function: `ra` is saved in the frame, write_buf clobbers it.
FUNCTION(print_uint) {
    ins(addi,    sp, sp, -48)               //  0  32-byte digit buffer + saved ra
    ins(sd,      sp, ra, 40)                //  1  save ra
    ins(addi,    r10, sp, 32)               //  2  t1 = buffer end, fill backwards
    ins(mvi,     r11, 10)                   //  3  t3 = divisor (caller-saved)
    ins(remu,    r9, a1, r11)               //  4  t0 = value % 10
    ins(divu,    a1, a1, r11)               //  5  value /= 10
    ins(addi,    r9, r9, '0')               //  6  digit -> ascii
    ins(addi,    r10, r10, -1)              //  7  --ptr
    ins(sb,      r10, r9, 0)                //  8  *ptr = digit
    ins(bnez,    a1, offset_ins(-5))        //  9  -> 4 while value != 0
    ins(mv,      a1, r10)                   // 10  arg1 = buffer
    ins(addi,    r9, sp, 32)                // 11  end of the buffer
    ins(sub,     a2, r9, r10)               // 12  arg2 = end - buffer
    ins(jal,     ra, offset_to(print_uint, 13, write_buf)) // 13
    ins(ld,      ra, sp, 40)                // 14  restore ra
    ins(addi,    sp, sp, 48)                // 15  release the frame
    ins(jalr,    zero, ra, 0)               // 16  return
};

// fact(a1 = n) -> a5 = n!
// The epilogue stays inside this label: a jump to a separate label placed
// below would not compile, `_l_<name>` is not declared yet at that point.
FUNCTION(fact) {
    ins(addi,    sp, sp, -32)               //  0  prologue: 32-byte frame
    ins(sd,      sp, bp, 0)                 //  1  save the caller's bp
    ins(sd,      sp, ra, 8)                 //  2  save ra, fact calls fact
    ins(sd,      sp, r13, 16)               //  3  save s0, it holds n
    ins(mv,      bp, sp)                    //  4  bp = frame base
    ins(mv,      r13, a1)                   //  5  s0 = n
    ins(cmpltsi, r9, r13, 2)                //  6  t0 = (n < 2)
    ins(bnez,    r9, offset_ins(2))         //  7  base case -> 9
    ins(jal,     zero, offset_ins(3))       //  8  recursive case -> 11
    ins(mvi,     a5, 1)                     //  9  base case: 0! = 1! = 1
    ins(jal,     zero, offset_ins(5))       // 10  -> 15, the epilogue
    ins(addi,    a1, r13, -1)               // 11  arg1 = n - 1
    ins(jal,     ra, offset_to(fact, 12, fact)) // 12  a5 = (n - 1)!
    ins(mul,     a5, a5, r13)               // 13  a5 = (n - 1)! * n
    ins(jal,     zero, offset_ins(1))       // 14  -> 15, the epilogue
    ins(ld,      r13, bp, 16)               // 15  epilogue: restore s0
    ins(ld,      ra, bp, 8)                 // 16  restore ra
    ins(ld,      r9, bp, 0)                 // 17  t0 = bp of the caller
    ins(addi,    sp, bp, 32)                // 18  pop the frame
    ins(mv,      bp, r9)                    // 19  restore bp
    ins(jalr,    zero, ra, 0)               // 20  return
};

// `main` never returns (it ends with exit), so it does not save `ra` even
// though it calls other functions.
FUNCTION(main) {
    // for (n = 0; n <= 10; ++n) print "<n>! = <n!>"
    ins(lui,     r14, symbol_ptr_hi(s_eq))            //  0  s1 = "! = "
    ins(ori,     r14, r14, symbol_ptr_lo(s_eq))       //  1
    ins(lui,     r15, symbol_ptr_hi(s_nl))            //  2  s2 = "\n"
    ins(ori,     r15, r15, symbol_ptr_lo(s_nl))       //  3
    ins(mvi,     r13, 0)                              //  4  s0 = n = 0
    ins(mv,      a1, r13)                             //  5  <- loop head: print n
    ins(jal,     ra, offset_to(main, 6, print_uint))  //  6
    ins(mv,      a1, r14)                             //  7  print "! = "
    ins(mvi,     a2, symbol_size(s_eq) - 1)           //  8
    ins(jal,     ra, offset_to(main, 9, write_buf))   //  9
    ins(mv,      a1, r13)                             // 10  a5 = n!
    ins(jal,     ra, offset_to(main, 11, fact))       // 11
    ins(mv,      a1, a5)                              // 12  print n!
    ins(jal,     ra, offset_to(main, 13, print_uint)) // 13
    ins(mv,      a1, r15)                             // 14  print "\n"
    ins(mvi,     a2, symbol_size(s_nl) - 1)           // 15
    ins(jal,     ra, offset_to(main, 16, write_buf))  // 16
    ins(addi,    r13, r13, 1)                         // 17  ++n
    ins(cmpltsi, r9, r13, 11)                         // 18  t0 = (n < 11)
    ins(bnez,    r9, offset_ins(-14))                 // 19  -> 5
    ins(mvi,     a1, 0)                               // 20  exit(0)
    ins(syscalli, SYS_exit)                           // 21
};

// clang-format on

int main() {
    // This example does not look at the command line; `setup_main_args` (see
    // hello_world.cpp) is what passes argc/argv to `main`.
    VM vm((volatile uint64_t *)SYMBOL_NAME(main));
    return vm.run();
}
