// Parte del runtime de Duna (se incluye en duna_rt.c, una sola unidad de compilación).
// Diccionarios (slices de entradas ordenadas por clave) y ordenar (radix y
// mergesort, en paralelo con slices grandes).

// ---------------------------------------------------------------- diccionarios
// Un diccionario [K: V] es un slice de entradas { key: K, value: V }, ordenado por
// clave y sin claves repetidas. La clave va al principio de cada entrada: un int64,
// un string (DunaStr) o una tupla de claves. kd la describe como en los archivos:
// i, s, (0:X,1:Y...) para una tupla, que se compara elemento por elemento, o
// <A(...)|B(...)> para un enum: primero la variante (en el orden en que se declaran)
// y, si es la misma, sus campos como en una tupla.

// El descriptor de la variante n de un enum: el '(' de sus campos.
static const char *enum_variant_desc(const char *kd, int64_t n) {
    const char *d = kd + 1;
    for (;;) {
        const char *v = strchr(d, '(');
        if (n-- == 0) return v;
        d = desc_skip(v) + 1;  // salta el '|'
    }
}

static int map_cmp(const void *a, const void *b, const char *kd) {
    kd = desc_ref(kd);
    if (*kd == '<') {
        int64_t x = *(const int64_t *)a, y = *(const int64_t *)b;
        if (x != y) return x < y ? -1 : 1;
        return map_cmp((const unsigned char *)a + 8, (const unsigned char *)b + 8, enum_variant_desc(kd, x));
    }
    if (*kd == 's') {
        const DunaStr *x = a, *y = b;
        int64_t c = duna_str_cmp(x->p, x->len, y->p, y->len);
        return c < 0 ? -1 : c > 0;
    }
    if (*kd == '(') {
        size_t off = 0;
        const char *f = kd + 1;
        while (*f != ')') {
            const char *fd = strchr(f, ':') + 1;
            size_t fs, fa;
            desc_layout(fd, &fs, &fa);
            off = (off + fa - 1) / fa * fa;
            int c = map_cmp((const unsigned char *)a + off, (const unsigned char *)b + off, fd);
            if (c) return c;
            off += fs;
            f = desc_skip(fd);
            if (*f == ',') f++;
        }
        return 0;
    }
    int64_t x = *(const int64_t *)a, y = *(const int64_t *)b;
    return x < y ? -1 : x > y;
}

// Posición de la clave, o -(lugar donde iría) - 1.
static int64_t map_search(const unsigned char *p, int64_t n, int64_t esz, const char *kd, const void *key) {
    int64_t lo = 0, hi = n;
    while (lo < hi) {
        int64_t mid = lo + (hi - lo) / 2;
        int c = map_cmp(p + mid * esz, key, kd);
        if (c == 0) return mid;
        if (c < 0) lo = mid + 1;
        else hi = mid;
    }
    return -lo - 1;
}

int64_t duna_map_find(const void *p, int64_t n, int64_t esz, const char *kd, const void *key) {
    int64_t i = map_search(p, n, esz, kd, key);
    return i < 0 ? -1 : i;
}

// Ordena por clave (estable) y deja la última de cada clave repetida. Trabaja
// sobre un buffer recién armado (un literal o un archivo leído).
void duna_map_sort(DunaSlice *m, int64_t esz, const char *kd) {
    unsigned char *p = m->p, *tmp = (unsigned char *)scratch_bytes(esz);
    int64_t n = m->len;
    for (int64_t i = 1; i < n; i++) {  // inserción: los literales son chicos y casi ordenados
        int64_t j = i;
        memcpy(tmp, p + i * esz, (size_t)esz);
        while (j > 0 && map_cmp(p + (j - 1) * esz, tmp, kd) > 0) {
            memcpy(p + j * esz, p + (j - 1) * esz, (size_t)esz);
            j--;
        }
        memcpy(p + j * esz, tmp, (size_t)esz);
    }
    int64_t w = 0;
    for (int64_t i = 0; i < n; i++) {
        if (w > 0 && map_cmp(p + (w - 1) * esz, p + i * esz, kd) == 0) w--;  // gana la última
        if (w != i) memcpy(p + w * esz, p + i * esz, (size_t)esz);
        w++;
    }
    m->len = w;
}

// Mezcla dos diccionarios ordenados en r (con lugar para an + bn): las entradas de b
// reemplazan o se agregan a las de a. Devuelve cuántas entradas quedaron.
static int64_t map_merge_into(unsigned char *r, const unsigned char *a, int64_t an, const unsigned char *b, int64_t bn,
                              int64_t esz, const char *kd) {
    int64_t i = 0, j = 0, k = 0;
    // Pocas entradas nuevas en un diccionario grande (m with [k: v]): cada una se ubica
    // con búsqueda binaria y lo de a que queda antes se copia de una vez. Comparar todo a
    // contra b costaría an comparaciones; así son unas bn * log2(an).
    int64_t lg = 1;
    while ((1ll << lg) <= an) lg++;
    if (bn * lg < an) {
        for (; j < bn; j++) {
            int64_t s = map_search(a + i * esz, an - i, esz, kd, b + j * esz);
            int64_t pos = s < 0 ? -s - 1 : s;  // cuántas de las que quedan van antes
            memcpy(r + k * esz, a + i * esz, (size_t)(pos * esz));
            k += pos;
            i += pos + (s >= 0);  // si la clave ya estaba, gana la de b
            memcpy(r + k++ * esz, b + j * esz, (size_t)esz);
        }
        memcpy(r + k * esz, a + i * esz, (size_t)((an - i) * esz));
        return k + an - i;
    }
    while (i < an || j < bn) {
        int c = i == an ? 1 : j == bn ? -1 : map_cmp(a + i * esz, b + j * esz, kd);
        if (c < 0) memcpy(r + k * esz, a + i++ * esz, (size_t)esz);
        else {
            if (c == 0) i++;
            memcpy(r + k * esz, b + j++ * esz, (size_t)esz);
        }
        k++;
    }
    return k;
}

// a with b: las entradas de b reemplazan o se agregan a las de a. Los dos están
// ordenados; el resultado es nuevo.
void duna_map_merge(DunaSlice *o, const void *ap, int64_t an, const void *bp, int64_t bn, int64_t esz, const char *kd) {
    unsigned char *r = duna_alloc(0, (an + bn) * esz);
    o->len = map_merge_into(r, ap, an, bp, bn, esz, kd);
    o->p = r;
}

// m with b dentro de un fold cuyo acumulador es m (el compilador comprobó que la
// función del fold no deja escapar m). *own es el buffer que este fold reservó y *cap
// su capacidad: solo ese buffer se modifica en su lugar, porque nadie más lo ve. Si m
// es otro (el valor inicial, que puede estar compartido, u otro diccionario que la
// función devolvió), se copia a un buffer nuevo con lugar de sobra, que pasa a ser el
// del fold. Así una clave que ya está se actualiza sin copiar nada y una nueva mueve
// solo la cola; antes cada vuelta copiaba el diccionario entero.
// Un fold que arma un diccionario sin dejarlo escapar (CG::foldEnLugar) lo modifica en
// su lugar. Mientras dura el fold, el buffer propio guarda las entradas en el orden en
// que llegan, con un índice hash al lado: agregar o actualizar una clave cuesta O(1). La
// función del fold solo lee el acumulador con m[k], contains(m, k) y len(m), que pasan
// por duna_map_owned_find, y al terminar duna_map_owned_end lo ordena por clave: lo que
// se ve afuera es el diccionario ordenado de siempre.
typedef struct {
    unsigned char *own;  // el buffer del fold (o NULL)
    int64_t cap;         // entradas que caben en own
    int64_t *idx;        // índice hash: posición + 1 de cada entrada (0: libre)
    int64_t icap;        // tamaño del índice (potencia de 2), o 0 sin índice
    int64_t n;           // entradas en el índice
    int64_t desordenado; // own ya no está ordenado por clave
} MapPropio;

static uint64_t map_hash(const void *k, const char *kd) {
    kd = desc_ref(kd);
    if (*kd == '<') {  // un enum: la variante y sus campos
        int64_t tag = *(const int64_t *)k;
        uint64_t h = map_hash((const unsigned char *)k + 8, enum_variant_desc(kd, tag));
        return (h ^ (uint64_t)tag) * 0x9e3779b97f4a7c15ull;
    }
    if (*kd == 's') {
        const DunaStr *s = k;
        uint64_t h = 1469598103934665603ull;
        for (int64_t i = 0; i < s->len; i++) h = (h ^ (unsigned char)s->p[i]) * 1099511628211ull;
        return h ^ (h >> 29);
    }
    if (*kd == '(') {
        uint64_t h = 0x9e3779b97f4a7c15ull;
        size_t off = 0;
        const char *f = kd + 1;
        while (*f != ')') {
            const char *fd = strchr(f, ':') + 1;
            size_t fs, fa;
            desc_layout(fd, &fs, &fa);
            off = (off + fa - 1) / fa * fa;
            h = (h ^ map_hash((const unsigned char *)k + off, fd)) * 0xbf58476d1ce4e5b9ull;
            off += fs;
            f = desc_skip(fd);
            if (*f == ',') f++;
        }
        return h ^ (h >> 31);
    }
    uint64_t x = (uint64_t) * (const int64_t *)k;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
    return x ^ (x >> 31);
}

// La ranura del índice donde está la clave, o la libre donde iría.
static int64_t propio_ranura(const MapPropio *st, int64_t esz, const char *kd, const void *key) {
    uint64_t m = (uint64_t)st->icap - 1, h = map_hash(key, kd) & m;
    while (st->idx[h] && map_cmp(st->own + (st->idx[h] - 1) * esz, key, kd) != 0) h = (h + 1) & m;
    return (int64_t)h;
}

// Arma (o agranda) el índice para que entren n entradas con carga de a lo sumo 1/2.
static void propio_indice(MapPropio *st, int64_t n, int64_t esz, const char *kd) {
    if (st->icap && 2 * n <= st->icap) return;
    int64_t c = 16;
    while (c < 2 * n) c *= 2;
    st->idx = duna_alloc(0, c * (int64_t)sizeof(int64_t));
    memset(st->idx, 0, (size_t)c * sizeof(int64_t));
    st->icap = c;
    for (int64_t i = 0; i < st->n; i++) st->idx[propio_ranura(st, esz, kd, st->own + i * esz)] = i + 1;
}

void duna_map_merge_owned(DunaSlice *o, void *ap, int64_t an, const void *bp, int64_t bn, int64_t esz, const char *kd,
                          MapPropio *st) {
    unsigned char *a = ap;
    const unsigned char *b = bp;
    if (a && a == st->own) {
        if (an + bn > st->cap) {  // puede que todas sean nuevas: se agranda al doble
            int64_t nc = an + bn > 2 * st->cap ? an + bn : 2 * st->cap;
            unsigned char *r = duna_alloc(0, nc * esz);
            memcpy(r, a, (size_t)(an * esz));
            st->own = a = r;
            st->cap = nc;
        }
        st->n = an;
        propio_indice(st, an + bn, esz, kd);
        int64_t n = an;
        for (int64_t j = 0; j < bn; j++) {
            const unsigned char *e = b + j * esz;
            int64_t h = propio_ranura(st, esz, kd, e);
            if (st->idx[h]) {
                memcpy(a + (st->idx[h] - 1) * esz, e, (size_t)esz);
                continue;
            }
            memcpy(a + n * esz, e, (size_t)esz);
            st->idx[h] = ++n;
            st->desordenado = 1;
        }
        st->n = n;
        o->p = a;
        o->len = n;
        return;
    }
    // Lo primero (o un diccionario que vino de otro lado): uno nuevo, ordenado, propio.
    int64_t nc = 2 * (an + bn) > 8 ? 2 * (an + bn) : 8;
    unsigned char *r = duna_alloc(0, nc * esz);
    o->len = map_merge_into(r, a, an, b, bn, esz, kd);
    o->p = r;
    st->own = r;
    st->cap = nc;
    st->idx = NULL;
    st->icap = 0;
    st->n = o->len;
    st->desordenado = 0;
}

// m[k] y contains(m, k) dentro del fold: con el índice si m es el buffer desordenado.
int64_t duna_map_owned_find(const MapPropio *st, const void *p, int64_t n, int64_t esz, const char *kd,
                            const void *key) {
    if (p && p == st->own && st->desordenado) {
        int64_t h = propio_ranura(st, esz, kd, key);
        return st->idx[h] ? st->idx[h] - 1 : -1;
    }
    return duna_map_find(p, n, esz, kd, key);
}

// Al terminar el fold: si el resultado es el buffer desordenado, se ordena por clave
// (las claves no se repiten: el índice lo asegura).
void duna_map_owned_end(DunaSlice *o, void *p, int64_t n, int64_t esz, const char *kd, const MapPropio *st) {
    o->p = p;
    o->len = n;
    if (!p || p != st->own || !st->desordenado || n < 2) return;
    unsigned char *x = p, *tmp = duna_alloc(0, n * esz);
    for (int64_t w = 1; w < n; w *= 2) {  // mergesort de abajo arriba
        for (int64_t lo = 0; lo < n - w; lo += 2 * w) {
            int64_t mid = lo + w, hi = lo + 2 * w < n ? lo + 2 * w : n, i = lo, j = mid, k = lo;
            if (map_cmp(x + (mid - 1) * esz, x + mid * esz, kd) <= 0) continue;  // ya en orden
            while (i < mid && j < hi) {
                const unsigned char *s = map_cmp(x + i * esz, x + j * esz, kd) <= 0 ? x + i++ * esz : x + j++ * esz;
                memcpy(tmp + k++ * esz, s, (size_t)esz);
            }
            memcpy(tmp + k * esz, x + i * esz, (size_t)((mid - i) * esz));
            k += mid - i;
            memcpy(tmp + k * esz, x + j * esz, (size_t)((hi - j) * esz));
            memcpy(x + lo * esz, tmp + lo * esz, (size_t)((hi - lo) * esz));
        }
    }
}

void duna_map_remove(DunaSlice *o, void *p, int64_t n, int64_t esz, const char *kd, const void *key) {
    int64_t i = map_search(p, n, esz, kd, key);
    o->p = p;
    o->len = n;
    if (i < 0) return;
    unsigned char *r = duna_alloc(0, (n - 1) * esz);
    memcpy(r, p, (size_t)(i * esz));
    memcpy(r + i * esz, (unsigned char *)p + (i + 1) * esz, (size_t)((n - i - 1) * esz));
    o->p = r;
    o->len = n - 1;
}

// keys(m) y values(m): una columna de las entradas, como slice nuevo.
void duna_map_column(DunaSlice *o, const void *p, int64_t n, int64_t esz, int64_t off, int64_t fsz) {
    unsigned char *r = duna_alloc(0, n * fsz);
    for (int64_t i = 0; i < n; i++) memcpy(r + i * fsz, (const unsigned char *)p + i * esz + off, (size_t)fsz);
    o->p = n ? r : NULL;
    o->len = n;
}

// Escribe una clave como en Duna: 3, "pan" o (1, "a").
static void key_text(Buf *b, const char *kd, const unsigned char *k) {
    char t[32];
    kd = desc_ref(kd);
    if (*kd == '<') {  // Circulo(2) o Vacio: el nombre de la variante y sus campos
        const char *v = enum_variant_desc(kd, *(const int64_t *)k);
        const char *nom = v;
        while (nom > kd + 1 && nom[-1] != '|' && nom[-1] != '<') nom--;
        buf_add(b, nom, (size_t)(v - nom));
        if (v[1] != ')') key_text(b, v, k + 8);
        return;
    }
    if (*kd == 's') {
        const DunaStr *s = (const DunaStr *)k;
        buf_add(b, "\"", 1);
        buf_add(b, s->p, (size_t)(s->len > 60 ? 60 : s->len));
        buf_add(b, "\"", 1);
    } else if (*kd == '(') {
        size_t off = 0;
        const char *f = kd + 1;
        buf_add(b, "(", 1);
        while (*f != ')') {
            const char *fd = strchr(f, ':') + 1;
            size_t fs, fa;
            desc_layout(fd, &fs, &fa);
            off = (off + fa - 1) / fa * fa;
            if (f != kd + 1) buf_add(b, ", ", 2);
            key_text(b, fd, k + off);
            off += fs;
            f = desc_skip(fd);
            if (*f == ',') f++;
        }
        buf_add(b, ")", 1);
    } else {
        int n = snprintf(t, sizeof t, "%lld", (long long)*(const int64_t *)k);
        buf_add(b, t, (size_t)n);
    }
}

// El error de m[k] cuando la clave no está.
void *duna_map_missing(const void *key, const char *kd, int64_t line) {
    Buf b = {0};
    key_text(&b, kd, key);
    char m[300];
    int k = snprintf(m, sizeof m, M("no hay %.*s en el diccionario"), (int)(b.len > 200 ? 200 : b.len), b.p);
    free(b.p);
    if (k < 0) k = 0;
    if ((size_t)k >= sizeof m) k = sizeof m - 1;
    char *d = scratch_bytes(k);
    memcpy(d, m, (size_t)k);
    return duna_make_err(d, k, line);
}

// ---------------------------------------------------------------- ordenar
// sort, sort_desc, sort_by, unique, group_by, min_by y max_by. Todos estables. Las
// claves (los elementos mismos, o lo que da la función) se describen con kd como en
// los archivos: números, bool, string, enums o tuplas de ellos.
//
// - Claves de un número: se vuelven un uint64 que se ordena igual (el signo, al revés;
//   los float, por su patrón de bits, con NaN al final) y se ordenan por radix (LSD,
//   de a 8 bits, sin comparar), repartido entre hilos: cada hilo cuenta y reparte su
//   tramo. Las pasadas en las que todos tienen el mismo byte se saltan.
// - Strings y tuplas: mergesort de registros { prefijo, índice }: el prefijo son los
//   primeros 8 bytes del string (en orden de memcmp), así casi todas las comparaciones
//   no van a la memoria del texto. Cada hilo ordena un tramo y los tramos se mezclan
//   por rondas, cada mezcla partida en pedazos iguales (por rango compartido).
// El empate lo decide el índice original: eso hace estable cualquier mezcla.

typedef struct {
    uint64_t k;
    int64_t i;
} OrdReg;

static int orden_cmp(const unsigned char *a, const unsigned char *b, const char *kd);

static int orden_f64(double x, double y) {
    bool nx = x != x, ny = y != y;
    if (nx || ny) return nx && ny ? 0 : nx ? 1 : -1;  // NaN al final
    return x < y ? -1 : x > y;
}

static int orden_cmp(const unsigned char *a, const unsigned char *b, const char *kd) {
    kd = desc_ref(kd);
    switch (*kd) {
        case 'i': {
            int64_t x, y;
            memcpy(&x, a, 8), memcpy(&y, b, 8);
            return x < y ? -1 : x > y;
        }
        case 'w': {
            int32_t x, y;
            memcpy(&x, a, 4), memcpy(&y, b, 4);
            return x < y ? -1 : x > y;
        }
        case 'u':
        case 'b': return *a < *b ? -1 : *a > *b;
        case 'f': {
            double x, y;
            memcpy(&x, a, 8), memcpy(&y, b, 8);
            return orden_f64(x, y);
        }
        case 'g': {
            float x, y;
            memcpy(&x, a, 4), memcpy(&y, b, 4);
            return orden_f64(x, y);
        }
        case 's': {
            const DunaStr *x = (const DunaStr *)a, *y = (const DunaStr *)b;
            int64_t c = duna_str_cmp(x->p, x->len, y->p, y->len);
            return c < 0 ? -1 : c > 0;
        }
        case '[': {  // un slice: elemento por elemento; si uno es prefijo del otro, va primero
            const DunaSlice *x = (const DunaSlice *)a, *y = (const DunaSlice *)b;
            size_t es, ea;
            desc_layout(kd + 1, &es, &ea);
            int64_t n = x->len < y->len ? x->len : y->len;
            for (int64_t i = 0; i < n; i++) {
                int c = orden_cmp((const unsigned char *)x->p + i * es, (const unsigned char *)y->p + i * es, kd + 1);
                if (c) return c;
            }
            return x->len < y->len ? -1 : x->len > y->len;
        }
        case '<': {  // un enum: la variante y, si es la misma, sus campos
            int64_t x, y;
            memcpy(&x, a, 8), memcpy(&y, b, 8);
            if (x != y) return x < y ? -1 : 1;
            return orden_cmp(a + 8, b + 8, enum_variant_desc(kd, x));
        }
        case '(': {
            size_t off = 0;
            const char *f = kd + 1;
            while (*f != ')') {
                const char *fd = strchr(f, ':') + 1;
                size_t fs, fa;
                desc_layout(fd, &fs, &fa);
                off = (off + fa - 1) / fa * fa;
                int c = orden_cmp(a + off, b + off, fd);
                if (c) return c;
                off += fs;
                f = desc_skip(fd);
                if (*f == ',') f++;
            }
            return 0;
        }
    }
    return 0;
}

// La clave de un número como uint64 con el mismo orden.
static uint64_t orden_f64_bits(double d) {
    uint64_t u;
    if (d != d) return UINT64_MAX;  // NaN: al final, todos iguales
    if (d == 0) d = 0;              // -0 y 0 son iguales
    memcpy(&u, &d, 8);
    return u >> 63 ? ~u : u | (1ull << 63);
}

static bool orden_numero(const char *kd) { return strchr("iwubfg", *kd) && kd[1] == 0; }

static uint64_t orden_clave(const unsigned char *p, const char *kd) {
    switch (*kd) {
        case 'i': {
            int64_t x;
            memcpy(&x, p, 8);
            return (uint64_t)x ^ (1ull << 63);
        }
        case 'w': {
            int32_t x;
            memcpy(&x, p, 4);
            return (uint64_t)(int64_t)x ^ (1ull << 63);
        }
        case 'u':
        case 'b': return *p;
        case 'f': {
            double x;
            memcpy(&x, p, 8);
            return orden_f64_bits(x);
        }
        case 'g': {
            float x;
            memcpy(&x, p, 4);
            return orden_f64_bits(x);
        }
    }
    return 0;
}

// Los primeros 8 bytes de un string, en orden de memcmp (big endian, con ceros).
static uint64_t orden_prefijo(const DunaStr *s) {
    unsigned char b[8] = {0};
    memcpy(b, s->p, (size_t)(s->len < 8 ? s->len : 8));
    uint64_t k = 0;
    for (int i = 0; i < 8; i++) k = k << 8 | b[i];
    return k;
}

// Con menos elementos que esto, en un solo hilo.
#define ORDEN_PAR_MIN 50000

// ---- radix

typedef struct {
    void *src, *dst;
    int64_t n, esz;  // esz: 8 (solo claves) o 16 (OrdReg)
    int bloques, byte;
    int64_t (*cuenta)[256];  // [bloque][dígito]
} Radix;

static void radix_rango(const Radix *R, int b, int64_t *lo, int64_t *hi) {
    *lo = R->n * b / R->bloques;
    *hi = R->n * (b + 1) / R->bloques;
}

static void radix_contar(void *ctx, int64_t t0, int64_t t1) {
    Radix *R = ctx;
    for (int64_t b = t0; b < t1; b++) {
        int64_t lo, hi, *c = R->cuenta[b];
        radix_rango(R, (int)b, &lo, &hi);
        memset(c, 0, 256 * sizeof(int64_t));
        int sh = R->byte * 8;
        if (R->esz == 8) {
            const uint64_t *s = R->src;
            for (int64_t i = lo; i < hi; i++) c[(s[i] >> sh) & 255]++;
        } else {
            const OrdReg *s = R->src;
            for (int64_t i = lo; i < hi; i++) c[(s[i].k >> sh) & 255]++;
        }
    }
}

static void radix_repartir(void *ctx, int64_t t0, int64_t t1) {
    Radix *R = ctx;
    for (int64_t b = t0; b < t1; b++) {
        int64_t lo, hi, *c = R->cuenta[b];  // ya son las posiciones de salida
        radix_rango(R, (int)b, &lo, &hi);
        int sh = R->byte * 8;
        if (R->esz == 8) {
            const uint64_t *s = R->src;
            uint64_t *d = R->dst;
            for (int64_t i = lo; i < hi; i++) d[c[(s[i] >> sh) & 255]++] = s[i];
        } else {
            const OrdReg *s = R->src;
            OrdReg *d = R->dst;
            for (int64_t i = lo; i < hi; i++) d[c[(s[i].k >> sh) & 255]++] = s[i];
        }
    }
}

// Ordena a (n claves uint64 o OrdReg) por radix; tmp es del mismo tamaño. Devuelve
// dónde quedó el resultado (a o tmp).
static void *radix(void *a, void *tmp, int64_t n, int64_t esz) {
    Radix R = {a, tmp, n, esz, 1, 0, NULL};
    int hilos = n >= ORDEN_PAR_MIN ? par_threads() : 1;
    R.bloques = hilos > 1 ? hilos * 2 : 1;
    R.cuenta = malloc(sizeof(int64_t[256]) * (size_t)R.bloques);
    for (R.byte = 0; R.byte < 8; R.byte++) {
        if (R.bloques > 1) par_tasks(radix_contar, &R, R.bloques);
        else radix_contar(&R, 0, 1);
        // ¿Todos con el mismo byte? Entonces esta pasada no cambia nada.
        bool igual = false;
        for (int d = 0; d < 256 && !igual; d++) {
            int64_t t = 0;
            for (int b = 0; b < R.bloques; b++) t += R.cuenta[b][d];
            if (t == n) igual = true;
            if (t) break;
        }
        if (igual) continue;
        int64_t pos = 0;
        for (int d = 0; d < 256; d++)
            for (int b = 0; b < R.bloques; b++) {
                int64_t c = R.cuenta[b][d];
                R.cuenta[b][d] = pos;
                pos += c;
            }
        if (R.bloques > 1) par_tasks(radix_repartir, &R, R.bloques);
        else radix_repartir(&R, 0, 1);
        void *t = R.src;
        R.src = R.dst;
        R.dst = t;
    }
    free(R.cuenta);
    return R.src;
}

// ---- mergesort por comparación (strings y tuplas)

typedef struct {
    const unsigned char *claves;
    int64_t ksz;
    const char *kd;
    bool texto, desc;
} OrdCmp;

static inline bool orden_antes(const OrdCmp *C, const OrdReg *x, const OrdReg *y) {
    int c;
    if (C->texto && x->k != y->k) c = x->k < y->k ? -1 : 1;
    else c = orden_cmp(C->claves + x->i * C->ksz, C->claves + y->i * C->ksz, C->kd);
    if (C->desc) c = -c;
    return c < 0 || (c == 0 && x->i < y->i);
}

static void mezclar(const OrdCmp *C, const OrdReg *a, int64_t na, const OrdReg *b, int64_t nb, OrdReg *d) {
    int64_t i = 0, j = 0, k = 0;
    while (i < na && j < nb) d[k++] = orden_antes(C, &b[j], &a[i]) ? b[j++] : a[i++];
    while (i < na) d[k++] = a[i++];
    while (j < nb) d[k++] = b[j++];
}

// Ordena a[0..n) con tmp; el resultado queda en a.
static void mergesort_tramo(const OrdCmp *C, OrdReg *a, OrdReg *tmp, int64_t n) {
    const int64_t R = 24;
    for (int64_t lo = 0; lo < n; lo += R) {  // inserción en tramos chicos
        int64_t hi = lo + R < n ? lo + R : n;
        for (int64_t i = lo + 1; i < hi; i++) {
            OrdReg x = a[i];
            int64_t j = i;
            while (j > lo && orden_antes(C, &x, &a[j - 1])) a[j] = a[j - 1], j--;
            a[j] = x;
        }
    }
    OrdReg *src = a, *dst = tmp;
    for (int64_t w = R; w < n; w *= 2) {
        for (int64_t lo = 0; lo < n; lo += 2 * w) {
            int64_t m = lo + w < n ? lo + w : n, hi = lo + 2 * w < n ? lo + 2 * w : n;
            mezclar(C, src + lo, m - lo, src + m, hi - m, dst + lo);
        }
        OrdReg *t = src;
        src = dst;
        dst = t;
    }
    if (src != a) memcpy(a, src, (size_t)n * sizeof(OrdReg));
}

// Cuántos de los primeros k de la mezcla de a y b vienen de a.
static int64_t mezcla_corte(const OrdCmp *C, const OrdReg *a, int64_t na, const OrdReg *b, int64_t nb, int64_t k) {
    int64_t lo = k > nb ? k - nb : 0, hi = k < na ? k : na;
    while (lo < hi) {
        int64_t i = lo + (hi - lo) / 2;  // ¿a[i] va antes que b[k - i - 1]?
        if (orden_antes(C, &a[i], &b[k - i - 1])) lo = i + 1;
        else hi = i;
    }
    return lo;
}

typedef struct {
    const OrdCmp *C;
    OrdReg *a, *tmp;
    int64_t n, tramos, ancho, pedazo;
    int64_t (*tareas)[2];  // ronda de mezcla: [inicio del par, inicio del pedazo]
} OrdPar;

static void orden_tramos(void *ctx, int64_t t0, int64_t t1) {
    OrdPar *P = ctx;
    for (int64_t t = t0; t < t1; t++) {
        int64_t lo = P->ancho * t, hi = lo + P->ancho < P->n ? lo + P->ancho : P->n;
        if (lo < hi) mergesort_tramo(P->C, P->a + lo, P->tmp + lo, hi - lo);
    }
}

static void orden_mezclas(void *ctx, int64_t t0, int64_t t1) {
    OrdPar *P = ctx;
    for (int64_t t = t0; t < t1; t++) {
        int64_t lo = P->tareas[t][0], k0 = P->tareas[t][1];
        int64_t m = lo + P->ancho < P->n ? lo + P->ancho : P->n, hi = lo + 2 * P->ancho < P->n ? lo + 2 * P->ancho : P->n;
        int64_t k1 = k0 + P->pedazo < hi - lo ? k0 + P->pedazo : hi - lo;
        const OrdReg *A = P->a + lo, *B = P->a + m;
        int64_t na = m - lo, nb = hi - m;
        int64_t i0 = mezcla_corte(P->C, A, na, B, nb, k0), i1 = mezcla_corte(P->C, A, na, B, nb, k1);
        mezclar(P->C, A + i0, i1 - i0, B + (k0 - i0), (k1 - i1) - (k0 - i0), P->tmp + lo + k0);
    }
}

// Ordena n registros con el comparador C (a y tmp de n). Devuelve dónde quedó el
// resultado (a o tmp).
static OrdReg *orden_comparando(const OrdCmp *C, OrdReg *a, OrdReg *tmp, int64_t n) {
    int hilos = n >= ORDEN_PAR_MIN ? par_threads() : 1;
    if (hilos <= 1) {
        mergesort_tramo(C, a, tmp, n);
        return a;
    }
    OrdPar P = {C, a, tmp, n, hilos, 0, 0, NULL};
    P.ancho = (n + hilos - 1) / hilos;
    par_tasks(orden_tramos, &P, hilos);
    // Rondas: los tramos ordenados se mezclan de a pares; cada mezcla, en pedazos de
    // salida del mismo tamaño, para que todos los hilos trabajen hasta la última.
    P.pedazo = n / (hilos * 2) + 1;
    P.tareas = malloc(sizeof(int64_t[2]) * (size_t)(n / P.pedazo + hilos + 2));
    for (; P.ancho < n; P.ancho *= 2) {
        int64_t k = 0;
        for (int64_t lo = 0; lo < n; lo += 2 * P.ancho) {
            int64_t hi = lo + 2 * P.ancho < n ? lo + 2 * P.ancho : n;
            for (int64_t k0 = 0; k0 < hi - lo; k0 += P.pedazo) P.tareas[k][0] = lo, P.tareas[k++][1] = k0;
        }
        par_tasks(orden_mezclas, &P, k);
        OrdReg *t = P.a;
        P.a = P.tmp;
        P.tmp = t;
    }
    free(P.tareas);
    return P.a;
}

// Ordena las n claves y devuelve los registros ordenados (con malloc: el que llama
// los libera). En los números, k es la clave como uint64 (sin invertir).
static OrdReg *orden_registros(const unsigned char *claves, int64_t n, int64_t ksz, const char *kd, bool desc) {
    OrdReg *a = malloc(sizeof(OrdReg) * (size_t)(n > 0 ? n : 1)), *tmp = malloc(sizeof(OrdReg) * (size_t)(n > 0 ? n : 1));
    if (!a || !tmp) failure(M("sin memoria para ordenar"));
    bool num = orden_numero(kd), texto = *kd == 's';
    for (int64_t i = 0; i < n; i++) {
        const unsigned char *c = claves + i * ksz;
        a[i].i = i;
        a[i].k = num ? (desc ? ~orden_clave(c, kd) : orden_clave(c, kd)) : texto ? orden_prefijo((const DunaStr *)c) : 0;
    }
    OrdReg *r;
    if (num) {
        r = radix(a, tmp, n, 16);
        if (desc)
            for (int64_t i = 0; i < n; i++) r[i].k = ~r[i].k;
    } else {
        OrdCmp C = {claves, ksz, kd, texto, desc};
        r = orden_comparando(&C, a, tmp, n);
    }
    free(r == a ? tmp : a);
    return r;
}

typedef struct {
    const unsigned char *src;
    unsigned char *dst;
    const OrdReg *r;
    int64_t n, esz, tramos;
} OrdJuntar;

static void orden_juntar(void *ctx, int64_t t0, int64_t t1) {
    OrdJuntar *J = ctx;
    for (int64_t t = t0; t < t1; t++) {
        int64_t lo = J->n * t / J->tramos, hi = J->n * (t + 1) / J->tramos;
        if (J->esz == 8)
            for (int64_t i = lo; i < hi; i++) memcpy(J->dst + i * 8, J->src + J->r[i].i * 8, 8);
        else
            for (int64_t i = lo; i < hi; i++) memcpy(J->dst + i * J->esz, J->src + J->r[i].i * J->esz, (size_t)J->esz);
    }
}

// dst[i] = src[r[i].i], repartido entre hilos.
static void orden_juntar_todo(const void *src, void *dst, const OrdReg *r, int64_t n, int64_t esz) {
    int hilos = n >= ORDEN_PAR_MIN ? par_threads() : 1;
    OrdJuntar J = {src, dst, r, n, esz, hilos * 2};
    if (hilos > 1) par_tasks(orden_juntar, &J, J.tramos);
    else {
        J.tramos = 1;
        orden_juntar(&J, 0, 1);
    }
}

// chunks(xs, k): trozos de k elementos, el último más corto; vistas de xs (no copian).
void duna_chunks(DunaSlice *o, const unsigned char *p, int64_t n, int64_t esz, int64_t k, int64_t line) {
    if (k <= 0) {
        char m[128];
        snprintf(m, sizeof m, M("línea %lld: chunks necesita trozos de 1 o más elementos, pero recibió %lld"),
                 (long long)line, (long long)k);
        failure(m);
    }
    int64_t t = n / k + (n % k != 0);
    DunaSlice *r = duna_alloc(0, (t ? t : 1) * (int64_t)sizeof(DunaSlice));
    for (int64_t i = 0; i < t; i++) {
        r[i].p = (void *)(p + i * k * esz);
        r[i].len = n - i * k < k ? n - i * k : k;
    }
    o->p = r;
    o->len = t;
}

// sort(xs), sort(xs, f), sort_desc: los elementos p ordenados por las claves (que
// pueden ser los elementos mismos: claves == p).
void duna_sort(DunaSlice *o, const void *p, int64_t n, int64_t esz, const void *claves, int64_t ksz, const char *kd,
               bool desc) {
    unsigned char *d = duna_alloc(0, n * esz);
    o->p = d;
    o->len = n;
    if (n <= 1) {
        if (n == 1) memcpy(d, p, (size_t)esz);
        return;
    }
    // Enteros sin clave: se ordenan los valores mismos, sin índices.
    if (claves == p && kd[0] == 'i' && kd[1] == 0) {
        // Se ordenan en el resultado mismo, con un solo buffer auxiliar.
        uint64_t *a = (uint64_t *)d, *tmp = malloc(8 * (size_t)n);
        if (!tmp) failure(M("sin memoria para ordenar"));
        const int64_t *x = p;
        uint64_t inv = (desc ? ~0ull : 0) ^ (1ull << 63);
        for (int64_t i = 0; i < n; i++) a[i] = (uint64_t)x[i] ^ inv;
        uint64_t *r = radix(a, tmp, n, 8);
        for (int64_t i = 0; i < n; i++) a[i] = r[i] ^ inv;
        free(tmp);
        return;
    }
    OrdReg *r = orden_registros(claves, n, ksz, kd, desc);
    orden_juntar_todo(p, d, r, n, esz);
    free(r);
}

static bool orden_iguales(const OrdReg *x, const OrdReg *y, const unsigned char *claves, int64_t ksz, const char *kd) {
    if (orden_numero(kd)) return x->k == y->k;
    return orden_cmp(claves + x->i * ksz, claves + y->i * ksz, kd) == 0;
}

// unique(xs): el primero de cada valor, en el orden original.
void duna_unique(DunaSlice *o, const void *p, int64_t n, int64_t esz, const char *kd) {
    unsigned char *d = duna_alloc(0, n * esz);
    o->p = d;
    o->len = 0;
    if (n == 0) return;
    OrdReg *r = orden_registros(p, n, esz, kd, false);
    unsigned char *queda = calloc((size_t)n, 1);
    for (int64_t i = 0; i < n; i++)
        if (i == 0 || !orden_iguales(&r[i], &r[i - 1], p, esz, kd)) queda[r[i].i] = 1;  // estable: el de menor índice
    int64_t k = 0;
    for (int64_t i = 0; i < n; i++)
        if (queda[i]) memcpy(d + k++ * esz, (const unsigned char *)p + i * esz, (size_t)esz);
    o->len = k;
    free(queda);
    free(r);
}

// group_by(xs, f): un diccionario [K: []T] (entradas de esz_e bytes, la clave al
// principio y el slice en val_off), ordenado por clave. Los grupos son trozos de un
// solo buffer con los elementos ordenados por clave (estable).
void duna_group_by(DunaSlice *o, const void *p, int64_t n, int64_t esz, const void *claves, int64_t ksz, const char *kd,
                   int64_t esz_e, int64_t val_off) {
    o->p = NULL;
    o->len = 0;
    if (n == 0) return;
    OrdReg *r = orden_registros(claves, n, ksz, kd, false);
    unsigned char *el = duna_alloc(0, n * esz);
    orden_juntar_todo(p, el, r, n, esz);
    int64_t grupos = 1;
    for (int64_t i = 1; i < n; i++) grupos += !orden_iguales(&r[i], &r[i - 1], claves, ksz, kd);
    unsigned char *e = duna_alloc(0, grupos * esz_e);
    memset(e, 0, (size_t)(grupos * esz_e));
    int64_t g = 0, ini = 0;
    for (int64_t i = 1; i <= n; i++) {
        if (i < n && orden_iguales(&r[i], &r[i - 1], claves, ksz, kd)) continue;
        unsigned char *en = e + g++ * esz_e;
        memcpy(en, (const unsigned char *)claves + r[ini].i * ksz, (size_t)ksz);
        DunaSlice s = {el + ini * esz, i - ini};
        memcpy(en + val_off, &s, sizeof s);
        ini = i;
    }
    o->p = e;
    o->len = grupos;
    free(r);
}

// min_by y max_by: la posición del primero con la clave menor (o mayor).
int64_t duna_arg_extremo(const void *claves, int64_t n, int64_t ksz, const char *kd, bool mayor, int64_t linea,
                         const char *que) {
    if (n <= 0) duna_panic_empty(linea, que);
    const unsigned char *c = claves;
    int64_t m = 0;
    if (orden_numero(kd)) {
        uint64_t best = orden_clave(c, kd);
        for (int64_t i = 1; i < n; i++) {
            uint64_t k = orden_clave(c + i * ksz, kd);
            if (mayor ? k > best : k < best) best = k, m = i;
        }
        return m;
    }
    for (int64_t i = 1; i < n; i++) {
        int x = orden_cmp(c + i * ksz, c + m * ksz, kd);
        if (mayor ? x > 0 : x < 0) m = i;
    }
    return m;
}
