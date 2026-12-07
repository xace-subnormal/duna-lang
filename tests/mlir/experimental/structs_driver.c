// Llama a las fn de structs.duna compiladas por el camino MLIR y las imprime. Los
// structs van por valor; en x86-64 y aarch64, { double, double } y { double, int64_t }
// pasan igual desde C que como agregados de LLVM.
#include "panico.h"
typedef struct { double x, y; } Vec2;
typedef struct { double masa; int64_t piezas; } Cuerpo;
double largo(Vec2), solo_y(double), tuberia(int64_t);
Vec2 escala(Vec2, double);
Cuerpo pesado(Cuerpo);
int64_t par(int64_t);
int main(void) {
    Vec2 e = escala((Vec2){1.5, -2.0}, 3.0);
    Cuerpo c = pesado((Cuerpo){2.5, 3});
    printf("%.17g %.17g %.17g %.17g %.17g %lld %lld %.17g\n", largo((Vec2){3.0, 4.0}), e.x, e.y, solo_y(5.0), c.masa,
           (long long)c.piezas, (long long)par(100000), tuberia(100000));
    return 0;
}
