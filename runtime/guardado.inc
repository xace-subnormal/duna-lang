// Parte del runtime de Duna (se incluye en duna_rt.c, una sola unidad de compilación).
// El lector del formato de guardado de las arenas (load desde un archivo).

static bool name_ch(unsigned char c) { return c == '_' || c == '.' || isalnum(c) || c >= 0x80; }

// El nombre sin el prefijo del módulo: la parte después del último punto.
static const char *bare_name(const char *p, size_t *n) {
    for (size_t i = *n; i > 0; i--)
        if (p[i - 1] == '.') {
            *n -= i;
            return p + i;
        }
    return p;
}

typedef struct {
    const char *name, *val;
    size_t nlen;
    int line;
} Entry;

static _Thread_local struct {
    char *text, *path;
    Entry *e;
    int n;
    int64_t line;  // línea del load en el programa
    const char *pos;
    int vline;
    bool flex;              // recarga en caliente: structs por nombre, lo que no encaja se descarta
    duna_jmp_buf *suave;    // con flex, un error de lectura salta aquí en vez de fallar
} rd;

static void file_free(void) {
    rd.flex = false;
    free(rd.text);
    free(rd.path);
    free(rd.e);
    rd.text = rd.path = NULL;
    rd.e = NULL;
    rd.n = 0;
}

void duna_file_close(void) { file_free(); }

void duna_file_open(const char *pp, int64_t pn, int64_t line, const char *arena) {
    file_free();
    rd.flex = vivo_flex;
    vivo_flex = false;
    rd.path = cpath(pp, pn);
    rd.line = line;
    FILE *f = fopen(rd.path, "rb");
    if (!f) {
        if (errno == ENOENT) return;  // sin archivo: valores iniciales
        char m[400];
        snprintf(m, sizeof m, M("línea %lld: no pude abrir '%s' para cargar %s: %s"), (long long)line, rd.path, arena,
                 strerror(errno));
        failure(m);
    }
    Buf b = {0};
    char tmp[4096];
    size_t r;
    Buf *saved = tl_out;
    tl_out = &b;
    while ((r = fread(tmp, 1, sizeof tmp, f)) > 0) out(tmp, r);
    fclose(f);
    out("", 1);  // terminador
    tl_out = saved;
    rd.text = b.p;
    int cap = 0, ln = 0;
    for (char *l = rd.text; l && *l;) {
        char *nl = strchr(l, '\n');
        if (nl) *nl = 0;
        ln++;
        char *q = l;
        while (*q == ' ' || *q == '\t' || *q == '\r') q++;
        int ver;
        if (sscanf(q, "// duna: guardado %d", &ver) == 1 && ver > GUARDADO_VERSION) {
            char m[400];
            snprintf(m, sizeof m,
                     M("línea %lld: '%s' usa la versión %d del formato de guardado, y este programa lee hasta la %d (se "
                       "guardó con un Duna más nuevo)"),
                     (long long)line, rd.path, ver, GUARDADO_VERSION);
            failure(m);
        }
        if (*q && !(q[0] == '/' && q[1] == '/')) {
            char *eq = strchr(q, '=');
            char *ne = q;
            while (name_ch((unsigned char)*ne)) ne++;
            char *t = ne;
            while (*t == ' ' || *t == '\t') t++;
            if (!eq || ne == q || t != eq) {
                char m[400];
                snprintf(m, sizeof m, M("línea %lld: en '%s', línea %d: se esperaba 'Nombre = valor'"), (long long)line,
                         rd.path, ln);
                failure(m);
            }
            if (rd.n == cap) {
                cap = cap ? cap * 2 : 16;
                rd.e = realloc(rd.e, (size_t)cap * sizeof(Entry));
            }
            rd.e[rd.n++] = (Entry){q, eq + 1, (size_t)(ne - q), ln};
        }
        l = nl ? nl + 1 : NULL;
    }
}

static void rd_fail(const char *what) {
    if (rd.suave) DUNA_LONGJMP(*rd.suave);
    char m[500];
    const char *p = rd.pos;
    while (*p == ' ' || *p == '\t') p++;
    snprintf(m, sizeof m, M("línea %lld: en '%s', línea %d: se esperaba %s, pero encontré '%.20s'"), (long long)rd.line,
             rd.path, rd.vline, what, *p ? p : M("fin de línea"));
    failure(m);
}

static void rd_ws(void) {
    while (*rd.pos == ' ' || *rd.pos == '\t' || *rd.pos == '\r') rd.pos++;
}

static bool rd_accept(char c) {
    rd_ws();
    if (*rd.pos != c) return false;
    rd.pos++;
    return true;
}

static void rd_expect(char c, const char *what) {
    if (!rd_accept(c)) rd_fail(what);
}

// En un tipo recursivo, "@n;" es el tipo cuyo descriptor empieza n caracteres antes.
static const char *desc_ref(const char *d) { return *d == '@' ? d - strtol(d + 1, NULL, 10) : d; }

// Salta el descriptor que empieza en d (una referencia "@n;" no se sigue).
static const char *desc_skip(const char *d) {
    if (*d == '@') return strchr(d, ';') + 1;
    if (*d == '[' || *d == '{') return desc_skip(d + 1);
    if (*d == '<') {  // <Nombre(...)|Nombre(...)>
        d++;
        for (;;) {
            d = desc_skip(strchr(d, '('));
            if (*d == '>') return d + 1;
            d++;  // '|'
        }
    }
    if (*d != '(') return d + 1;
    d++;
    while (*d != ')') {
        d = strchr(d, ':') + 1;
        d = desc_skip(d);
        if (*d == ',') d++;
    }
    return d + 1;
}

// Tamaño y alineación del tipo descrito por d (igual que LLVM en x86-64/aarch64).
static void desc_layout(const char *d, size_t *size, size_t *align) {
    d = desc_ref(d);
    switch (*d) {
        case 'b':
        case 'u': *size = *align = 1; return;
        case 'w':
        case 'g': *size = *align = 4; return;
        case 's':
        case '{':
        case '[': *size = 16; *align = 8; return;
        case '<': {
            size_t words = 0;
            d++;
            for (;;) {
                const char *v = strchr(d, '(');
                size_t vs, va;
                desc_layout(v, &vs, &va);
                if ((vs + 7) / 8 > words) words = (vs + 7) / 8;
                d = desc_skip(v);
                if (*d == '>') break;
                d++;
            }
            *size = 8 + 8 * words;
            *align = 8;
            return;
        }
        case '(': {
            size_t off = 0, al = 1;
            d++;
            while (*d != ')') {
                d = strchr(d, ':') + 1;
                size_t fs, fa;
                desc_layout(d, &fs, &fa);
                off = (off + fa - 1) / fa * fa + fs;
                if (fa > al) al = fa;
                d = desc_skip(d);
                if (*d == ',') d++;
            }
            // Como sema: un struct sin campos (una variante sin datos) ocupa al
            // menos su alineación, 1 byte, y no 0.
            *size = (off + al - 1) / al * al;
            if (*size < al) *size = al;
            *align = al;
            return;
        }
        default: *size = *align = 8;
    }
}

static void rd_value(const char *d, void *dst);

// Salta un valor cualquiera (para la lectura flexible): hasta la coma o el cierre
// del nivel en que empezó, respetando textos y paréntesis.
static void rd_skip(void) {
    int depth = 0;
    for (;;) {
        char c = *rd.pos;
        if (!c) return;
        if (c == '"') {
            rd.pos++;
            while (*rd.pos && *rd.pos != '"') rd.pos += *rd.pos == '\\' && rd.pos[1] ? 2 : 1;
            if (*rd.pos) rd.pos++;
            continue;
        }
        if (c == '(' || c == '[') depth++;
        else if (c == ')' || c == ']' || c == ',') {
            if (depth == 0) return;
            if (c != ',') depth--;
        }
        rd.pos++;
    }
}

// ¿El struct que empieza aquí trae los nombres de sus campos? (Punto(x: 1.0, ...))
static bool struct_by_name(void) {
    const char *q = rd.pos;
    while (name_ch((unsigned char)*q)) q++;
    while (*q == ' ' || *q == '\t') q++;
    if (*q++ != '(') return false;
    while (*q == ' ' || *q == '\t') q++;
    const char *n = q;
    while (*q == '_' || isalnum((unsigned char)*q) || (unsigned char)*q >= 0x80) q++;
    if (q == n) return false;
    while (*q == ' ' || *q == '\t') q++;
    return *q == ':';
}

// Un struct leído por nombre de campo: los que faltan quedan en cero y los que
// sobran se ignoran, así un archivo sigue sirviendo si el struct gana o pierde
// campos. Con soft (recarga en caliente), uno que no se puede leer (cambió de
// tipo) también queda en cero; si no, es un error.
static void rd_struct_named(const char *d, void *dst, bool soft) {
    while (name_ch((unsigned char)*rd.pos)) rd.pos++;
    rd_expect('(', M("'(' (un struct)"));
    enum { MAXC = 64 };
    const char *nom[MAXC], *val[MAXC];
    size_t nlen[MAXC];
    int nc = 0;
    if (!rd_accept(')')) {
        do {
            rd_ws();
            const char *q = rd.pos;
            while (*q == '_' || isalnum((unsigned char)*q) || (unsigned char)*q >= 0x80) q++;
            const char *r = q;
            while (*r == ' ' || *r == '\t') r++;
            if (q == rd.pos || *r != ':') rd_fail(M("'campo:'"));
            if (nc < MAXC) {
                nom[nc] = rd.pos;
                nlen[nc] = (size_t)(q - rd.pos);
                val[nc] = r + 1;
                nc++;
            }
            rd.pos = r + 1;
            rd_skip();
        } while (rd_accept(','));
        rd_expect(')', "')'");
    }
    const char *fin = rd.pos;
    duna_jmp_buf *antes = rd.suave;
    size_t off = 0;
    const char *f = d + 1;
    while (*f != ')') {
        const char *colon = strchr(f, ':');
        size_t fs, fa, fl = (size_t)(colon - f);
        const char *fd = colon + 1;
        desc_layout(fd, &fs, &fa);
        off = (off + fa - 1) / fa * fa;
        for (int i = nc - 1; i >= 0; i--) {
            if (nlen[i] != fl || strncmp(nom[i], f, fl) != 0) continue;
            if (!soft) {
                rd.pos = val[i];
                rd_value(fd, (unsigned char *)dst + off);
                rd_ws();
                if (*rd.pos != ',' && *rd.pos != ')') rd_fail(M("',' o ')'"));
                break;
            }
            duna_jmp_buf salto;
            rd.suave = &salto;
            if (DUNA_SETJMP(salto) == 0) {
                rd.pos = val[i];
                rd_value(fd, (unsigned char *)dst + off);
                rd_ws();
                if (*rd.pos != ',' && *rd.pos != ')') memset((unsigned char *)dst + off, 0, fs);
            } else {
                memset((unsigned char *)dst + off, 0, fs);
            }
            break;
        }
        rd.suave = antes;
        off += fs;
        f = desc_skip(fd);
        if (*f == ',') f++;
    }
    rd.suave = antes;
    rd.pos = fin;
}

static void rd_string(DunaStr *o) {
    rd_expect('"', M("un texto entre comillas"));
    Buf b = {0};
    Buf *saved = tl_out;
    tl_out = &b;
    for (;;) {
        char c = *rd.pos;
        if (!c) {
            tl_out = saved;
            free(b.p);
            rd_fail(M("el cierre de las comillas"));
        }
        rd.pos++;
        if (c == '"') break;
        if (c == '\\') {
            char e = *rd.pos++;
            c = e == 'n' ? '\n' : e == 't' ? '\t' : e == '"' ? '"' : e == '\\' ? '\\' : 0;
            if (!c) {
                tl_out = saved;
                free(b.p);
                rd.pos -= 2;
                rd_fail(M("una secuencia de escape válida (\\n, \\t, \\\" o \\\\)"));
            }
        }
        out(&c, 1);
    }
    tl_out = saved;
    char *p = scratch_bytes((int64_t)b.len);
    if (b.len) memcpy(p, b.p, b.len);
    free(b.p);
    o->p = p;
    o->len = (int64_t)b.len;
}

static void rd_value(const char *d, void *dst) {
    d = desc_ref(d);
    rd_ws();
    char *end;
    switch (*d) {
        case 'i': {
            errno = 0;
            long long v = strtoll(rd.pos, &end, 10);
            if (end == rd.pos || errno || *end == '.') rd_fail(M("un int"));
            rd.pos = end;
            *(int64_t *)dst = v;
            return;
        }
        case 'w':
        case 'u': {
            errno = 0;
            long long v = strtoll(rd.pos, &end, 10);
            bool u = *d == 'u';
            if (end == rd.pos || errno || *end == '.' || v < (u ? 0 : INT32_MIN) || v > (u ? 255 : INT32_MAX))
                rd_fail(u ? M("un u8 (de 0 a 255)") : M("un i32"));
            rd.pos = end;
            if (u) *(uint8_t *)dst = (uint8_t)v;
            else *(int32_t *)dst = (int32_t)v;
            return;
        }
        case 'g': {
            float v = strtof(rd.pos, &end);
            if (end == rd.pos || isalpha((unsigned char)*rd.pos)) rd_fail(M("un f32"));
            rd.pos = end;
            *(float *)dst = v;
            return;
        }
        case 'f': {
            double v = strtod(rd.pos, &end);
            if (end == rd.pos || isalpha((unsigned char)*rd.pos)) rd_fail(M("un float"));
            rd.pos = end;
            *(double *)dst = v;
            return;
        }
        case 'b':
            if (strncmp(rd.pos, "true", 4) == 0) {
                *(bool *)dst = true;
                rd.pos += 4;
            } else if (strncmp(rd.pos, "false", 5) == 0) {
                *(bool *)dst = false;
                rd.pos += 5;
            } else {
                rd_fail(M("true o false"));
            }
            return;
        case 's': rd_string(dst); return;
        case '[': {
            size_t es, ea;
            desc_layout(d + 1, &es, &ea);
            rd_expect('[', M("'[' (un slice)"));
            int64_t n = 0, cap = 0;
            unsigned char *p = NULL;
            if (!rd_accept(']')) {
                do {
                    if (n == cap) {  // crece en scratch: se copia al publicarlo
                        int64_t nc = cap ? cap * 2 : 8;
                        unsigned char *np = duna_alloc(0, nc * (int64_t)es);
                        if (n) memcpy(np, p, (size_t)n * es);
                        p = np;
                        cap = nc;
                    }
                    memset(p + n * es, 0, es);
                    rd_value(d + 1, p + n * es);
                    n++;
                } while (rd_accept(','));
                rd_expect(']', M("',' o ']'"));
            }
            ((DunaSlice *)dst)->p = p;
            ((DunaSlice *)dst)->len = n;
            return;
        }
        case '{': {  // un diccionario: ["pan": 3, "sal": 1] o [:]
            size_t es, ea;
            desc_layout(d + 1, &es, &ea);
            const char *kd = strchr(desc_ref(d + 1), ':') + 1;  // {(key:X,value:Y)
            const char *vd = strchr(desc_skip(kd), ':') + 1;
            size_t ks, ka, vs, va;
            desc_layout(kd, &ks, &ka);
            desc_layout(vd, &vs, &va);
            size_t voff = (ks + va - 1) / va * va;
            rd_expect('[', M("'[' (un diccionario)"));
            int64_t n = 0, cap = 0;
            unsigned char *p = NULL;
            rd_ws();
            if (*rd.pos == ':') {
                rd.pos++;
                rd_expect(']', M("']' después de [:"));
            } else if (!rd_accept(']')) {
                do {
                    if (n == cap) {
                        int64_t nc = cap ? cap * 2 : 8;
                        unsigned char *np = duna_alloc(0, nc * (int64_t)es);
                        if (n) memcpy(np, p, (size_t)n * es);
                        p = np;
                        cap = nc;
                    }
                    memset(p + n * es, 0, es);
                    rd_value(kd, p + n * es);
                    rd_expect(':', M("':' entre la clave y el valor"));
                    rd_value(vd, p + n * es + voff);
                    n++;
                } while (rd_accept(','));
                rd_expect(']', M("',' o ']'"));
            }
            ((DunaSlice *)dst)->p = p;
            ((DunaSlice *)dst)->len = n;
            duna_map_sort(dst, (int64_t)es, kd);
            return;
        }
        case '<': {
            rd_ws();
            const char *q = rd.pos;
            while (name_ch((unsigned char)*q)) q++;
            size_t nl = (size_t)(q - rd.pos);
            const char *vn = bare_name(rd.pos, &nl);  // geo.Circulo se lee como Circulo
            const char *v = d + 1;
            for (int64_t tag = 0;; tag++) {
                const char *paren = strchr(v, '(');
                if ((size_t)(paren - v) == nl && nl && strncmp(v, vn, nl) == 0) {
                    *(int64_t *)dst = tag;
                    rd.pos = q;
                    rd_ws();
                    // Sin campos, el paréntesis es opcional: Vacio o Vacio()
                    if (paren[1] == ')' && *rd.pos != '(') return;
                    rd_value(paren, (unsigned char *)dst + 8);
                    return;
                }
                v = desc_skip(paren);
                if (*v == '>') break;
                v++;
            }
            rd_fail(M("una variante del enum"));
            return;
        }
        case '(': {
            // Una tupla, (1, "a"), se lee siempre por posición (sus campos son 0, 1...).
            bool tupla = d[1] == '0' && d[2] == ':';
            if (!tupla && (rd.flex || struct_by_name())) {
                rd_struct_named(d, dst, rd.flex);
                return;
            }
            while (name_ch((unsigned char)*rd.pos)) rd.pos++;
            rd_expect('(', M("'(' (un struct)"));
            size_t off = 0;
            const char *f = d + 1;
            bool first = true;
            while (*f != ')') {
                const char *colon = strchr(f, ':');
                size_t fs, fa, fl = (size_t)(colon - f);
                const char *fd = colon + 1;
                desc_layout(fd, &fs, &fa);
                off = (off + fa - 1) / fa * fa;
                if (!first) rd_expect(',', M("',' entre campos"));
                first = false;
                rd_ws();
                // "campo:" es opcional, pero si está tiene que ser el que corresponde
                const char *q = rd.pos;
                while (*q == '_' || isalnum((unsigned char)*q) || (unsigned char)*q >= 0x80) q++;
                const char *r = q;
                while (*r == ' ' || *r == '\t') r++;
                if (q != rd.pos && *r == ':') {
                    if ((size_t)(q - rd.pos) != fl || strncmp(rd.pos, f, fl) != 0) {
                        char what[120];
                        snprintf(what, sizeof what, M("el campo '%.*s'"), (int)fl, f);
                        rd_fail(what);
                    }
                    rd.pos = r + 1;
                }
                rd_value(fd, (unsigned char *)dst + off);
                off += fs;
                f = desc_skip(fd);
                if (*f == ',') f++;
            }
            rd_expect(')', M("')' (faltan o sobran campos)"));
            return;
        }
    }
}

bool duna_file_get(const char *name, const char *desc, void *dst) {
    size_t nl = strlen(name);
    for (int i = rd.n - 1; i >= 0; i--) {  // si se repite, vale la última
        size_t en = rd.e[i].nlen;
        const char *e = bare_name(rd.e[i].name, &en);  // geo.Puntos se lee como Puntos
        if (en != nl || strncmp(e, name, nl) != 0) continue;
        rd.pos = rd.e[i].val;
        rd.vline = rd.e[i].line;
        size_t sz, al;
        desc_layout(desc, &sz, &al);
        memset(dst, 0, sz);
        if (rd.flex) {  // si el dato cambió tanto que no se puede leer, vuelve a su valor inicial
            duna_jmp_buf salto;
            rd.suave = &salto;
            bool ok = DUNA_SETJMP(salto) == 0;
            if (ok) {
                rd_value(desc, dst);
                rd_ws();
                ok = *rd.pos == 0;
            }
            rd.suave = NULL;
            return ok;
        }
        rd_value(desc, dst);
        rd_ws();
        if (*rd.pos) rd_fail(M("el fin de la línea"));
        return true;
    }
    return false;
}
