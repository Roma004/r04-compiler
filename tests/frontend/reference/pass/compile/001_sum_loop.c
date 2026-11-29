// Reference implementation of 001_sum_loop.lsp, written in C.
//
// A program of the test language prints its result itself, so this reference
// prints the same text and the test runner compares the standard output of the
// two programs.
#include <stdint.h>
#include <stdio.h>

int main(void) {
    int32_t sum = 0;
    for (int32_t i = 1; i <= 10; i += 1) {
        sum += i;
    }
    int32_t rest = sum % 7;
    int32_t quotient = sum / 7;
    printf("sum = %d\n", (int)sum);
    printf("rest = %d\n", (int)rest);
    printf("quotient = %d\n", (int)quotient);
    return 0;
}
