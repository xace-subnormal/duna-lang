// duna_panic_empty como la del runtime (runtime/duna_rt.c), para los drivers del
// camino MLIR experimental: el mismo mensaje (en español) y el mismo código de salida.
#include <stdint.h>
#include <stdio.h>
#include <unistd.h>
void duna_panic_empty(int64_t line, const char *what) {
    fflush(stdout);
    fprintf(stderr, "\nerror en tiempo de ejecución: línea %lld: %s de un flujo vacío\n", (long long)line, what);
    _exit(101);
}
