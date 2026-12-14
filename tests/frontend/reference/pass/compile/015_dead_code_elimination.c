#include <stdio.h>

static int helper(int unused_param) {
    int dead_from_param = unused_param * 111;
    int dead_const = 222 + 333;
    (void)dead_from_param;
    (void)dead_const;
    return 42;
}

int main(void) {
    int dead_local = 12345;
    int dead_expr = 9999 + 8888;
    int never_initialized;
    (void)dead_local;
    (void)dead_expr;
    (void)never_initialized;

    int live = 7;
    int computed = live * 6;
    int used = helper(999);
    printf("computed=%d\n", computed);
    printf("used=%d\n", used);
    return 0;
}
