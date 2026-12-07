// Purpose: Indirect calls through a function pointer.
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

int32_t add(int32_t a, int32_t b) {
    return a + b;
}

int32_t sub(int32_t a, int32_t b) {
    return a - b;
}

int32_t apply(int32_t(int32_t, int32_t) * fn, int32_t a, int32_t b) {
    return (*fn)(a, b);
}

int32_t main() {
    int32_t(int32_t, int32_t) * op = &add;
    int32_t result = apply(op, 20, 22);
    op = &sub;
    int32_t direct = (*op)(50, 8);
    puts("apply = ");
    puti(result);
    putc('\n');
    puts("direct = ");
    puti(direct);
    putc('\n');
    puts("total = ");
    puti(result + direct);
    putc('\n');
    return 0;
}
