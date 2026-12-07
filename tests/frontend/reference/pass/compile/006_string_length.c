// Reference implementation of 006_string_length.lsp, written in C.
#include <stdint.h>
#include <stdio.h>

static int32_t length(const int8_t *s) {
    int32_t n = 0;
    for (int32_t i = 0; s[i] != 0; i += 1) {
        n += 1;
    }
    return n;
}

int main(void) {
    const int8_t *message = (const int8_t *)"hello, world";
    printf("%s\n", (const char *)message);
    printf("length = %d\n", (int)length(message));
    return 0;
}
