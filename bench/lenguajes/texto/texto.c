#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(void) {
    size_t cap = 1 << 20, n = 0;
    char *s = malloc(cap);
    for (long i = 0; i < 3000000; i++) {
        if (n + 24 > cap) s = realloc(s, cap *= 2);
        if (i > 0) s[n++] = ',';
        n += (size_t)sprintf(s + n, "%ld", i);
    }
    long sietes = 0;
    for (size_t i = 0; i < n; i++) sietes += s[i] == '7';
    printf("%zu %ld\n", n, sietes);
    return 0;
}
