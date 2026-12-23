// Parte del runtime de Duna (se incluye en duna_rt.c, una sola unidad de compilación).
// Sonido: play_sound, load_sound y el mezclador (Sounds, Mixer, Playing).

// ---- sonido: play_sound(muestras), stop_sounds(), load_sound(ruta)
void duna_play_sound(const float *p, int64_t n, int64_t line) {
    if (vt_sonar(p, n)) return;
    char m[400];
    snprintf(m, sizeof m, M("línea %lld: %s"), (long long)line, vt_error());
    failure(m);
}

void duna_stop_sounds(void) { vt_callar(); }

void *duna_load_sound(const char *pp, int64_t pn, int64_t line, DunaSlice *o) {
    char *path = cpath(pp, pn);
    float *xs;
    int64_t n;
    o->p = NULL;
    o->len = 0;
    bool ok = vt_cargar_wav(path, &xs, &n);
    free(path);
    if (!ok) {
        const char *m = vt_error();
        size_t k = strlen(m);
        char *d = scratch_bytes((int64_t)k);
        memcpy(d, m, k);
        return duna_make_err(d, (int64_t)k, line);
    }
    float *c = (float *)scratch_bytes(n * 4);
    if (n) memcpy(c, xs, (size_t)n * 4);
    vt_liberar(xs);
    o->p = c;
    o->len = n;
    return NULL;
}

static void al_pulsar(const char *nombre) {
    if (!USED(SYS_TECLA)) return;
    publish_text(SYS_TECLA, nombre, strlen(nombre));
    wave_from(SYS_TECLA, nombre, (int)strlen(nombre));
}

// Para probar un juego sin tocarlo: DUNA_FRAMES=N termina el programa después del
// cuadro N (como exit(), así que DUNA_CAPTURE guarda ese cuadro), y DUNA_KEYS
// aprieta teclas inventadas en rangos de cuadros: "30-120:w;100-140:w+e" aprieta w
// del cuadro 30 al 120, y w y e del 100 al 140 (en Keys, y en Key al empezar).
typedef struct {
    int64_t desde, hasta;
    char *tecla;
} TeclaInventada;
static TeclaInventada *inventadas;
static int ninventadas;
static int64_t limite_cuadros;

static void leer_pruebas(void) {
    const char *f = getenv("DUNA_FRAMES");
    if (f && *f) limite_cuadros = atoll(f);
    const char *k = getenv("DUNA_KEYS");
    if (!k || !*k) return;
    char *todo = strdup(k), *guardado = NULL;
    for (char *r = strtok_r(todo, ";", &guardado); r; r = strtok_r(NULL, ";", &guardado)) {
        long long a = 0, b = 0;
        int usado = 0;
        if (sscanf(r, " %lld-%lld:%n", &a, &b, &usado) < 2 || usado == 0) {
            fprintf(stderr, M("DUNA_KEYS: no entiendo '%s' (es desde-hasta:tecla+tecla;...)\n"), r);
            continue;
        }
        char *g2 = NULL;
        for (char *t = strtok_r(r + usado, "+", &g2); t; t = strtok_r(NULL, "+", &g2)) {
            TeclaInventada *x = realloc(inventadas, (size_t)(ninventadas + 1) * sizeof *x);
            if (!x) break;
            inventadas = x;
            inventadas[ninventadas++] = (TeclaInventada){a, b, strdup(t)};
        }
    }
}

static void publicar_teclas(void) {
    const char *ns[64];
    int n = vt_teclas(ns, 64);
    for (int i = 0; i < ninventadas && n < 64; i++) {
        TeclaInventada *t = &inventadas[i];
        if (cuadros < t->desde || cuadros > t->hasta) continue;
        const char *dos[2] = {vt_generica(t->tecla), t->tecla};  // left_shift también es shift
        for (int k = 0; k < 2; k++) {
            bool ya = !dos[k];
            for (int j = 0; j < n && !ya; j++) ya = strcmp(ns[j], dos[k]) == 0;
            if (!ya && n < 64) ns[n++] = dos[k];
        }
        if (cuadros == t->desde) al_pulsar(vt_pulsacion(t->tecla));
    }
    SysStr *antes = teclas_buf[teclas_ix];
    bool igual = n == nteclas_antes;
    for (int i = 0; i < n && igual; i++) igual = antes[i].p == ns[i];
    if (igual) return;
    teclas_ix ^= 1;
    SysStr *xs = teclas_buf[teclas_ix];
    for (int i = 0; i < n; i++) xs[i] = (SysStr){ns[i], (int64_t)strlen(ns[i])};
    DunaSlice *slot = duna_sys_ptr[SYS_TECLAS];
    slot->p = xs;
    slot->len = n;
    nteclas_antes = n;
    duna_changed(duna_sys_slot[SYS_TECLAS]);
}

static void publicar_raton(void) {
    VtRaton r;
    vt_raton(&r);
    if (memcmp(&r, &raton_antes, sizeof r) == 0) return;
    raton_antes = r;
    memcpy(duna_sys_ptr[SYS_RATON], &r, sizeof r);
    duna_changed(duna_sys_slot[SYS_RATON]);
    duna_publish(duna_sys_slot[SYS_RATON], &r, (int64_t)sizeof r);
}

// Window: el tamaño real de la ventana, si está en pantalla completa, si tiene el foco
// y cómo es el monitor.
static void publicar_ventana(void) {
    if (!USED(SYS_VENTANA)) return;
    VtVentana v;
    vt_estado(&v);
    if (memcmp(&v, &ventana_antes, sizeof v) == 0) return;
    ventana_antes = v;
    memcpy(duna_sys_ptr[SYS_VENTANA], &v, sizeof v);
    duna_changed(duna_sys_slot[SYS_VENTANA]);
    duna_publish(duna_sys_slot[SYS_VENTANA], &v, (int64_t)sizeof v);
}

static int nombre_cmp(const void *a, const void *b) {
    const SysEnv *x = a, *y = b;
    return (int)duna_str_cmp(x->k.p, x->k.len, y->k.p, y->k.len);
}

// KeyNames, un [string: string] (ordenado por clave, como Env): cómo se llama cada tecla
// de Keys en el teclado de quien usa el programa.
static void publicar_nombres(void) {
    if (!USED(SYS_NOMBRES) || !vt_teclado_cambio()) return;
    int ix = nombres_ix ^ 1;
    VtNombreTecla *ns = nombres_tec[ix];
    memset(ns, 0, sizeof nombres_tec[ix]);
    int n = vt_nombres_teclas(ns, VT_NOMBRES);
    if (memcmp(ns, nombres_tec[nombres_ix], sizeof nombres_tec[ix]) == 0) return;
    nombres_ix = ix;
    SysEnv *es = nombres_ent[ix];
    for (int i = 0; i < n; i++)
        es[i] = (SysEnv){{ns[i].tecla, (int64_t)strlen(ns[i].tecla)}, {ns[i].nombre, (int64_t)strlen(ns[i].nombre)}};
    qsort(es, (size_t)n, sizeof *es, nombre_cmp);
    DunaSlice *slot = duna_sys_ptr[SYS_NOMBRES];
    slot->p = es;
    slot->len = n;
    duna_changed(duna_sys_slot[SYS_NOMBRES]);
}

static void publicar_toques(void) {
    VtToque ts[16];
    int n = vt_toques(ts, 16);
    if (n == ntoques_antes && memcmp(ts, toques_buf[toques_ix], (size_t)n * sizeof ts[0]) == 0) return;
    toques_ix ^= 1;
    memcpy(toques_buf[toques_ix], ts, (size_t)n * sizeof ts[0]);
    DunaSlice *slot = duna_sys_ptr[SYS_TOQUES];
    slot->p = toques_buf[toques_ix];
    slot->len = n;
    ntoques_antes = n;
    duna_changed(duna_sys_slot[SYS_TOQUES]);
}

static void publicar_mandos(void) {
    if (!USED(SYS_MANDOS)) return;
    VtMando ms[VT_MANDOS];
    int n = vt_mandos(ms, VT_MANDOS, cuadros);
    int ix = mandos_ix ^ 1;
    Pad *ps = mandos_buf[ix];
    for (int i = 0; i < n; i++) {
        VtMando *m = &ms[i];
        char *nombre = nombres_buf[ix][i];
        snprintf(nombre, sizeof nombres_buf[ix][i], "%s", m->nombre);
        for (int b = 0; b < m->nbotones; b++) botones_buf[ix][i][b] = (SysStr){m->botones[b], (int64_t)strlen(m->botones[b])};
        ps[i] = (Pad){m->id, {nombre, (int64_t)strlen(nombre)}, m->ix, m->iy, m->dx, m->dy, m->gi, m->gd,
                      {botones_buf[ix][i], m->nbotones}};
    }
    // ¿Igual que lo publicado? (los nombres de los botones son siempre los mismos punteros)
    bool igual = n == nmandos_antes;
    for (int i = 0; i < n && igual; i++) {
        Pad *a = &mandos_buf[mandos_ix][i], *b = &ps[i];
        igual = a->id == b->id && a->ix == b->ix && a->iy == b->iy && a->dx == b->dx && a->dy == b->dy &&
                a->gi == b->gi && a->gd == b->gd && a->botones.len == b->botones.len &&
                strcmp(nombres_buf[mandos_ix][i], nombres_buf[ix][i]) == 0 &&
                memcmp(a->botones.p, b->botones.p, (size_t)a->botones.len * sizeof(SysStr)) == 0;
    }
    if (igual) return;
    mandos_ix = ix;
    DunaSlice *slot = duna_sys_ptr[SYS_MANDOS];
    slot->p = ps;
    slot->len = n;
    nmandos_antes = n;
    duna_changed(duna_sys_slot[SYS_MANDOS]);
}

void duna_vibrar(int64_t mando, double grave, double agudo, double segundos) {
    vt_vibrar(mando, grave, agudo, (int64_t)(segundos * 1000.0));
}

// ---- el mezclador: Sounds y Mixer los escribe el programa; Playing lo publica el runtime
typedef struct {
    DunaSlice muestras;  // []f32
    int64_t canales, hz;
} DunaSonido;
typedef struct {
    int64_t id, sonido;
    double volumen, balance, tono;
    bool repetir;
} DunaVoz;
typedef struct {
    int64_t id, parte;
    double volumen, balance;
    DunaSlice muestras;
    int64_t canales, hz;
} DunaFlujo;
typedef struct {
    DunaSlice voces, flujos;
} DunaMezcla;
#define MAX_SONANDO 1024
static VtSonando sonando_buf[2][MAX_SONANDO];  // como teclas_buf
static int sonando_ix;
static int64_t nsonando_antes;

// Lo que el programa escribió en Sounds y Mixer, al mezclador (después de cada oleada).
static void aplicar_audio(void) {
    if (sonidos_nuevos) {
        sonidos_nuevos = false;
        const DunaSlice *s = duna_sys_ptr[SYS_SONIDOS];
        const DunaSonido *ds = s->p;
        VtSonido *vs = malloc((size_t)(s->len ? s->len : 1) * sizeof *vs);
        if (!vs) fatal(M("no hay memoria para los sonidos"));
        for (int64_t i = 0; i < s->len; i++) vs[i] = (VtSonido){ds[i].muestras.p, ds[i].muestras.len, (int)ds[i].canales, ds[i].hz};
        bool ok = vt_mezcla_sonidos(vs, s->len);
        free(vs);
        if (!ok) fatal(vt_error());
    }
    if (mezcla_nueva) {
        mezcla_nueva = false;
        const DunaMezcla *m = duna_sys_ptr[SYS_MEZCLA];
        const DunaVoz *dv = m->voces.p;
        const DunaFlujo *df = m->flujos.p;
        VtVoz *vs = malloc((size_t)(m->voces.len ? m->voces.len : 1) * sizeof *vs);
        VtFlujo *fs = malloc((size_t)(m->flujos.len ? m->flujos.len : 1) * sizeof *fs);
        if (!vs || !fs) fatal(M("no hay memoria para los sonidos"));
        for (int64_t i = 0; i < m->voces.len; i++)
            vs[i] = (VtVoz){dv[i].id, dv[i].sonido, dv[i].volumen, dv[i].balance, dv[i].tono, dv[i].repetir};
        for (int64_t i = 0; i < m->flujos.len; i++)
            fs[i] = (VtFlujo){df[i].id,           df[i].parte,         df[i].volumen,      df[i].balance,
                              df[i].muestras.p,   df[i].muestras.len,  (int)df[i].canales, df[i].hz};
        bool ok = vt_mezcla(vs, m->voces.len, fs, m->flujos.len);
        free(vs);
        free(fs);
        if (!ok) fatal(vt_error());
    }
}

// Publica Playing si cambió; devuelve si cambió.
static bool publicar_sonando(void) {
    if (!USED(SYS_SONANDO)) return false;
    int ix = sonando_ix ^ 1;
    int64_t n = vt_mezcla_estado(sonando_buf[ix], MAX_SONANDO);
    bool igual = n == nsonando_antes;
    for (int64_t i = 0; i < n && igual; i++) {
        const VtSonando *a = &sonando_buf[ix][i], *b = &sonando_buf[sonando_ix][i];
        igual = a->id == b->id && a->tiempo == b->tiempo && a->en_cola == b->en_cola && a->termino == b->termino;
    }
    if (igual) return false;
    sonando_ix = ix;
    DunaSlice *slot = duna_sys_ptr[SYS_SONANDO];
    slot->p = sonando_buf[ix];
    slot->len = n;
    nsonando_antes = n;
    duna_changed(duna_sys_slot[SYS_SONANDO]);
    return true;
}

static bool ya_mostrado;  // ya se mostró un cuadro: se puede repetir si hay que repintar

static void mostrar_gpu(void) {
    bool repetir = vt_repintar() && ya_mostrado;
    if (!pantalla_nueva && !gpu_nueva && !dibujo_nuevo && !repetir) return;
    ya_mostrado = true;
    char e[300];
    if (gpu_nueva) {
        gpu_nueva = false;
        if (!ss_recursos(duna_sys_ptr[SYS_GPU], e, sizeof e)) fatal(e);
    }
    if (pantalla_nueva) pantalla_vieja = false;
    pantalla_nueva = dibujo_nuevo = false;
    static const DunaSlice nada;
    const DunaSlice *s = pantalla_vieja ? &nada : duna_sys_ptr[SYS_PANTALLA];
    // Pantalla es opcional en modo gpu: si el programa no la escribe, no hay capa.
    if (s->len != 0 && s->len != ventana_w * ventana_h) {
        char m[200];
        snprintf(m, sizeof m, M("Pantalla tiene %lld píxeles, pero la ventana es de %lld × %lld = %lld"),
                 (long long)s->len, (long long)ventana_w, (long long)ventana_h, (long long)(ventana_w * ventana_h));
        fatal(m);
    }
    if (!ss_cuadro(duna_sys_ptr[SYS_DIBUJO], duna_sys_ptr[SYS_PASADAS], s->len ? s->p : NULL, e, sizeof e)) fatal(e);
}

static void mostrar_cuadro(void) {
    if (modo_gpu) {
        mostrar_gpu();
        return;
    }
    bool repetir = vt_repintar() && ya_mostrado;
    if (!pantalla_nueva && (!repetir || pantalla_vieja)) return;
    pantalla_vieja = false;
    pantalla_nueva = false;
    ya_mostrado = true;
    DunaSlice *s = duna_sys_ptr[SYS_PANTALLA];
    if (s->len != ventana_w * ventana_h) {
        char m[200];
        snprintf(m, sizeof m, M("Pantalla tiene %lld píxeles, pero la ventana es de %lld × %lld = %lld"),
                 (long long)s->len, (long long)ventana_w, (long long)ventana_h, (long long)(ventana_w * ventana_h));
        fatal(m);
    }
    vt_presentar(s->p);
}

static void cambiar_cuadro(int w, int h) {
    if (!vt_cuadro(w, h)) fatal(vt_error());
    if (modo_gpu) ss_cambiar(w, h);
    ventana_w = w;
    ventana_h = h;
    pantalla_vieja = !pantalla_nueva;
}

// Lo que escribió el programa y, si llamó a frame_size, el tamaño nuevo. En la misma
// oleada algunos procesos pudieron dibujar todavía con el tamaño anterior: ese cuadro se
// muestra como es, y el tamaño cambia después.
static void mostrar_pantalla(void) {
    int64_t p = atomic_exchange(&cuadro_pedido, 0);
    int w = (int)(p >> 32), h = (int)(p & 0x7FFFFFFF);
    if (!p || (w == ventana_w && h == ventana_h)) {
        mostrar_cuadro();
        return;
    }
    int64_t n = ((DunaSlice *)duna_sys_ptr[SYS_PANTALLA])->len;
    bool antes = pantalla_nueva && n != (int64_t)w * h && n == ventana_w * ventana_h;
    if (antes) mostrar_cuadro();
    cambiar_cuadro(w, h);
    if (!antes) mostrar_cuadro();
}

static void paso_ventana(void) {
    if (!vt_eventos(al_pulsar)) {  // el usuario cerró la ventana: el programa termina
        fflush(stdout);
        memory_report();
        exit(any_failed ? 101 : 0);
    }
    double t = now();
    if (t < proximo_cuadro) return;
    cuadros++;  // antes del inicializador: el orden dentro de { } no está definido
    struct {
        int64_t numero;
        double dt;
    } c = {cuadros, cuadros == 1 ? 1.0 / vt_hz() : t - ultimo_cuadro};
    ultimo_cuadro = t;
    publicar_ventana();
    publicar_nombres();
    publicar_teclas();
    publicar_raton();
    publicar_toques();
    publicar_mandos();
    publicar_sonando();
    memcpy(duna_sys_ptr[SYS_CUADRO], &c, sizeof c);
    duna_changed(duna_sys_slot[SYS_CUADRO]);
    duna_publish(duna_sys_slot[SYS_CUADRO], &c, (int64_t)sizeof c);
    wave_from(SYS_CUADRO, NULL, 0);
    mostrar_pantalla();
    if (limite_cuadros > 0 && cuadros >= limite_cuadros) {  // DUNA_FRAMES
        fflush(stdout);
        memory_report();
        exit(any_failed ? 101 : 0);
    }
    proximo_cuadro += 1.0 / vt_hz();
    if (proximo_cuadro < now()) proximo_cuadro = now();  // atrasado: no acumular
}
