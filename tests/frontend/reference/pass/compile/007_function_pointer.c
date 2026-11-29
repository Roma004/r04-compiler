// Reference implementation of 007_function_pointer.lsp, written in C.
#include <stdint.h>
#include <stdio.h>

static int32_t add(int32_t a, int32_t b) { return a + b; }

static int32_t sub(int32_t a, int32_t b) { return a - b; }

static int32_t apply(int32_t (*fn)(int32_t, int32_t), int32_t a, int32_t b) {
    return (*fn)(a, b);
}

int main(void) {
    int32_t (*op)(int32_t, int32_t) = &add;
    int32_t result = apply(op, 20, 22);
    op = &sub;
    int32_t direct = (*op)(50, 8);
    printf("apply = %d\n", (int)result);
    printf("direct = %d\n", (int)direct);
    printf("total = %d\n", (int)(result + direct));
    return 0;
}
