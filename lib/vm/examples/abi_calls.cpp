#include "vm/vm64_16.hpp"
#include <cstdint>

#pragma GCC optimize("-O0")

// Calling convention of this VM (the same one `syscall` follows):
//
//   arguments 1..4     r1..r4     (a1..a4)
//   arguments 5..6     r9, r10    (the two extra `syscall` argument registers)
//   arguments 7..      on the stack: [sp], [sp + 8], ... - the caller reserves
//                      the slots and releases them again after the call
//   return value       r5         (a5)
//   return address     r8         (ra), written by `jal` / `jalr`
//   stack pointer      r6         (sp), full-descending, kept 16-byte aligned
//   frame pointer      r7         (bp)
//
//   caller-saved       r1..r5, r8..r12 - a call may clobber them
//   callee-saved       r6, r7, r13..r15 - a callee must leave them unchanged
//
// A function returns with `jalr zero, ra, 0`. `jal rd, off` overwrites `ra`,
// so a function that calls another one has to save `ra` first (see
// `print_int`). The index in the second operand of `offset_to` is the index of
// the jumping instruction itself.
//
// The program prints:
//     add4(1,2,3,4)     = 10      <- four register arguments
//     add8(1..8)        = 36      <- six register + two stack arguments
//     use_saved()       = 600     <- the callee clobbers r13..r15, restores
//     them s0 kept by caller = 42      <- r13 of `main` survived all the calls
//     call via pointer  = 100     <- `jalr ra, rs, 0` through a function
//     pointer

// clang-format off

DATA uint8_t m_add4[]  = "add4(1,2,3,4)     = ";
DATA uint8_t m_add8[]  = "add8(1..8)        = ";
DATA uint8_t m_saved[] = "use_saved()       = ";
DATA uint8_t m_s0[]    = "s0 kept by caller = ";
DATA uint8_t m_ptr[]   = "call via pointer  = ";

TEXT_BEGIN

// write_buf(a1 = buffer, a2 = length) -> a5 = result of write()
// A leaf function: it calls nothing, so `ra` is used directly.
LABEL(write_buf)
    ins(mv,      a3, a2)                    //  0  arg3 = length
    ins(mv,      a2, a1)                    //  1  arg2 = buffer
    ins(mvi,     a1, 1)                     //  2  arg1 = stdout
    ins(syscalli, SYS_write)                //  3  a5 = write(...)
    ins(jalr,    zero, ra, 0)               //  4  return

// add4(a1, a2, a3, a4) -> a5 = a1 + a2 + a3 + a4
LABEL(add4)
    ins(add,     a5, a1, a2)                //  0
    ins(add,     a5, a5, a3)                //  1
    ins(add,     a5, a5, a4)                //  2
    ins(jalr,    zero, ra, 0)               //  3  return

// add8(a1, a2, a3, a4, r9, r10, [sp], [sp + 8]) -> a5 = sum of all eight
// Arguments 7 and 8 are not in registers: the caller reserved the two stack
// slots, so the callee only reads them and leaves `sp` alone.
LABEL(add8)
    ins(add,     a5, a1, a2)                //  0
    ins(add,     a5, a5, a3)                //  1
    ins(add,     a5, a5, a4)                //  2
    ins(add,     a5, a5, r9)                //  3  arg5
    ins(add,     a5, a5, r10)               //  4  arg6
    ins(ld,      r11, sp, 0)                //  5  arg7 lives on the stack
    ins(add,     a5, a5, r11)               //  6
    ins(ld,      r11, sp, 8)                //  7  arg8
    ins(add,     a5, a5, r11)               //  8
    ins(jalr,    zero, ra, 0)               //  9  return

// use_saved() -> a5 = 600
// It uses the callee-saved r13..r15, so it saves them and restores them
// before returning; the caller keeps whatever it had in them.
LABEL(use_saved)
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

// print_int(a1 = value): writes the signed decimal value followed by '\n'
// Not a leaf function: write_buf clobbers `ra`, so `ra` is saved in the frame.
// r9..r12 are used as temporaries - they are caller-saved.
LABEL(print_int)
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
    ins(mvi,     r12, 10)                   // 11  t3 = divisor
    ins(remu,    r9, a1, r12)               // 12  t0 = value % 10
    ins(divu,    a1, a1, r12)               // 13  value /= 10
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

LABEL(main)
    // write_buf("add4(1,2,3,4)     = ", 20)
    ins(lui,     a1, (uimm32)((uint64_t)m_add4 >> 32)) //  0
    ins(ori,     a1, a1, (uimm32)(uint64_t)m_add4)     //  1
    ins(mvi,     a2, sizeof m_add4 - 1)                //  2
    ins(jal,     ra, offset_to(main, 3, write_buf))    //  3
    // a5 = add4(1, 2, 3, 4) - four arguments in r1..r4
    ins(mvi,     a1, 1)                                //  4
    ins(mvi,     a2, 2)                                //  5
    ins(mvi,     a3, 3)                                //  6
    ins(mvi,     a4, 4)                                //  7
    ins(jal,     ra, offset_to(main, 8, add4))         //  8
    ins(mv,      a1, a5)                               //  9  arg1 = result
    ins(jal,     ra, offset_to(main, 10, print_int))   // 10
    // write_buf("add8(1..8)        = ", 20)
    ins(lui,     a1, (uimm32)((uint64_t)m_add8 >> 32)) // 11
    ins(ori,     a1, a1, (uimm32)(uint64_t)m_add8)     // 12
    ins(mvi,     a2, sizeof m_add8 - 1)                // 13
    ins(jal,     ra, offset_to(main, 14, write_buf))   // 14
    // a5 = add8(1, 2, 3, 4, 5, 6, [7, 8]) - args 7 and 8 go on the stack
    ins(mvi,     r11, 7)                               // 15
    ins(mvi,     r12, 8)                               // 16
    ins(addi,    sp, sp, -16)                          // 17  reserve two slots
    ins(sd,      sp, r11, 0)                           // 18  arg7
    ins(sd,      sp, r12, 8)                           // 19  arg8
    ins(mvi,     a1, 1)                                // 20
    ins(mvi,     a2, 2)                                // 21
    ins(mvi,     a3, 3)                                // 22
    ins(mvi,     a4, 4)                                // 23
    ins(mvi,     r9, 5)                                // 24  arg5
    ins(mvi,     r10, 6)                               // 25  arg6
    ins(jal,     ra, offset_to(main, 26, add8))        // 26
    ins(addi,    sp, sp, 16)                           // 27  caller pops the args
    ins(mv,      a1, a5)                               // 28
    ins(jal,     ra, offset_to(main, 29, print_int))   // 29
    // write_buf("use_saved()       = ", 20)
    ins(lui,     a1, (uimm32)((uint64_t)m_saved >> 32)) // 30
    ins(ori,     a1, a1, (uimm32)(uint64_t)m_saved)     // 31
    ins(mvi,     a2, sizeof m_saved - 1)                // 32
    ins(jal,     ra, offset_to(main, 33, write_buf))    // 33
    ins(mvi,     r13, 42)                               // 34  s0 = 42
    ins(jal,     ra, offset_to(main, 35, use_saved))    // 35
    ins(mv,      a1, a5)                                // 36
    ins(jal,     ra, offset_to(main, 37, print_int))    // 37
    // write_buf("s0 kept by caller = ", 20)
    ins(lui,     a1, (uimm32)((uint64_t)m_s0 >> 32))    // 38
    ins(ori,     a1, a1, (uimm32)(uint64_t)m_s0)        // 39
    ins(mvi,     a2, sizeof m_s0 - 1)                   // 40
    ins(jal,     ra, offset_to(main, 41, write_buf))    // 41
    ins(mv,      a1, r13)                               // 42  s0 is still 42
    ins(jal,     ra, offset_to(main, 43, print_int))    // 43
    // write_buf("call via pointer  = ", 20)
    ins(lui,     a1, (uimm32)((uint64_t)m_ptr >> 32))   // 44
    ins(ori,     a1, a1, (uimm32)(uint64_t)m_ptr)       // 45
    ins(mvi,     a2, sizeof m_ptr - 1)                  // 46
    ins(jal,     ra, offset_to(main, 47, write_buf))    // 47
    // a5 = (*fp)(10, 20, 30, 40), fp = &add4
    ins(lui,     r11, (uimm32)((uint64_t)_l_add4 >> 32)) // 48  t2 = &add4
    ins(ori,     r11, r11, (uimm32)(uint64_t)_l_add4)    // 49
    ins(mvi,     a1, 10)                                 // 50
    ins(mvi,     a2, 20)                                 // 51
    ins(mvi,     a3, 30)                                 // 52
    ins(mvi,     a4, 40)                                 // 53
    ins(jalr,    ra, r11, 0)                             // 54  indirect call
    ins(mv,      a1, a5)                                 // 55
    ins(jal,     ra, offset_to(main, 56, print_int))     // 56
    ins(mvi,     a1, 0)                                  // 57  exit(0)
    ins(syscalli, SYS_exit)                               // 58

TEXT_END;

// clang-format on

int main() {
    // This example does not look at the command line; `setup_main_args` (see
    // hello_world.cpp) is what passes argc/argv to `main`.
    VM vm((volatile uint64_t *)_l_main);
    return vm.run();
}
