// Reference implementation of 005_many_arguments.lsp, written in C.
#include <stdint.h>
#include <stdio.h>

static int32_t weighted(
    int32_t a, int32_t b, int32_t c, int32_t d, int32_t e, int32_t f,
    int32_t g
) {
    int32_t total = 0;
    total += a * 1;
    total += b * 2;
    total += c * 3;
    total += d * 4;
    total += e * 5;
    total += f * 6;
    total += g * 7;
    return total;
}

int main(void) {
    printf("weighted = %d\n", (int)weighted(1, 2, 3, 4, 5, 6, 7));
    return 0;
}
