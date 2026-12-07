#include <stdio.h>
enum { ANCHO = 800, ALTO = 600, VUELTAS = 256 };
int main(void) {
    long total = 0;
    for (int y = 0; y < ALTO; y++)
        for (int x = 0; x < ANCHO; x++) {
            double cr = -2.0 + 3.0 * (double)x / (double)ANCHO, ci = -1.0 + 2.0 * (double)y / (double)ALTO;
            double zr = 0.0, zi = 0.0;
            int k = 0;
            while (k < VUELTAS && zr * zr + zi * zi <= 4.0) {
                double t = zr * zr - zi * zi + cr;
                zi = 2.0 * zr * zi + ci;
                zr = t;
                k++;
            }
            total += k;
        }
    printf("%ld\n", total);
    return 0;
}
