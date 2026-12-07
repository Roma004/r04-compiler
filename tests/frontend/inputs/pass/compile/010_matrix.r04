// Purpose: Two-dimensional arrays and nested loops.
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
    int32_t [3][3] m = [[1, 2, 3], [4, 5, 6], [7, 8, 9]];
    int32_t total = 0;
    for (int32_t i = 0; i < 3; i += 1) {
        for (int32_t j = 0; j < 3; j += 1) {
            total += m[i][j];
        }
    }
    int32_t diagonal = 0;
    for (int32_t k = 0; k < 3; k += 1) {
        diagonal += m[k][k];
    }
    puts("total = ");
    puti(total);
    putc('\n');
    puts("diagonal = ");
    puti(diagonal);
    putc('\n');
    return 0;
}
