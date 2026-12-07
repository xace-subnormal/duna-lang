// Llama a las fn de fold_paralelo.duna compiladas por el camino MLIR y las imprime.
#include "panico.h"
typedef struct { const void *p; int64_t n; } Slice;
int64_t cuadrados(int64_t), producto(int64_t), menor(int64_t), derecha(int64_t), en_orden(int64_t), dos_usos(int64_t);
uint8_t mayor_byte(Slice, uint8_t);
double flotante(int64_t);
int main(void) {
    static const uint8_t u[] = {3, 250, 7};
    printf("%lld %lld %lld %lld %d\n", (long long)cuadrados(100000), (long long)producto(100000), (long long)menor(200000),
           (long long)derecha(100000), mayor_byte((Slice){u, 3}, 9));
    printf("%lld %lld %.17g\n", (long long)en_orden(100000), (long long)dos_usos(100000), flotante(100000));
    return 0;
}
