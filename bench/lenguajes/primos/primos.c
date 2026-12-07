#include <stdio.h>
static int es_primo(long n) {
    if (n < 2) return 0;
    if (n % 2 == 0) return n == 2;
    for (long d = 3; d * d <= n; d += 2)
        if (n % d == 0) return 0;
    return 1;
}
int main(void) {
    long c = 0;
    for (long n = 0; n < 3000000; n++) c += es_primo(n);
    printf("%ld\n", c);
    return 0;
}
