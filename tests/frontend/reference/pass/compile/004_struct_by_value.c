// Reference implementation of 004_struct_by_value.lsp, written in C.
#include <stdint.h>
#include <stdio.h>

typedef struct point_t {
    int32_t x;
    int32_t y;
} point_t;

typedef struct rect_t {
    point_t origin;
    point_t size;
} rect_t;

static int32_t area(rect_t r) { return r.size.x * r.size.y; }

static rect_t move(rect_t r, int32_t dx, int32_t dy) {
    r.origin.x += dx;
    r.origin.y += dy;
    return r;
}

int main(void) {
    rect_t r = {{1, 2}, {3, 4}};
    rect_t moved = move(r, 5, 6);
    int32_t total = area(r);
    total += moved.origin.x;
    total += moved.origin.y;
    printf("area = %d\n", (int)area(r));
    printf("origin.x = %d\n", (int)moved.origin.x);
    printf("origin.y = %d\n", (int)moved.origin.y);
    printf("total = %d\n", (int)total);
    return 0;
}
