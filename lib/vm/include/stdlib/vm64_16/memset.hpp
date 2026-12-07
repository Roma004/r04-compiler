#pragma once

#include "vm/vm64_16.hpp"

// void *memset(void *dst, int value, uint64_t size)
//
// The byte value is taken from the low eight bits of `a2`.
//
// clang-format off
FUNCTION(memset) {
    ins(mv,    a5, a1)          //  0  return value = dst
    ins(mv,    r9, a1)          //  1  r9 = dst
    ins(mv,    r10, a3)         //  2  r10 = size
    ins(bnez,  r10, offset_ins(2)) // 3  size != 0 -> 5
    ins(jal,   zero, offset_ins(5)) // 4  -> 9
    ins(sb,    r9, a2, 0)       //  5  *dst = value
    ins(addi,  r9, r9, 1)       //  6  ++dst
    ins(addi,  r10, r10, -1)    //  7  --size
    ins(bnez,  r10, offset_ins(-3)) // 8 -> 5
    ins(jalr,  zero, ra, 0)     //  9  return
};
// clang-format on
