// Ordenar 10 millones de enteros y 1 millón de strings, con qsort.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int64_t azar(int64_t i) {
    uint64_t z = (uint64_t)i * 0x9E3779B97F4A7C15ull + 0x632BE59BD9B4E5Bull;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return (int64_t)(z ^ (z >> 31));
}

static int cmp_int(const void *a, const void *b) {
    int64_t x = *(const int64_t *)a, y = *(const int64_t *)b;
    return x < y ? -1 : x > y;
}

static int cmp_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

int main(void) {
    int64_t n = 10000000;
    int64_t *xs = malloc(n * sizeof *xs);
    for (int64_t i = 0; i < n; i++) xs[i] = azar(i);
    qsort(xs, n, sizeof *xs, cmp_int);
    printf("%lld %lld %lld\n", (long long)xs[0], (long long)xs[n / 2], (long long)xs[n - 1]);
    int64_t m = 1000000;
    char **ss = malloc(m * sizeof *ss);
    for (int64_t i = 0; i < m; i++) {
        char b[32];
        snprintf(b, sizeof b, "k%lld", (long long)((azar(i + n) & 0xFFFFFFFF) % 1000000000));
        ss[i] = strdup(b);
    }
    qsort(ss, m, sizeof *ss, cmp_str);
    printf("%s %s %s\n", ss[0], ss[m / 2], ss[m - 1]);
    return 0;
}
