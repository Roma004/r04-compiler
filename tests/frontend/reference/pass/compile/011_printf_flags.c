// Reference implementation of 011_printf_flags.r04, written in C.
#include <stdint.h>
#include <stdio.h>

int main(void) {
    printf("decimal = %d\n", (int)2024);
    printf("hex = %x\n", (unsigned)0xBEEF);
    printf("string = %s\n", "hello");
    printf("character = %c\n", 'Q');
    printf("%d%%\n", (int)100);
    return 0;
}
