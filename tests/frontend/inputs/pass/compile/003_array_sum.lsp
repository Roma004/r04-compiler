// Purpose: Array initializers, array-to-pointer decay and pointer indexing.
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

int32_t sum(const int32_t * values, int32_t count) {
    int32_t total = 0;
    for (int32_t i = 0; i < count; i += 1) {
        total += values[i];
    }
    return total;
}

int32_t main() {
    int32_t [6] values = [3, 1, 4, 1, 5, 9];
    int32_t [3] part = [1, 2, 3];
    int32_t first = sum(&values[0], 6);
    int32_t second = sum(&part[0], 3);
    puts("values = ");
    puti(first);
    putc('\n');
    puts("part = ");
    puti(second);
    putc('\n');
    puts("total = ");
    puti(first + second);
    putc('\n');
    return 0;
}
