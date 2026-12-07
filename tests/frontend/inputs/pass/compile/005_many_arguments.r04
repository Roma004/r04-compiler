// Purpose: Arguments that do not fit into the argument registers.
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

int32_t weighted(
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

int32_t main() {
    puts("weighted = ");
    puti(weighted(1, 2, 3, 4, 5, 6, 7));
    putc('\n');
    return 0;
}
