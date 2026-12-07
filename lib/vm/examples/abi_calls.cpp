#include "vm/vm64_16.hpp"
#include <cstdint>

#pragma GCC optimize("-O0")

// Calling convention of this VM (see the full ABI summary in vm64_16.hpp):
//
//   arguments 1..4     r1..r4     (a1..a4) - the first four integer arguments
//   arguments 5..      on the stack: [sp], [sp + 8], ... - the caller reserves
//                      the slots and releases them again after the call
//   return value       r5         (a5)
//   return address     r8         (ra), written by `jal` / `jalr`
//   stack pointer      r6         (sp), full-descending, kept 16-byte aligned
//   frame pointer      r7         (bp)
//
//   caller-saved       r1..r5, r8..r11 - a call may clobber them
//   callee-saved       r6, r7, r12..r15 - a callee must leave them unchanged
//
// A function returns with `jalr zero, ra, 0`. `jal rd, off` overwrites `ra`,
// so a function that calls another one has to save `ra` first (see
// `print_int`). The index in the second operand of `offset_to` is the index of
// the jumping instruction itself.
//
// The program prints:
//     add4(1,2,3,4)     = 10   <- four register arguments
//     add8(1..8)        = 36   <- four register + four stack arguments
//     use_saved()       = 600  <- the callee clobbers r13..r15, restores them
//     s0 kept by caller = 42   <- r13 of `main` survived all the calls
//     call via pointer  = 100  <- `jalr ra, rs, 0` through a function pointer

// clang-format off

DATA uint8_t SYMBOL(m_add4)  = "add4(1,2,3,4)     = ";
DATA uint8_t SYMBOL(m_add8)  = "add8(1..8)        = ";
DATA uint8_t SYMBOL(m_saved) = "use_saved()       = ";
DATA uint8_t SYMBOL(m_s0)    = "s0 kept by caller = ";
DATA uint8_t SYMBOL(m_ptr)   = "call via pointer  = ";

// write_buf(a1 = buffer, a2 = length) -> a5 = result of write()
// A leaf function: it calls nothing, so `ra` is used directly.
FUNCTION(write_buf) {
    ins(mv,      a3, a2)                    //  0  arg3 = length
    ins(mv,      a2, a1)                    //  1  arg2 = buffer
    ins(mvi,     a1, 1)                     //  2  arg1 = stdout
    ins(syscalli, SYS_write)                //  3  a5 = write(...)
    ins(jalr,    zero, ra, 0)               //  4  return
};

// add4(a1, a2, a3, a4) -> a5 = a1 + a2 + a3 + a4
FUNCTION(add4) {
    ins(add,     a5, a1, a2)                //  0
    ins(add,     a5, a5, a3)                //  1
    ins(add,     a5, a5, a4)                //  2
    ins(jalr,    zero, ra, 0)               //  3  return
};

// add8(a1, a2, a3, a4, [sp], [sp + 8], [sp + 16], [sp + 24]) -> a5 = 1 + .. + 8
// Only the first four integer arguments are passed in registers; arguments
// 5..8 live on the stack, so the callee reads them and leaves `sp` alone.
FUNCTION(add8) {
    ins(add,     a5, a1, a2)                //  0  args 1..4
    ins(add,     a5, a5, a3)                //  1
    ins(add,     a5, a5, a4)                //  2
    ins(ld,      r11, sp, 0)                //  3  arg5 lives on the stack
    ins(add,     a5, a5, r11)               //  4
    ins(ld,      r11, sp, 8)                //  5  arg6
    ins(add,     a5, a5, r11)               //  6
    ins(ld,      r11, sp, 16)               //  7  arg7
    ins(add,     a5, a5, r11)               //  8
    ins(ld,      r11, sp, 24)               //  9  arg8
    ins(add,     a5, a5, r11)               // 10
    ins(jalr,    zero, ra, 0)               // 11  return
};

// use_saved() -> a5 = 600
// It uses the callee-saved r13..r15, so it saves them and restores them
// before returning; the caller keeps whatever it had in them.
FUNCTION(use_saved) {
    ins(addi,    sp, sp, -32)               //  0  frame for the saved registers
    ins(sd,      sp, r13, 0)                //  1  save s0
    ins(sd,      sp, r14, 8)                //  2  save s1
    ins(sd,      sp, r15, 16)               //  3  save s2
    ins(mvi,     r13, 100)                  //  4  clobber s0
    ins(mvi,     r14, 200)                  //  5  clobber s1
    ins(mvi,     r15, 300)                  //  6  clobber s2
    ins(add,     a5, r13, r14)              //  7
    ins(add,     a5, a5, r15)               //  8  a5 = 600
    ins(ld,      r13, sp, 0)                //  9  restore s0
    ins(ld,      r14, sp, 8)                // 10  restore s1
    ins(ld,      r15, sp, 16)               // 11  restore s2
    ins(addi,    sp, sp, 32)                // 12  release the frame
    ins(jalr,    zero, ra, 0)               // 13  return
};

// print_int(a1 = value): writes the signed decimal value followed by '\n'
// Not a leaf function: write_buf clobbers `ra`, so `ra` is saved in the frame.
// r9..r11 and a2 are used as temporaries - they are caller-saved.
FUNCTION(print_int) {
    ins(addi,    sp, sp, -48)               //  0  32-byte digit buffer + saved ra
    ins(sd,      sp, ra, 40)                //  1  save ra, it is caller-saved
    ins(mvi,     r9, '\n')                  //  2
    ins(addi,    r10, sp, 31)               //  3  t1 = buffer end, fill backwards
    ins(sb,      r10, r9, 0)                //  4  buffer[31] = '\n'
    ins(mvi,     r11, 0)                    //  5  t2 = sign flag
    ins(cmpltsi, r9, a1, 0)                 //  6  t0 = (value < 0)
    ins(bnez,    r9, offset_ins(2))         //  7  negative -> 9
    ins(jal,     zero, offset_ins(3))       //  8  positive -> 11
    ins(mvi,     r11, 1)                    //  9  sign = 1
    ins(sub,     a1, zero, a1)              // 10  a1 = -a1
    ins(mvi,     a2, 10)                    // 11  t3 = divisor (caller-saved)
    ins(remu,    r9, a1, a2)                // 12  t0 = value % 10
    ins(divu,    a1, a1, a2)                // 13  value /= 10
    ins(addi,    r9, r9, '0')               // 14  digit -> ascii
    ins(addi,    r10, r10, -1)              // 15  --ptr
    ins(sb,      r10, r9, 0)                // 16  *ptr = digit
    ins(bnez,    a1, offset_ins(-5))        // 17  -> 12 while value != 0
    ins(bnez,    r11, offset_ins(2))        // 18  negative -> 20
    ins(jal,     zero, offset_ins(4))       // 19  positive -> 23
    ins(addi,    r10, r10, -1)              // 20  --ptr
    ins(mvi,     r9, '-')                   // 21
    ins(sb,      r10, r9, 0)                // 22  *ptr = '-'
    ins(mv,      a1, r10)                   // 23  arg1 = buffer
    ins(addi,    r9, sp, 32)                // 24  end of the buffer
    ins(sub,     a2, r9, r10)               // 25  arg2 = end - buffer
    ins(jal,     ra, offset_to(print_int, 26, write_buf)) // 26
    ins(ld,      ra, sp, 40)                // 27  restore ra
    ins(addi,    sp, sp, 48)                // 28  release the frame
    ins(jalr,    zero, ra, 0)               // 29  return
};

FUNCTION(main) {
    // write_buf("add4(1,2,3,4)     = ", symbol_size(m_add4) - 1)
    ins(lui,     a1, symbol_ptr_hi(m_add4))            //  0
    ins(ori,     a1, a1, symbol_ptr_lo(m_add4))        //  1
    ins(mvi,     a2, symbol_size(m_add4) - 1)          //  2
    ins(jal,     ra, offset_to(main, 3, write_buf))    //  3
    // a5 = add4(1, 2, 3, 4) - four arguments in r1..r4
    ins(mvi,     a1, 1)                                //  4
    ins(mvi,     a2, 2)                                //  5
    ins(mvi,     a3, 3)                                //  6
    ins(mvi,     a4, 4)                                //  7
    ins(jal,     ra, offset_to(main, 8, add4))         //  8
    ins(mv,      a1, a5)                               //  9  arg1 = result
    ins(jal,     ra, offset_to(main, 10, print_int))   // 10
    // write_buf("add8(1..8)        = ", symbol_size(m_add8) - 1)
    ins(lui,     a1, symbol_ptr_hi(m_add8))            // 11
    ins(ori,     a1, a1, symbol_ptr_lo(m_add8))        // 12
    ins(mvi,     a2, symbol_size(m_add8) - 1)          // 13
    ins(jal,     ra, offset_to(main, 14, write_buf))   // 14
    // a5 = add8(1..4, [5,6,7,8]) - args 5..8 go on the stack
    ins(addi,    sp, sp, -32)                          // 15  reserve four slots
    ins(mvi,     r9, 5)                                // 16
    ins(sd,      sp, r9, 0)                            // 17  arg5
    ins(mvi,     r9, 6)                                // 18
    ins(sd,      sp, r9, 8)                            // 19  arg6
    ins(mvi,     r9, 7)                                // 20
    ins(sd,      sp, r9, 16)                           // 21  arg7
    ins(mvi,     r9, 8)                                // 22
    ins(sd,      sp, r9, 24)                           // 23  arg8
    ins(mvi,     a1, 1)                                // 24
    ins(mvi,     a2, 2)                                // 25
    ins(mvi,     a3, 3)                                // 26
    ins(mvi,     a4, 4)                                // 27
    ins(jal,     ra, offset_to(main, 28, add8))        // 28
    ins(addi,    sp, sp, 32)                           // 29  caller pops the args
    ins(mv,      a1, a5)                               // 30
    ins(jal,     ra, offset_to(main, 31, print_int))   // 31
    // write_buf("use_saved()       = ", symbol_size(m_saved) - 1)
    ins(lui,     a1, symbol_ptr_hi(m_saved))           // 32
    ins(ori,     a1, a1, symbol_ptr_lo(m_saved))       // 33
    ins(mvi,     a2, symbol_size(m_saved) - 1)         // 34
    ins(jal,     ra, offset_to(main, 35, write_buf))   // 35
    ins(mvi,     r13, 42)                              // 36  s0 = 42
    ins(jal,     ra, offset_to(main, 37, use_saved))   // 37
    ins(mv,      a1, a5)                               // 38
    ins(jal,     ra, offset_to(main, 39, print_int))   // 39
    // write_buf("s0 kept by caller = ", symbol_size(m_s0) - 1)
    ins(lui,     a1, symbol_ptr_hi(m_s0))              // 40
    ins(ori,     a1, a1, symbol_ptr_lo(m_s0))          // 41
    ins(mvi,     a2, symbol_size(m_s0) - 1)            // 42
    ins(jal,     ra, offset_to(main, 43, write_buf))   // 43
    ins(mv,      a1, r13)                              // 44  s0 is still 42
    ins(jal,     ra, offset_to(main, 45, print_int))   // 45
    // write_buf("call via pointer  = ", symbol_size(m_ptr) - 1)
    ins(lui,     a1, symbol_ptr_hi(m_ptr))             // 46
    ins(ori,     a1, a1, symbol_ptr_lo(m_ptr))         // 47
    ins(mvi,     a2, symbol_size(m_ptr) - 1)           // 48
    ins(jal,     ra, offset_to(main, 49, write_buf))   // 49
    // a5 = (*fp)(10, 20, 30, 40), fp = &add4
    ins(lui,     r11, symbol_ptr_hi(add4))             // 50  t2 = &add4
    ins(ori,     r11, r11, symbol_ptr_lo(add4))        // 51
    ins(mvi,     a1, 10)                               // 52
    ins(mvi,     a2, 20)                               // 53
    ins(mvi,     a3, 30)                               // 54
    ins(mvi,     a4, 40)                               // 55
    ins(jalr,    ra, r11, 0)                           // 56  indirect call
    ins(mv,      a1, a5)                               // 57
    ins(jal,     ra, offset_to(main, 58, print_int))   // 58
    ins(mvi,     a1, 0)                                // 59  exit(0)
    ins(syscalli, SYS_exit)                            // 60
};

// clang-format on

int main() {
    // This example does not look at the command line; `setup_main_args` (see
    // hello_world.cpp) is what passes argc/argv to `main`.
    VM vm((volatile uint64_t *)SYMBOL_NAME(main));
    return vm.run();
}
