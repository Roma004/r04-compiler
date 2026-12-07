// Reference implementation of 003_array_sum.lsp, written in C.
#include <stdint.h>
#include <stdio.h>

static int32_t sum(const int32_t *values, int32_t count) {
    int32_t total = 0;
    for (int32_t i = 0; i < count; i += 1) {
        total += values[i];
    }
    return total;
}

int main(void) {
    int32_t values[6] = {3, 1, 4, 1, 5, 9};
    int32_t part[3] = {1, 2, 3};
    int32_t first = sum(&values[0], 6);
    int32_t second = sum(&part[0], 3);
    printf("values = %d\n", (int)first);
    printf("part = %d\n", (int)second);
    printf("total = %d\n", (int)(first + second));
    return 0;
}
