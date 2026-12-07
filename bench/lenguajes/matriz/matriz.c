#include <stdio.h>
#include <stdlib.h>
enum { N = 300 };
int main(void) {
    double *a = malloc(sizeof(double) * N * N), *b = malloc(sizeof(double) * N * N), *c = malloc(sizeof(double) * N * N);
    for (long p = 0; p < N * N; p++) {
        a[p] = (double)((p / N) * (p % N) % 7 + 1) / 7.0;
        b[p] = (double)((p / N + 2 * (p % N)) % 5) / 5.0;
    }
    for (int i = 0; i < N; i++)
        for (int j = 0; j < N; j++) {
            double s = 0.0;
            for (int k = 0; k < N; k++) s += a[i * N + k] * b[k * N + j];
            c[i * N + j] = s;
        }
    double t = 0.0;
    for (long p = 0; p < N * N; p++) t += c[p];
    printf("%ld\n", (long)(t * 1000.0));
    return 0;
}
