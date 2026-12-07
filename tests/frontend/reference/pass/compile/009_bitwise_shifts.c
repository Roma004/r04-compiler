// Reference implementation of 009_bitwise_shifts.lsp, written in C.
#include <stdint.h>
#include <stdio.h>

int main(void) {
    int32_t x = 0x0F0F;
    int32_t y = x << 4;
    int32_t z = y | x;
    int32_t w = z ^ 255;
    printf("x = %d\n", (int)x);
    printf("y = %d\n", (int)y);
    printf("z = %d\n", (int)z);
    printf("w = %d\n", (int)w);
    printf("result = %d\n", (int)((w >> 8) & 255));
    return 0;
}
