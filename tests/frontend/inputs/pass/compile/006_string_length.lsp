// Purpose: String literals from the data section and comparing characters.
// The `putc`/`puts`/`puti` helpers print the result through the `#syscall`
// macro, see 001_sum_loop.lsp.
void_t putc(int8_t ch) { #syscall(1, 1, (uint64_t)&ch, 1); }

void_t puts(const int8_t * text) {
    for (uint64_t i = 0uL; text[i] != 0; i += 1) { putc((int8_t)text[i]); }
}

void_t puti(int32_t value) {
    if (value < 0) {
        putc('-');
        value = 0 - value;
    }
    int8_t [24] digits;
    if (value == 0) {
        putc('0');
        return;
    }
    int32_t count = 0;
    for (; value != 0; value /= 10) {
        digits[count] = (int8_t)('0' + (value % 10));
        count += 1;
    }
    for (; count != 0; count -= 1) { putc(digits[count - 1]); }
}

int32_t length(const int8_t * s) {
    int32_t n = 0;
    for (int32_t i = 0; s[i] != 0; i += 1) {
        n += 1;
    }
    return n;
}

int32_t main() {
    const int8_t * message = "hello, world";
    puts(message);
    putc('\n');
    puts("length = ");
    puti(length(message));
    putc('\n');
    return 0;
}
