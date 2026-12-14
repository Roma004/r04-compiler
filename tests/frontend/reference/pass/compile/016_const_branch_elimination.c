#include <stdio.h>

int main(void) {
    int flag = 5;
    if (flag != 0) {
        printf("flag=true\n");
    } else {
        int dead_array[3] = {7, 8, 9};
        int dead = 777 + 888;
        (void)dead_array;
        (void)dead;
        printf("flag=false\n");
    }

    if (0) {
        int dead2 = 1234 * 5678;
        (void)dead2;
        printf("never\n");
    } else {
        printf("zero=false\n");
    }

    int a = 2;
    int b = 3;
    if (a < b) {
        printf("cmp=true\n");
    } else {
        printf("cmp=false\n");
    }
    return 0;
}
