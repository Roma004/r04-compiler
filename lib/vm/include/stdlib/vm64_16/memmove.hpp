#pragma once

#include "vm/vm64_16.hpp"

// void *memmove(void *dst, const void *src, uint64_t size)
//
// Copies forward when the destination starts below the source and backward
// otherwise, so overlapping ranges are handled.
//
// clang-format off
FUNCTION(memmove) {
    ins(mv,      a5, a1)              //  0  return value = dst
    ins(bnez,    a3, offset_ins(2))   //  1  size != 0 -> 3
    ins(jal,     zero, offset_ins(22)) // 2  -> 24
    ins(cmpltu,  r9, a1, a2)          //  3  dst < src?
    ins(bnez,    r9, offset_ins(12))  //  4  -> 16, forward
    ins(add,     r9, a1, a3)          //  5  r9 = dst + size
    ins(addi,    r9, r9, -1)          //  6  r9 = last dst byte
    ins(add,     r10, a2, a3)         //  7  r10 = src + size
    ins(addi,    r10, r10, -1)        //  8  r10 = last src byte
    ins(lb,      a4, r10, 0)          //  9  a4 = *src
    ins(sb,      r9, a4, 0)           // 10  *dst = a4
    ins(addi,    r9, r9, -1)          // 11  --dst
    ins(addi,    r10, r10, -1)        // 12  --src
    ins(addi,    a3, a3, -1)          // 13  --size
    ins(bnez,    a3, offset_ins(-5))  // 14  -> 9
    ins(jal,     zero, offset_ins(9)) // 15  -> 24
    ins(mv,      r9, a1)              // 16  r9 = dst
    ins(mv,      r10, a2)             // 17  r10 = src
    ins(lb,      a4, r10, 0)          // 18  a4 = *src
    ins(sb,      r9, a4, 0)           // 19  *dst = a4
    ins(addi,    r9, r9, 1)           // 20  ++dst
    ins(addi,    r10, r10, 1)         // 21  ++src
    ins(addi,    a3, a3, -1)          // 22  --size
    ins(bnez,    a3, offset_ins(-5))  // 23  -> 18
    ins(jalr,    zero, ra, 0)         // 24  return
};
// clang-format on
