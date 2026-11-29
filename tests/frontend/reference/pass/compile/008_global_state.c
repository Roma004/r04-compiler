// Reference implementation of 008_global_state.lsp, written in C.
#include <stdint.h>
#include <stdio.h>

static int32_t total;
static int32_t slots[2];

static void accumulate(int32_t value) {
    total += value;
    slots[0] += value * 2;
}

int main(void) {
    accumulate(3);
    accumulate(4);
    printf("total = %d\n", (int)total);
    printf("slots[0] = %d\n", (int)slots[0]);
    printf("sum = %d\n", (int)(total + slots[0]));
    return 0;
}
