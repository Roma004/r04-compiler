// Reference implementation of 011_operator_precedence.lsp, written in C.
//
// Every expression is parenthesised explicitly, so that the reference does not
// depend on the precedence rules of C being the same as the precedence rules of
// the test language: the comparison shows whether the compiler builds the tree
// the language promises.
#include <stdint.h>
#include <stdio.h>

static void line(const char *label, int32_t value) {
    printf("%s%d\n", label, (int)value);
}

int main(void) {
    // multiplication binds tighter than addition
    line("2 * 3 + 4 = ", (2 * 3) + 4);
    line("4 + 2 * 3 = ", 4 + (2 * 3));
    line("12 - 4 * 2 = ", 12 - (4 * 2));
    line("1 + 2 * 3 + 4 = ", (1 + (2 * 3)) + 4);
    line("2 * 3 % 4 = ", (2 * 3) % 4);

    // the operators of the same precedence are left-associative
    line("10 - 2 - 3 = ", (10 - 2) - 3);
    line("7 - 2 + 1 = ", (7 - 2) + 1);
    line("100 / 10 / 2 = ", (100 / 10) / 2);
    line("16 >> 2 >> 1 = ", (16 >> 2) >> 1);

    // parentheses group the operands
    line("(2 + 3) * 4 = ", (2 + 3) * 4);

    // a shift binds looser than an addition
    line("1 + 2 << 3 = ", (1 + 2) << 3);

    // a comparison binds looser than an addition and a shift
    line("2 + 3 == 5 = ", (2 + 3) == 5);
    line("1 + 1 << 2 == 8 = ", ((1 + 1) << 2) == 8);

    // a bitwise operator binds looser than a comparison
    line("6 & 3 | 8 = ", (6 & 3) | 8);
    line("1 << 2 | 1 = ", (1 << 2) | 1);
    return 0;
}
