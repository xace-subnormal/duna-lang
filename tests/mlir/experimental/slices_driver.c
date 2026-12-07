// Llama a las fn de slices.duna compiladas por el camino MLIR y las imprime. Un
// slice de Duna es { puntero, largo }, que en C es este struct pasado por valor.
#include "panico.h"
typedef struct { const void *p; int64_t n; } Slice;
int64_t suma(Slice), chicos(Slice, int32_t), hash(Slice), vacia(Slice), rangos(Slice, int64_t);
double media(Slice), menor(Slice);
uint8_t mayor_byte(Slice);
int main(void) {
    static const int64_t a[] = {5, -3, 12, 8, 0, 41, -17, 6, 23, 9};
    static const double f[] = {1.5, -2.25, 3.0, 0.125, 9.75};
    static const int32_t c[] = {4, -9, 30, 2};
    static const uint8_t u[] = {3, 250, 7};
    Slice sa = {a, 10}, sf = {f, 5}, sc = {c, 4}, su = {u, 3}, nada = {0, 0};
    printf("%lld %.17g %lld %d\n", (long long)suma(sa), media(sf), (long long)chicos(sc, 5), mayor_byte(su));
    printf("%lld %.17g %lld %lld\n", (long long)hash(sa), menor(sf), (long long)vacia(nada), (long long)rangos(sa, 100000));
    return 0;
}
