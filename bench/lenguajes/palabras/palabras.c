// Un diccionario hecho a mano: direccionamiento abierto con las palabras copiadas.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct { char *clave; long cuenta; } Entrada;
static Entrada *tabla;
static size_t cap = 1024, usadas = 0;
static unsigned long hash(const char *s) {
    unsigned long h = 1469598103934665603ul;
    while (*s) h = (h ^ (unsigned char)*s++) * 1099511628211ul;
    return h;
}
static Entrada *buscar(Entrada *t, size_t c, const char *w) {
    size_t i = hash(w) & (c - 1);
    while (t[i].clave && strcmp(t[i].clave, w) != 0) i = (i + 1) & (c - 1);
    return &t[i];
}
static void sumar(const char *w) {
    if (2 * (usadas + 1) > cap) {
        Entrada *nueva = calloc(cap * 2, sizeof(Entrada));
        for (size_t i = 0; i < cap; i++)
            if (tabla[i].clave) *buscar(nueva, cap * 2, tabla[i].clave) = tabla[i];
        free(tabla);
        tabla = nueva;
        cap *= 2;
    }
    Entrada *e = buscar(tabla, cap, w);
    if (!e->clave) { e->clave = strdup(w); usadas++; }
    e->cuenta++;
}
int main(void) {
    tabla = calloc(cap, sizeof(Entrada));
    long x = 42;
    char w[32];
    for (int i = 0; i < 2000000; i++) {
        x = x * 48271 % 2147483647;
        snprintf(w, sizeof w, "w%ld", x % 50000);
        sumar(w);
    }
    long mayor = 0;
    for (size_t i = 0; i < cap; i++)
        if (tabla[i].clave && tabla[i].cuenta > mayor) mayor = tabla[i].cuenta;
    Entrada *e = buscar(tabla, cap, "w777");
    printf("%zu %ld %ld\n", usadas, mayor, e->clave ? e->cuenta : 0);
    return 0;
}
