// Reference implementation of 014_constant_propagation.r04, written in C.
//
// A program of the test language prints its result itself, so this reference
// prints the same text and the test runner compares the standard output of the
// two programs.
#include <stdint.h>
#include <stdio.h>

int main(void) {
    int32_t a = 2 + 3 * 4;
    int32_t b = a * 2;
    int32_t c = (b - a) / 7;

    int32_t acc = 0;
    for (int32_t i = 0; i < 4; i += 1) {
        acc = acc + c;
    }

    int32_t pick = 0;
    if (a == 14) {
        pick = c + 5;
    } else {
        pick = b - 21;
    }

    int32_t arr[4] = {10, 20, 30, 40};
    int32_t idx = 1 + 1;
    int32_t val = arr[idx];

    int32_t bits = (1 << 5) | 3;
    int32_t neg = -7 + 10;
    int32_t inv = ~0;
    int32_t nz = !0 + !1;

    printf("a=%d\n", (int)a);
    printf("b=%d\n", (int)b);
    printf("c=%d\n", (int)c);
    printf("acc=%d\n", (int)acc);
    printf("pick=%d\n", (int)pick);
    printf("val=%d\n", (int)val);
    printf("bits=%d\n", (int)bits);
    printf("neg=%d\n", (int)neg);
    printf("inv=%d\n", (int)inv);
    printf("nz=%d\n", (int)nz);
    return 0;
}
