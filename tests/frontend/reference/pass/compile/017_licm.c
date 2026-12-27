#include <stdio.h>

int main(void) {
    int a = 3;
    int b = 4;
    int c = 5;
    int sum = 0;

    for (int i = 0; i < 6; i++) {
        sum += ((a * b + c) * 2) + (i * 3 + a) + ((a * b) / c);
    }

    printf("%d\n", sum);
    return 0;
}
