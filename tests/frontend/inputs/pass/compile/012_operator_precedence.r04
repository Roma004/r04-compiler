// Purpose: Precedence and associativity of the binary operators.
//
// Every expression below is parenthesised in the reference implementation of
// the same program, so a difference between the two outputs is a difference
// between the tree this language promises and the one it builds.
//
// The language has no i/o of its own, so a program prints its result itself,
// with the `#syscall` macro, see 001_sum_loop.lsp.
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

void_t line(const int8_t * label, int32_t value) {
    puts(label);
    puti(value);
    putc('\n');
}

int32_t main() {
    // multiplication binds tighter than addition
    line("2 * 3 + 4 = ", 2 * 3 + 4);
    line("4 + 2 * 3 = ", 4 + 2 * 3);
    line("12 - 4 * 2 = ", 12 - 4 * 2);
    line("1 + 2 * 3 + 4 = ", 1 + 2 * 3 + 4);
    line("2 * 3 % 4 = ", 2 * 3 % 4);

    // the operators of the same precedence are left-associative
    line("10 - 2 - 3 = ", 10 - 2 - 3);
    line("7 - 2 + 1 = ", 7 - 2 + 1);
    line("100 / 10 / 2 = ", 100 / 10 / 2);
    line("16 >> 2 >> 1 = ", 16 >> 2 >> 1);

    // parentheses group the operands
    line("(2 + 3) * 4 = ", (2 + 3) * 4);

    // a shift binds looser than an addition
    line("1 + 2 << 3 = ", 1 + 2 << 3);

    // a comparison binds looser than an addition and a shift
    line("2 + 3 == 5 = ", 2 + 3 == 5);
    line("1 + 1 << 2 == 8 = ", 1 + 1 << 2 == 8);

    // a bitwise operator binds looser than a comparison
    line("6 & 3 | 8 = ", 6 & 3 | 8);
    line("1 << 2 | 1 = ", 1 << 2 | 1);
    return 0;
}
