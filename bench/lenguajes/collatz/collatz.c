#include <stdio.h>
int main(void) {
    long mejor = 0;
    for (long i = 1; i < 1000000; i++) {
        long n = i, k = 0;
        while (n != 1) { n = n % 2 == 0 ? n / 2 : 3 * n + 1; k++; }
        long clave = k * 1000000 + i;
        if (clave > mejor) mejor = clave;
    }
    printf("%ld %ld\n", mejor % 1000000, mejor / 1000000);
    return 0;
}
