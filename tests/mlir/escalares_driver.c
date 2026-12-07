// Llama a las fn de escalares.duna compiladas por el camino MLIR y las imprime.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
double menor_f(double, double), mayor_f(double, double);
uint8_t menor_u(uint8_t, uint8_t), mayor_u(uint8_t, uint8_t);
int64_t menor_i(int64_t, int64_t);
int main(void) {
    double nan = sqrt(-1.0);
    printf("%.17g %.17g %.17g %d %d %lld\n", menor_f(nan, 2.0), mayor_f(3.0, nan), menor_f(1.5, -2.5), menor_u(200, 100),
           mayor_u(200, 100), (long long)menor_i(-7, 3));
    return 0;
}
