// Purpose: Bitwise operators and shifts on a 32-bit value.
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

int32_t main() {
    int32_t x = 0x0F0F;
    int32_t y = x << 4;
    int32_t z = y | x;
    int32_t w = z ^ 255;
    puts("x = ");
    puti(x);
    putc('\n');
    puts("y = ");
    puti(y);
    putc('\n');
    puts("z = ");
    puti(z);
    putc('\n');
    puts("w = ");
    puti(w);
    putc('\n');
    puts("result = ");
    puti((w >> 8) & 255);
    putc('\n');
    return 0;
}
