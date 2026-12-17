// Parte del runtime de Duna (se incluye en duna_rt.c, una sola unidad de compilación).
// Textos y bytes: concatenar, comparar, partir, buscar, convertir números,
// UTF-8, bytes y códigos.

// ---------------------------------------------------------------- strings
// Un string es { ptr, bytes } en UTF-8, inmutable. Los resultados se reservan en la
// arena temporal del hilo; al publicarse en un dato, el código generado los copia a
// la arena del dato.



static char *scratch_bytes(int64_t n) { return duna_alloc(0, n > 0 ? n : 1); }

void duna_print_bytes(const char *p, int64_t n) { out(p, (size_t)n); }

// str(x): lo que imprimiría print, capturado en un string.
static _Thread_local Buf capture_buf;
static _Thread_local Buf *capture_saved;

void duna_capture_begin(void) {
    capture_saved = tl_out;
    capture_buf.len = 0;
    tl_out = &capture_buf;
}

void duna_capture_end(DunaStr *o) {
    tl_out = capture_saved;
    char *d = scratch_bytes((int64_t)capture_buf.len);
    memcpy(d, capture_buf.p, capture_buf.len);
    o->p = d;
    o->len = (int64_t)capture_buf.len;
}

void *duna_make_err(const char *p, int64_t n, int64_t line) {
    DunaErr *e = duna_alloc(0, sizeof(DunaErr));
    e->msg = p;
    e->len = n;
    e->line = line;
    return e;
}

bool duna_str_eq(const char *a, int64_t an, const char *b, int64_t bn) {
    return an == bn && (an == 0 || memcmp(a, b, (size_t)an) == 0);
}

int64_t duna_str_cmp(const char *a, int64_t an, const char *b, int64_t bn) {
    int64_t m = an < bn ? an : bn;
    int c = m > 0 ? memcmp(a, b, (size_t)m) : 0;
    if (c) return c < 0 ? -1 : 1;
    return an < bn ? -1 : an > bn;
}

// len cuenta caracteres (puntos de código), no bytes.
// Caracteres UTF-8 en 8 bytes: los que no son de continuación (10xxxxxx).
static inline int64_t chars8(const char *p) {
    uint64_t x;
    memcpy(&x, p, 8);
    uint64_t cont = (x & ~(x << 1) & 0x8080808080808080ull) >> 7;  // 1 por byte 10xxxxxx
    // La multiplicación suma los 8 bytes en el más alto (sin depender de popcount).
    return 8 - (int64_t)((cont * 0x0101010101010101ull) >> 56);
}

int64_t duna_str_chars(const char *p, int64_t n) {
    int64_t k = 0, i = 0;
    // De a 32 bytes: las continuaciones se acumulan byte a byte (cada byte suma a lo
    // sumo 4 por vuelta) y se suman todas cada 60 vueltas, antes de que un byte desborde.
    while (i + 32 <= n) {
        uint64_t acc = 0;
        int64_t vueltas = 0;
        for (; i + 32 <= n && vueltas < 60; i += 32, vueltas++) {
            uint64_t w[4];
            memcpy(w, p + i, 32);
            for (int j = 0; j < 4; j++) acc += (w[j] & ~(w[j] << 1) & 0x8080808080808080ull) >> 7;
        }
        // Cada byte vale hasta 240: se suman de a pares en carriles de 16 bits (hasta
        // 480 cada uno) y la multiplicación junta los cuatro carriles (hasta 1920).
        uint64_t pares = (acc & 0x00FF00FF00FF00FFull) + ((acc >> 8) & 0x00FF00FF00FF00FFull);
        k += vueltas * 32 - (int64_t)((pares * 0x0001000100010001ull) >> 48);
    }
    for (; i + 8 <= n; i += 8) k += chars8(p + i);
    for (; i < n; i++) k += ((unsigned char)p[i] & 0xC0) != 0x80;
    return k;
}

// El byte donde empieza el carácter número c (o n, si el texto tiene c caracteres),
// contando desde el byte i, que es el comienzo del carácter número k. Avanza de a
// 8 bytes mientras no se pase. -1 si el texto tiene menos de c caracteres.
static int64_t char_byte(const char *p, int64_t n, int64_t i, int64_t k, int64_t c) {
    // i puede quedar a mitad de un carácter: el paso de a uno saltea las continuaciones.
    for (int64_t d; i + 8 <= n && k + (d = chars8(p + i)) <= c; i += 8) k += d;
    for (; i < n; i++) {
        if (((unsigned char)p[i] & 0xC0) != 0x80) {
            if (k == c) return i;
            k++;
        }
    }
    return k == c ? n : -1;
}

void duna_str_concat(DunaStr *o, const char *a, int64_t an, const char *b, int64_t bn) {
    if (scratch_extend(a, an, bn)) {
        memmove((char *)a + an, b, (size_t)bn);
        o->p = a;
        o->len = an + bn;
        return;
    }
    char *d = scratch_bytes(an + bn);
    if (an) memcpy(d, a, (size_t)an);
    if (bn) memcpy(d + an, b, (size_t)bn);
    o->p = d;
    o->len = an + bn;
}

static int64_t find(const char *h, int64_t hn, const char *s, int64_t sn, int64_t from) {
    if (sn == 0) return from <= hn ? from : -1;
    // memchr salta al próximo candidato (en la libc suele usar instrucciones vectoriales).
    for (int64_t i = from; i + sn <= hn; i++) {
        const char *q = memchr(h + i, s[0], (size_t)(hn - sn + 1 - i));
        if (!q) return -1;
        i = q - h;
        if (memcmp(h + i, s, (size_t)sn) == 0) return i;
    }
    return -1;
}

bool duna_str_contains(const char *h, int64_t hn, const char *s, int64_t sn) { return find(h, hn, s, sn, 0) >= 0; }
bool duna_str_starts_with(const char *h, int64_t hn, const char *s, int64_t sn) {
    return sn <= hn && (sn == 0 || memcmp(h, s, (size_t)sn) == 0);
}
bool duna_str_ends_with(const char *h, int64_t hn, const char *s, int64_t sn) {
    return sn <= hn && (sn == 0 || memcmp(h + hn - sn, s, (size_t)sn) == 0);
}

void duna_str_trim(DunaStr *o, const char *p, int64_t n) {
    int64_t a = 0, b = n;
    while (a < b && strchr(" \t\r\n", p[a])) a++;
    while (b > a && strchr(" \t\r\n", p[b - 1])) b--;
    o->p = p + a;  // un trozo del original: no hace falta copiar
    o->len = b - a;
}

// Mayúsculas/minúsculas: ASCII y las letras latinas con tilde, diéresis o ñ
// (U+00C0–U+00FE, que en UTF-8 son C3 80–C3 BE).
static void change_case(DunaStr *o, const char *p, int64_t n, bool up) {
    char *d = scratch_bytes(n);
    for (int64_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)p[i];
        if (up && c >= 'a' && c <= 'z') c -= 32;
        else if (!up && c >= 'A' && c <= 'Z') c += 32;
        else if (c == 0xC3 && i + 1 < n) {
            unsigned char x = (unsigned char)p[i + 1];
            if (up && x >= 0xA0 && x <= 0xBE && x != 0xB7) x -= 0x20;        // à..þ → À..Þ (no ÷)
            else if (!up && x >= 0x80 && x <= 0x9E && x != 0x97) x += 0x20;  // À..Þ → à..þ (no ×)
            d[i] = (char)c;
            d[++i] = (char)x;
            continue;
        }
        d[i] = (char)c;
    }
    o->p = d;
    o->len = n;
}
void duna_str_upper(DunaStr *o, const char *p, int64_t n) { change_case(o, p, n, true); }

// program_path(nombre): el archivo junto al programa. Con dunac run o jit, la carpeta
// del .duna (dunac la pasa en DUNA_PROGRAM_DIR); si no, la del ejecutable. Una ruta
// absoluta queda igual.
static char *programa_dir;

static void buscar_programa_dir(void) {
    const char *d = getenv("DUNA_PROGRAM_DIR");
    if (d && *d) {
        programa_dir = strdup(d);
#ifdef _WIN32
        _putenv_s("DUNA_PROGRAM_DIR", "");  // los programas que lance no la heredan
#else
        unsetenv("DUNA_PROGRAM_DIR");
#endif
        return;
    }
#ifdef _WIN32
    wchar_t w[32768];
    DWORD n = GetModuleFileNameW(NULL, w, 32768);
    if (n > 0 && n < 32768) {
        int len = WideCharToMultiByte(CP_UTF8, 0, w, (int)n, NULL, 0, NULL, NULL);
        programa_dir = calloc((size_t)len + 1, 1);
        if (programa_dir) WideCharToMultiByte(CP_UTF8, 0, w, (int)n, programa_dir, len, NULL, NULL);
    }
#elif defined(__APPLE__)
    char buf[4096];
    uint32_t tam = sizeof buf;
    if (_NSGetExecutablePath(buf, &tam) == 0) programa_dir = realpath(buf, NULL);
#else
    programa_dir = realpath("/proc/self/exe", NULL);
#endif
    if (!programa_dir) return;
    char *b = strrchr(programa_dir, '/');
#ifdef _WIN32
    char *b2 = strrchr(programa_dir, '\\');
    if (!b || (b2 && b2 > b)) b = b2;
#endif
    if (b) *b = 0;
    else programa_dir[0] = 0;
}

static bool ruta_absoluta(const char *p, int64_t n) {
    if (n > 0 && p[0] == '/') return true;
#ifdef _WIN32
    if (n > 0 && p[0] == '\\') return true;
    if (n > 1 && p[1] == ':') return true;
#endif
    return false;
}

void duna_str_program_path(DunaStr *o, const char *p, int64_t n) {
    if (ruta_absoluta(p, n) || !programa_dir || !*programa_dir) {
        char *d = scratch_bytes(n);
        memcpy(d, p, (size_t)n);
        o->p = d;
        o->len = n;
        return;
    }
    int64_t dn = (int64_t)strlen(programa_dir), tn = dn + (n > 0 ? 1 + n : 0);
    char *d = scratch_bytes(tn);
    memcpy(d, programa_dir, (size_t)dn);
    if (n > 0) {
        d[dn] = '/';
        memcpy(d + dn + 1, p, (size_t)n);
    }
    o->p = d;
    o->len = tn;
}
void duna_str_lower(DunaStr *o, const char *p, int64_t n) { change_case(o, p, n, false); }

void duna_str_replace(DunaStr *o, const char *p, int64_t n, const char *a, int64_t an, const char *b, int64_t bn) {
    if (an == 0) {
        o->p = p;
        o->len = n;
        return;
    }
    int64_t count = 0;
    for (int64_t i = find(p, n, a, an, 0); i >= 0; i = find(p, n, a, an, i + an)) count++;
    int64_t len = n + count * (bn - an);
    char *d = scratch_bytes(len), *w = d;
    int64_t i = 0;
    for (int64_t j = find(p, n, a, an, 0); j >= 0; j = find(p, n, a, an, j + an)) {
        memcpy(w, p + i, (size_t)(j - i));
        w += j - i;
        if (bn) memcpy(w, b, (size_t)bn);
        w += bn;
        i = j + an;
    }
    memcpy(w, p + i, (size_t)(n - i));
    o->p = d;
    o->len = len;
}

// split(s, sep): los trozos apuntan al texto original. Con sep vacío, separa en caracteres.
void duna_str_split(DunaSlice *o, const char *p, int64_t n, const char *sep, int64_t sn) {
    int64_t parts = 0;
    if (sn == 0) parts = duna_str_chars(p, n);
    else
        for (int64_t i = find(p, n, sep, sn, 0); i >= 0; i = find(p, n, sep, sn, i + sn)) parts++;
    if (sn != 0) parts++;
    DunaStr *xs = duna_alloc(0, parts * (int64_t)sizeof(DunaStr));
    int64_t k = 0, i = 0;
    if (sn == 0) {
        while (i < n) {
            int64_t j = i + 1;
            while (j < n && ((unsigned char)p[j] & 0xC0) == 0x80) j++;
            xs[k++] = (DunaStr){p + i, j - i};
            i = j;
        }
    } else {
        for (int64_t j = find(p, n, sep, sn, 0); j >= 0; j = find(p, n, sep, sn, j + sn)) {
            xs[k++] = (DunaStr){p + i, j - i};
            i = j + sn;
        }
        xs[k++] = (DunaStr){p + i, n - i};
    }
    o->p = xs;
    o->len = k;
}

// chars(s): los caracteres UTF-8, cada uno como texto (split con separador vacío).
void duna_chars(DunaSlice *o, const char *p, int64_t n) { duna_str_split(o, p, n, "", 0); }

// lines(s): las líneas, sin el \n (ni el \r de un \r\n). Un \n final no agrega una
// línea vacía: "a\nb\n" da ["a", "b"].
void duna_lines(DunaSlice *o, const char *p, int64_t n) {
    int64_t k = 0;
    for (int64_t i = 0; i < n; i++) k += p[i] == '\n';
    if (n > 0 && p[n - 1] != '\n') k++;
    DunaStr *xs = duna_alloc(0, (k ? k : 1) * (int64_t)sizeof(DunaStr));
    int64_t w = 0, ini = 0;
    for (int64_t i = 0; i <= n; i++) {
        if (i < n && p[i] != '\n') continue;
        if (i == n && ini == n) break;
        int64_t fin = i;
        if (fin > ini && p[fin - 1] == '\r') fin--;
        xs[w++] = (DunaStr){p + ini, fin - ini};
        ini = i + 1;
    }
    o->p = xs;
    o->len = w;
}

// fixed(x, d): x con d decimales fijos (0 a 20), redondeado: fixed(3.14159, 2) es "3.14".
void duna_fixed(DunaStr *o, double x, int64_t d) {
    if (d < 0) d = 0;
    if (d > 20) d = 20;
    char b[400];
    int k = snprintf(b, sizeof b, "%.*f", (int)d, x);
    if (k < 0) k = 0;
    if ((size_t)k >= sizeof b) k = sizeof b - 1;
    if (x != x) k = snprintf(b, sizeof b, "nan");  // sin el signo de un -nan
    char *c = scratch_bytes(k);
    memcpy(c, b, (size_t)k);
    o->p = c;
    o->len = k;
}

void duna_str_join(DunaStr *o, const DunaStr *xs, int64_t n, const char *sep, int64_t sn) {
    int64_t len = 0;
    for (int64_t i = 0; i < n; i++) len += xs[i].len + (i ? sn : 0);
    char *d = scratch_bytes(len), *w = d;
    for (int64_t i = 0; i < n; i++) {
        if (i && sn) {
            memcpy(w, sep, (size_t)sn);
            w += sn;
        }
        if (xs[i].len) memcpy(w, xs[i].p, (size_t)xs[i].len);
        w += xs[i].len;
    }
    o->p = d;
    o->len = len;
}

// int(s) y float(s): el texto completo (sin contar espacios alrededor) debe ser un
// número. Devuelven null o un error.
static void *parse_error(const char *p, int64_t n, int64_t line, const char *what) {
    char m[200];
    int k = snprintf(m, sizeof m, M("\"%.*s\" no es un %s"), (int)(n > 60 ? 60 : n), p, what);
    if (k < 0) k = 0;
    if ((size_t)k >= sizeof m) k = sizeof m - 1;
    char *d = scratch_bytes(k);
    memcpy(d, m, (size_t)k);
    return duna_make_err(d, k, line);
}

static char *trimmed_cstr(const char *p, int64_t n) {
    DunaStr t;
    duna_str_trim(&t, p, n);
    char *c = scratch_bytes(t.len + 1);
    memcpy(c, t.p, (size_t)t.len);
    c[t.len] = 0;
    return c;
}

void *duna_parse_int(const char *p, int64_t n, int64_t line, int64_t *out) {
    char *c = trimmed_cstr(p, n), *end;
    errno = 0;
    long long v = strtoll(c, &end, 10);
    *out = 0;
    if (!*c || *end || errno) return parse_error(p, n, line, M("número entero"));
    *out = v;
    return NULL;
}

// parse_int(s, base): un entero en base 2 a 36 (dígitos 0-9 y luego letras, sin
// distinguir mayúsculas), con signo opcional y espacios alrededor.
void *duna_parse_int_base(const char *p, int64_t n, int64_t base, int64_t line, int64_t *out) {
    *out = 0;
    if (base < 2 || base > 36) {
        char m[120];
        int k = snprintf(m, sizeof m, M("la base de parse_int va de 2 a 36, no %lld"), (long long)base);
        if (k < 0) k = 0;
        if ((size_t)k >= sizeof m) k = sizeof m - 1;
        char *d = scratch_bytes(k);
        memcpy(d, m, (size_t)k);
        return duna_make_err(d, k, line);
    }
    char *c = trimmed_cstr(p, n);
    const char *q = c;
    bool neg = *q == '-';
    if (*q == '-' || *q == '+') q++;
    uint64_t v = 0, lim = neg ? (uint64_t)INT64_MAX + 1 : (uint64_t)INT64_MAX;
    bool ok = *q != 0;
    for (; *q && ok; q++) {
        int dg = *q >= '0' && *q <= '9' ? *q - '0' : *q >= 'a' && *q <= 'z' ? *q - 'a' + 10 : *q >= 'A' && *q <= 'Z' ? *q - 'A' + 10 : 99;
        if (dg >= base || v > (lim - (uint64_t)dg) / (uint64_t)base) ok = false;
        else v = v * (uint64_t)base + (uint64_t)dg;
    }
    if (!ok) {
        char what[64];
        snprintf(what, sizeof what, M("número entero en base %lld"), (long long)base);
        return parse_error(p, n, line, what);
    }
    *out = neg ? (int64_t)(0 - v) : (int64_t)v;
    return NULL;
}

void *duna_parse_float(const char *p, int64_t n, int64_t line, double *out) {
    char *c = trimmed_cstr(p, n), *end;
    errno = 0;
    double v = strtod(c, &end);
    *out = 0;
    if (!*c || *end || errno == ERANGE) return parse_error(p, n, line, M("número"));
    *out = v;
    return NULL;
}

// ---------------------------------------------------------------- bytes y códigos

// Decodifica un carácter UTF-8 en p[0..n): devuelve su código y deja en *len cuántos
// bytes ocupa, o -1 si no es UTF-8 válido (secuencias largas de más, sustitutos,
// más allá de U+10FFFF o cortadas).
static int64_t utf8_decode(const unsigned char *p, int64_t n, int64_t *len) {
    unsigned char c = p[0];
    int k;
    int64_t v, minimo;
    if (c < 0x80) {
        *len = 1;
        return c;
    } else if ((c & 0xE0) == 0xC0) k = 2, v = c & 0x1F, minimo = 0x80;
    else if ((c & 0xF0) == 0xE0) k = 3, v = c & 0x0F, minimo = 0x800;
    else if ((c & 0xF8) == 0xF0) k = 4, v = c & 0x07, minimo = 0x10000;
    else return -1;
    if (n < k) return -1;
    for (int i = 1; i < k; i++) {
        if ((p[i] & 0xC0) != 0x80) return -1;
        v = (v << 6) | (p[i] & 0x3F);
    }
    if (v < minimo || v > 0x10FFFF || (v >= 0xD800 && v <= 0xDFFF)) return -1;
    *len = k;
    return v;
}

// Escribe el código c en UTF-8 en d (hasta 4 bytes); un código inválido se vuelve
// U+FFFD. Devuelve cuántos bytes escribió.
static int utf8_encode(int64_t c, char *d) {
    if (c < 0 || c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF)) c = 0xFFFD;
    if (c < 0x80) {
        d[0] = (char)c;
        return 1;
    }
    if (c < 0x800) {
        d[0] = (char)(0xC0 | (c >> 6));
        d[1] = (char)(0x80 | (c & 0x3F));
        return 2;
    }
    if (c < 0x10000) {
        d[0] = (char)(0xE0 | (c >> 12));
        d[1] = (char)(0x80 | ((c >> 6) & 0x3F));
        d[2] = (char)(0x80 | (c & 0x3F));
        return 3;
    }
    d[0] = (char)(0xF0 | (c >> 18));
    d[1] = (char)(0x80 | ((c >> 12) & 0x3F));
    d[2] = (char)(0x80 | ((c >> 6) & 0x3F));
    d[3] = (char)(0x80 | (c & 0x3F));
    return 4;
}

// hypot(x, y): con otro nombre, para que un programa pueda declarar su extern fn hypot.
double duna_hypot(double x, double y) { return hypot(x, y); }

// bytes(s): los bytes UTF-8 del texto, copiados.
void duna_str_bytes(DunaSlice *o, const char *p, int64_t n) {
    char *d = scratch_bytes(n);
    if (n > 0) memcpy(d, p, (size_t)n);
    o->p = d;
    o->len = n;
}

// from_bytes(b): un texto con esos bytes, si son UTF-8 válido.
void *duna_from_bytes(const char *p, int64_t n, int64_t line, DunaStr *o) {
    o->p = "";
    o->len = 0;
    const unsigned char *u = (const unsigned char *)p;
    for (int64_t i = 0; i < n;) {
        if (u[i] < 0x80) {
            i++;
            continue;
        }
        int64_t k;
        if (utf8_decode(u + i, n - i, &k) < 0) {
            char m[120];
            int w = snprintf(m, sizeof m, M("los bytes no son UTF-8 válido (byte %lld)"), (long long)i);
            if (w < 0) w = 0;
            if ((size_t)w >= sizeof m) w = sizeof m - 1;
            char *d = scratch_bytes(w);
            memcpy(d, m, (size_t)w);
            return duna_make_err(d, w, line);
        }
        i += k;
    }
    char *d = scratch_bytes(n);
    if (n > 0) memcpy(d, p, (size_t)n);
    o->p = d;
    o->len = n;
    return NULL;
}

// code(s): el código del primer carácter (U+FFFD si no es UTF-8 válido).
int64_t duna_code(const char *p, int64_t n, int64_t line) {
    if (n <= 0) {
        char m[128];
        snprintf(m, sizeof m, M("línea %lld: code de un texto vacío"), (long long)line);
        failure(m);
    }
    int64_t k, v = utf8_decode((const unsigned char *)p, n, &k);
    return v < 0 ? 0xFFFD : v;
}

// char(c): el texto de un carácter; un código inválido da U+FFFD.
void duna_char(DunaStr *o, int64_t c) {
    char *d = scratch_bytes(4);
    o->len = utf8_encode(c, d);
    o->p = d;
}

// s[a:b] con posiciones en caracteres (como len). s[i] es s[i:i+1].
void duna_str_slice(DunaStr *o, const char *p, int64_t n, int64_t lo, int64_t hi, bool toEnd, int64_t line) {
    // Solo se recorre hasta el carácter hi (antes se contaba el texto entero).
    int64_t a = lo >= 0 ? char_byte(p, n, 0, 0, lo) : -1, b = -1;
    if (a >= 0) b = toEnd ? n : hi >= lo ? char_byte(p, n, a, lo, hi) : -1;
    if (b < 0) {
        int64_t chars = duna_str_chars(p, n);
        if (toEnd) hi = chars;
        char m[200];
        snprintf(m, sizeof m, M("línea %lld: posiciones %lld:%lld fuera de rango (el string tiene %lld caracteres)"),
                 (long long)line, (long long)lo, (long long)hi, (long long)chars);
        failure(m);
    }
    o->p = p + a;
    o->len = b - a;
}

// find(s, t): posición (en caracteres) de la primera aparición de t, o -1.
int64_t duna_str_find(const char *h, int64_t hn, const char *s, int64_t sn) {
    int64_t i = find(h, hn, s, sn, 0);
    return i < 0 ? -1 : duna_str_chars(h, i);
}

// Copia que admite solapamiento, como memmove. Para pocos bytes (acc + [x], el caso
// de todos los días) se copia acá: memmove de musl usa rep movsq, que tarda unos
// 30 ciclos en arrancar aunque copie un solo byte.
// (Con tamaños constantes, memcpy se expande en línea; un bucle de bytes, no: el
// compilador lo vuelve a convertir en una llamada a memcpy. Cada caso lee todo
// antes de escribir, así que también vale si se solapan.)
#define COPIA_FIJA(T)                                                                                              \
    do {                                                                                                           \
        T v_;                                                                                                      \
        memcpy(&v_, s, sizeof v_);                                                                                 \
        memcpy(d, &v_, sizeof v_);                                                                                 \
    } while (0)
static inline void copia_corta(unsigned char *d, const unsigned char *s, size_t n) {
    typedef struct {
        uint64_t a, b;
    } Dos;
    switch (n) {
    case 0: return;
    case 1: *d = *s; return;
    case 2: COPIA_FIJA(uint16_t); return;
    case 4: COPIA_FIJA(uint32_t); return;
    case 8: COPIA_FIJA(uint64_t); return;
    case 16: COPIA_FIJA(Dos); return;
    default: memmove(d, s, n);
    }
}

void duna_slice_concat(DunaSlice *o, const void *a, int64_t an, const void *b, int64_t bn, int64_t esz) {
    if (scratch_extend(a, an * esz, bn * esz)) {
        copia_corta((unsigned char *)a + an * esz, b, (size_t)(bn * esz));
        o->p = (void *)a;
        o->len = an + bn;
        return;
    }
    unsigned char *d = duna_alloc(0, (an + bn) * esz);
    if (an) memcpy(d, a, (size_t)(an * esz));
    if (bn) memcpy(d + an * esz, b, (size_t)(bn * esz));
    o->p = d;
    o->len = an + bn;
}

// Dato = Dato + ys, dentro del proceso que escribe el dato. Si el valor de la
// izquierda es justo el publicado y su buffer tiene lugar, los elementos nuevos se
// escriben después de su final: nadie los ve hasta que el proceso publica (y si
// falla, el largo publicado no cambia), y publicar solo cambia el largo. Devuelve
// desde dónde agregó, o -1 si tuvo que concatenar en una copia (sin lugar).
int64_t duna_slot_append(DunaSlice *o, DunaSlice *slot, const int64_t *cap, const void *cp, int64_t cn, const void *yp,
                         int64_t yn, int64_t esz) {
    if (slot->p && cp == slot->p && cn == slot->len && cn + yn <= *cap) {
        if (yn) memmove((unsigned char *)slot->p + cn * esz, yp, (size_t)(yn * esz));
        o->p = slot->p;
        o->len = cn + yn;
        return cn;
    }
    duna_slice_concat(o, cp, cn, yp, yn, esz);
    return -1;
}

void duna_panic_slice(int64_t line, int64_t lo, int64_t hi, int64_t len) {
    char m[200];
    snprintf(m, sizeof m, M("línea %lld: trozo %lld:%lld fuera de rango (el slice tiene %lld elementos)"), (long long)line,
             (long long)lo, (long long)hi, (long long)len);
    failure(m);
}
