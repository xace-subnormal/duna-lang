// Llama a las fn de vacio.duna compiladas por el camino MLIR: la segunda falla.
#include "panico.h"
int64_t menor(int64_t);
int main(void) {
    printf("%lld\n", (long long)menor(1000));
    printf("%lld\n", (long long)menor(50));
    return 0;
}
