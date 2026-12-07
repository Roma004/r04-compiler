// Reference implementation of 010_matrix.lsp, written in C.
#include <stdint.h>
#include <stdio.h>

int main(void) {
    int32_t m[3][3] = {{1, 2, 3}, {4, 5, 6}, {7, 8, 9}};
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
    printf("total = %d\n", (int)total);
    printf("diagonal = %d\n", (int)diagonal);
    return 0;
}
