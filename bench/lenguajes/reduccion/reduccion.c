#include <stdio.h>
int main(void) {
    long s = 0;
    for (long i = 0; i < 100000000; i++) s += i * 7919 % 1009;
    printf("%ld\n", s);
    return 0;
}
