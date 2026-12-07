// Reference implementation of 013_global_initializers.r04, written in C.
//
// The language writes array dimensions from the innermost one, so the
// `int32_t [2][3]` of the test is the `int32_t [3][2]` of C.
#include <stdint.h>
#include <stdio.h>

static int32_t g_zero;
static int32_t g_literal = 7;
static int32_t g_expr = 2 * 3 + 1;
static int32_t g_negative = 0 - 5;
static uint32_t g_hex = 0x1F;
static uint64_t g_size = sizeof(int32_t);
static const int32_t g_limit = 100;

static int32_t g_arr[3] = {10, 20, 30};
static int32_t g_partial[4] = {1, 2};
static int32_t g_grid[3][2] = {{1, 2}, {3, 4}, {5, 6}};

struct pair_t {
    int32_t left;
    int32_t right;
};

static struct pair_t g_pair = {4, 5};
static struct pair_t g_partial_pair = {9};

int main(void) {
    printf("zero = %d\n", (int)g_zero);
    printf("literal = %d\n", (int)g_literal);
    printf("expr = %d\n", (int)g_expr);
    printf("negative = %d\n", (int)g_negative);
    printf("hex = %d\n", (int)g_hex);
    printf("size = %d\n", (int)g_size);
    printf("limit = %d\n", (int)g_limit);
    printf("arr[0] = %d\n", (int)g_arr[0]);
    printf("arr[1] = %d\n", (int)g_arr[1]);
    printf("arr[2] = %d\n", (int)g_arr[2]);
    printf("partial[0] = %d\n", (int)g_partial[0]);
    printf("partial[1] = %d\n", (int)g_partial[1]);
    printf("partial[2] = %d\n", (int)g_partial[2]);
    printf("partial[3] = %d\n", (int)g_partial[3]);
    printf("grid[0][0] = %d\n", (int)g_grid[0][0]);
    printf("grid[0][1] = %d\n", (int)g_grid[0][1]);
    printf("grid[1][0] = %d\n", (int)g_grid[1][0]);
    printf("grid[1][1] = %d\n", (int)g_grid[1][1]);
    printf("grid[2][0] = %d\n", (int)g_grid[2][0]);
    printf("grid[2][1] = %d\n", (int)g_grid[2][1]);
    printf("pair.left = %d\n", (int)g_pair.left);
    printf("pair.right = %d\n", (int)g_pair.right);
    printf("partial pair.left = %d\n", (int)g_partial_pair.left);
    printf("partial pair.right = %d\n", (int)g_partial_pair.right);
    return 0;
}
