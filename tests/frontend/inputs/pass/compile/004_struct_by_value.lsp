// Purpose: Nested structures passed and returned by value.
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

struct point_t {
    int32_t x;
    int32_t y;
};

struct rect_t {
    point_t origin;
    point_t size;
};

int32_t area(rect_t r) {
    return r.size.x * r.size.y;
}

rect_t move(rect_t r, int32_t dx, int32_t dy) {
    r.origin.x += dx;
    r.origin.y += dy;
    return r;
}

int32_t main() {
    rect_t r = [[1, 2], [3, 4]];
    rect_t moved = move(r, 5, 6);
    int32_t total = area(r);
    total += moved.origin.x;
    total += moved.origin.y;
    puts("area = ");
    puti(area(r));
    putc('\n');
    puts("origin.x = ");
    puti(moved.origin.x);
    putc('\n');
    puts("origin.y = ");
    puti(moved.origin.y);
    putc('\n');
    puts("total = ");
    puti(total);
    putc('\n');
    return 0;
}
