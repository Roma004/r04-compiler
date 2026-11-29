// Purpose: Arithmetic in a counting loop, including division and modulo.
//
// The language has no i/o of its own, so a program prints its result itself,
// with the `#syscall` macro: syscall 1 is the write of the target, its first
// argument is the descriptor of the standard output. Every program of this
// directory carries these three helpers for that reason.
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
    int32_t sum = 0;
    for (int32_t i = 1; i <= 10; i += 1) {
        sum += i;
    }
    int32_t rest = sum % 7;
    int32_t quotient = sum / 7;
    puts("sum = ");
    puti(sum);
    putc('\n');
    puts("rest = ");
    puti(rest);
    putc('\n');
    puts("quotient = ");
    puti(quotient);
    putc('\n');
    return 0;
}
