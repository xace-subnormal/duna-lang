// Llama a las fn de fold.duna compiladas por el camino MLIR y las imprime.
#include <stdint.h>
#include <stdio.h>
int64_t hash(int64_t), con_nombre(int64_t), etapas(int64_t), vacio(int64_t), anidado(int64_t);
double resta(int64_t);
int main(void) {
    printf("%lld %lld %lld %.17g %lld %lld\n", (long long)hash(100000), (long long)con_nombre(100000),
           (long long)etapas(50000), resta(1000), (long long)vacio(5), (long long)anidado(20000));
    return 0;
}
