#pragma once

#include "vm/vm64_16.hpp"

// void *memcpy(void *dst, const void *src, uint64_t size)
//
// clang-format off
FUNCTION(memcpy) {
    ins(mv,    a5, a1)              //  0  return value = dst
    ins(mv,    r9, a1)              //  1  r9 = dst
    ins(mv,    r10, a2)             //  2  r10 = src
    ins(mv,    r11, a3)             //  3  r11 = size
    ins(bnez,  r11, offset_ins(2))  //  4  size != 0 -> 6
    ins(jal,   zero, offset_ins(7)) //  5  -> 12
    ins(lb,    a4, r10, 0)          //  6  a4 = *src
    ins(sb,    r9, a4, 0)           //  7  *dst = a4
    ins(addi,  r9, r9, 1)           //  8  ++dst
    ins(addi,  r10, r10, 1)         //  9  ++src
    ins(addi,  r11, r11, -1)        // 10  --size
    ins(bnez,  r11, offset_ins(-5)) // 11  -> 6
    ins(jalr,  zero, ra, 0)         // 12  return
};
// clang-format on
