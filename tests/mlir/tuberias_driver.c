// Llama a las fn de tuberias.duna compiladas por el camino MLIR y las imprime.
#include <stdint.h>
#include <stdio.h>
int64_t caso1(int64_t), caso2(int64_t), caso4(int64_t);
double caso3(int64_t), caso5(double, double);
int main(void) {
    printf("%lld %lld %.17g %lld %lld %.17g %.17g\n", (long long)caso1(1000000), (long long)caso2(100000), caso3(10000),
           (long long)caso4(1000), (long long)caso4(4), caso5(1.5, 4.0), caso5(3.0, 1.0));
    return 0;
}
