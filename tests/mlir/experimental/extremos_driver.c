// Llama a las fn de extremos.duna compiladas por el camino MLIR y las imprime.
#include "panico.h"
int64_t menor(int64_t), mayor(int64_t), anidado(int64_t);
double menor_nan(int64_t), todo_nan(int64_t);
int main(void) {
    printf("%lld %lld %.17g %.17g %lld\n", (long long)menor(200000), (long long)mayor(1000), menor_nan(100000),
           todo_nan(10), (long long)anidado(20000));
    return 0;
}
