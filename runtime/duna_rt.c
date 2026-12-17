// Runtime de Duna: arenas, planificador de procesos en paralelo, ticks, impresión.
//
// El compilador genera tablas con los procesos ordenados por nivel: los procesos
// de un mismo nivel no comparten datos que se escriban, así que pueden correr a
// la vez. El runtime:
//   1. llama a duna_program_init() (el bloque init),
//   2. ejecuta "oleadas": recorre los niveles en orden; los procesos pendientes de
//      un nivel corren en paralelo (los "exclusivos" —load, exit, unsafe...— corren
//      solos, después). Cuando un proceso escribe un dato, marca como pendientes
//      a los que dependen de él,
//   3. cuando no queda nada pendiente, duerme hasta el próximo tick,
//   4. termina cuando no hay nada pendiente ni ticks activos (o con exit()).
//
// La salida de los procesos que corren en paralelo se guarda en un buffer por
// proceso y se imprime en el orden de la tabla: el resultado es determinista.
// DUNA_THREADS=n fija la cantidad de hilos (1 = todo secuencial).
//
// Fallos: si un proceso falla (error(...), try o un pánico como un índice fuera de
// rango), la activación se abandona con longjmp y sus escrituras no se publican.
// El supervisor aplica lo que init indicó con start (stop por defecto). El programa
// termina con código 101 si algún proceso se detuvo por un fallo.
#define _GNU_SOURCE
#ifdef _WIN32
// Windows (MinGW-w64): hilos con winpthreads, red con Winsock, consola con la API
// de Windows. Lo propio de cada sistema está en bloques #ifdef _WIN32.
#define _WIN32_WINNT 0x0A00
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <mmsystem.h>
#include <shellapi.h>
#include <fcntl.h>
#include <io.h>
#include <locale.h>
#endif
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <setjmp.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

#include "idioma.h"
#include "sandstorm.h"
#include "ventana.h"
#ifndef _WIN32
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <termios.h>
#endif

#include "salida_jit.h"

// Escribir a un cliente que se fue no debe matar el programa con SIGPIPE: en Linux
// y los BSD, MSG_NOSIGNAL en cada envío; en macOS, SO_NOSIGPIPE en cada socket; si
// no hay ninguna de las dos, se ignora SIGPIPE al empezar a escuchar.
#ifdef MSG_NOSIGNAL
#define DUNA_NOSIGNAL MSG_NOSIGNAL
#else
#define DUNA_NOSIGNAL 0
#endif

#ifdef _WIN32
typedef SOCKET sock_t;
#define BAD_SOCK INVALID_SOCKET
#define sock_close closesocket
typedef WSAPOLLFD pollfd_t;
// Un fallo vuelve al punto de la activación con __builtin_longjmp, que solo
// restaura registros: el longjmp de MinGW desenrolla la pila con SEH y necesita
// información de desenrollado en cada marco.
typedef void *duna_jmp_buf[5];
#define DUNA_SETJMP(b) __builtin_setjmp(b)
#define DUNA_LONGJMP(b) __builtin_longjmp(b, 1)
// malloc de Windows ya devuelve memoria alineada a 16 en 64 bits (y se libera con free).
#define alloc16(n) malloc(n)
#else
typedef int sock_t;
#define BAD_SOCK (-1)
#define sock_close close
typedef struct pollfd pollfd_t;
typedef jmp_buf duna_jmp_buf;
#define DUNA_SETJMP(b) setjmp(b)
#define DUNA_LONGJMP(b) longjmp(b, 1)
#ifdef __ANDROID__
// Termux compila para Android 7 (API 24), y aligned_alloc llegó en la API 28. El
// malloc de Android ya devuelve memoria alineada a 16 en 64 bits.
#define alloc16(n) malloc(n)
#else
#define alloc16(n) aligned_alloc(16, n)
#endif
#endif

typedef struct {
    void *p;
    int64_t len;
} DunaSlice;

typedef struct {
    const char *p;
    int64_t len;
} DunaStr;

static char *scratch_bytes(int64_t n);
static char *cpath(const char *p, int64_t n);
void *duna_make_err(const char *p, int64_t n, int64_t line);
void duna_map_sort(DunaSlice *m, int64_t esz, const char *kd);

// ---- tablas generadas por el compilador
#ifdef DUNA_JIT
#include "programa_jit.h"
#else
extern const int64_t duna_nprocs;
extern void (*const duna_procs[])(void);
extern bool (*const duna_guards[])(void);
extern const int64_t duna_tick_ms[];
extern const uint64_t duna_proc_arenas[];
extern const char *const duna_proc_names[];
extern const int64_t duna_proc_level[];
extern const int64_t duna_proc_flags[];
extern const int64_t duna_nslots;
extern const int64_t duna_slot_trig_off[];
extern const int64_t duna_slot_trig[];
extern const char *const duna_slot_names[];
extern const int64_t duna_narenas;
extern const char *const duna_arena_names[];
extern const int64_t duna_neach;
extern const int64_t duna_each_slot[];
extern const int64_t duna_each_proc[];
extern const int64_t duna_each_size[];
extern void *const duna_each_buf[];
extern void **const duna_each_base[];
extern void duna_program_init(void);
#endif

#define FLAG_EXCLUSIVE 1
#define FLAG_START 2  // on start: corre cada vez que arranca
#define FLAG_NEXT 4   // on next: corre de nuevo apenas termina su oleada
#define FLAG_BACKGROUND 8  // background: calcula en otro hilo y publica en su propia oleada
#define FLAG_REPEAT 16     // changed, when o start: un pedido mientras calcula de fondo se repite al terminar
#define FLAG_AFTER 32      // after(t): su temporizador vence una sola vez (se rearma con cada start)
enum { ON_ERROR_STOP, ON_ERROR_CONTINUE, ON_ERROR_EXIT };

// Con -DDUNA_HELGRIND la sincronización se describe a Helgrind mediante anotaciones
// (útil con libcs como musl, cuyos mutex y condvars Helgrind no intercepta).
#ifdef DUNA_HELGRIND
#include <valgrind/helgrind.h>
#define HB_BEFORE(x) ANNOTATE_HAPPENS_BEFORE(x)
#define HB_AFTER(x) ANNOTATE_HAPPENS_AFTER(x)
#else
#define HB_BEFORE(x) ((void)(x))
#define HB_AFTER(x) ((void)(x))
#endif

static void mu_lock(pthread_mutex_t *m) {
    pthread_mutex_lock(m);
    HB_AFTER(m);
}
static void mu_unlock(pthread_mutex_t *m) {
    HB_BEFORE(m);
    pthread_mutex_unlock(m);
}
static void cond_wait(pthread_cond_t *c, pthread_mutex_t *m) {
    HB_BEFORE(m);
    pthread_cond_wait(c, m);
    HB_AFTER(m);
}

static _Thread_local int64_t current = -1;

// ---------------------------------------------------------------- salida

typedef struct {
    char *p;
    size_t len, cap;
} Buf;

static Buf *outbufs;                  // uno por proceso
static Buf *trbufs;                   // DUNA_TRACE: los datos que cambió cada proceso
static int64_t *nruns, *nskipped;     // activaciones y when falsos, desde el último after_run
static _Thread_local Buf *tl_out;     // NULL: escribir directo a stdout

static void buf_add(Buf *b, const char *s, size_t n) {
    if (n == 0) return;  // con b->p todavía NULL, memcpy(NULL, s, 0) es indefinido
    if (b->len + n > b->cap) {
        size_t c = b->cap ? b->cap * 2 : 256;
        while (c < b->len + n) c *= 2;
        b->p = realloc(b->p, c);
        if (!b->p) abort();
        b->cap = c;
    }
    memcpy(b->p + b->len, s, n);
    b->len += n;
}

static void out(const char *s, size_t n) {
    Buf *b = tl_out;
    if (!b) {
        fwrite(s, 1, n, stdout);
        return;
    }
    buf_add(b, s, n);
}

static void flush_buf(Buf *b) {
    if (b->len) fwrite(b->p, 1, b->len, stdout);
    b->len = 0;
}

// ---------------------------------------------------------------- idioma

static int idioma = -1;  // -1: sin decidir; 0: inglés; 1: español

static int empieza_es(const char *s) { return s && (s[0] == 'e' || s[0] == 'E') && (s[1] == 's' || s[1] == 'S'); }

static int en_espanol(void) {
    if (idioma < 0) {
        const char *d = getenv("DUNA_LANG"), *v = NULL;
        if (d && *d) {
            idioma = empieza_es(d);
        } else {
            // La primera que diga un idioma ("C" y "POSIX" no dicen ninguno).
            const char *ks[] = {"LC_ALL", "LC_MESSAGES", "LANG"};
            for (int k = 0; k < 3; k++) {
                v = getenv(ks[k]);
                if (v && *v && strncmp(v, "C.", 2) != 0 && strcmp(v, "C") != 0 && strcmp(v, "POSIX") != 0) break;
                v = NULL;
            }
            if (v) idioma = empieza_es(v);
#ifdef _WIN32
            else idioma = (GetUserDefaultUILanguage() & 0x3ff) == 0x0a;  // LANG_SPANISH
#else
            else idioma = 0;
#endif
        }
    }
    return idioma == 1;
}

const char *duna_M(const char *es) {
    static const char *const tabla[][2] = {
#include "mensajes_en.inc"
    };
    if (en_espanol()) return es;
    for (size_t i = 0; i < sizeof tabla / sizeof tabla[0]; i++)
        if (strcmp(tabla[i][0], es) == 0) return tabla[i][1];
    return es;
}

// La pila alterna para el desbordamiento de pila (ver on_segv), en cada hilo.
#if !defined(_WIN32) && !defined(__ANDROID__) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
static void pila_alterna(void);
#define PILA_ALTERNA_HILO() pila_alterna()
#else
#define PILA_ALTERNA_HILO() ((void)0)
#endif

static void fatal(const char *msg) {
    if (tl_out) flush_buf(tl_out);
    fflush(stdout);
    fprintf(stderr, M("\nerror en tiempo de ejecución"));
    if (current >= 0) fprintf(stderr, M(" (proceso '%s')"), duna_proc_names[current]);
    fprintf(stderr, ": %s\n", msg);
    _exit(101);
}

// Dentro de un proceso, un fallo vuelve a run_once; fuera (init), termina el programa.
static _Thread_local duna_jmp_buf *fail_jmp;
static _Thread_local char fail_msg[320];

static void failure(const char *msg) {
    if (fail_jmp) {
        snprintf(fail_msg, sizeof fail_msg, "%s", msg);
        DUNA_LONGJMP(*fail_jmp);
    }
    fatal(msg);
}

typedef struct {
    const char *msg;
    int64_t len, line;
} DunaErr;

void duna_fail(const DunaErr *e) {
    char m[300];
    snprintf(m, sizeof m, M("línea %lld: %.*s"), (long long)e->line, (int)e->len, e->msg);
    failure(m);
}

// ---------------------------------------------------------------- arenas
// Cada arena es una lista de bloques; reservar es avanzar un puntero.
// Descargar una arena libera toda su memoria de una vez. La arena 0 (temporal)
// es propia de cada hilo; las demás se protegen con un mutex.

typedef struct Chunk {
    struct Chunk *next;
    size_t cap, used;
    // La última reserva del bloque: dónde empieza y cuántos bytes se pidieron (sin
    // redondear). Lo usa scratch_extend para agrandarla en su lugar.
    size_t last_off, last_len;
} Chunk;

#define NO_LAST ((size_t)-1)

// Con AddressSanitizer (tests/sanitize.sh), la parte libre de cada bloque queda
// envenenada: leer o escribir después de la última reserva, o en el relleno hasta
// múltiplo de 16, se detecta aunque la memoria sea del mismo malloc.
#if defined(__SANITIZE_ADDRESS__)
#include <sanitizer/asan_interface.h>
#define VIVO(p, n) ASAN_UNPOISON_MEMORY_REGION((p), (n))
#define MUERTO(p, n) ASAN_POISON_MEMORY_REGION((p), (n))
#else
#define VIVO(p, n) ((void)(p), (void)(n))
#define MUERTO(p, n) ((void)(p), (void)(n))
#endif

#define HDR ((sizeof(Chunk) + 15) & ~(size_t)15)
#define MAX_ARENAS 64

static Chunk *arena_head[MAX_ARENAS];
static pthread_mutex_t arena_mu[MAX_ARENAS];
static _Thread_local Chunk *scratch;
static uint64_t loaded_mask = 1;  // la arena 0 (temporal) siempre está cargada

static void *bump(Chunk **head, size_t n, size_t exacto) {
    Chunk *c = *head;
    if (!c || c->used + n > c->cap) {
        size_t cap = c ? c->cap * 2 : 64 * 1024;
        while (cap < n) cap *= 2;
        Chunk *nc = malloc(HDR + cap);
        if (!nc) fatal(M("sin memoria"));
        nc->next = c;
        nc->cap = cap;
        nc->used = 0;
        MUERTO((unsigned char *)nc + HDR, cap);
        *head = c = nc;
    }
    void *p = (unsigned char *)c + HDR + c->used;
    VIVO(p, exacto);
    c->last_off = c->used;
    c->last_len = n;
    c->used += n;
    return p;
}

void *duna_alloc(int64_t a, int64_t bytes) {
    size_t n = ((size_t)(bytes > 0 ? bytes : 0) + 15) & ~(size_t)15;
    if (a == 0) {
        void *p = bump(&scratch, n, (size_t)(bytes > 0 ? bytes : 0));
        scratch->last_len = (size_t)(bytes > 0 ? bytes : 0);
        return p;
    }
    mu_lock(&arena_mu[a]);
    void *p = bump(&arena_head[a], n, (size_t)(bytes > 0 ? bytes : 0));
    mu_unlock(&arena_mu[a]);
    return p;
}

// n elementos de esz bytes en la memoria temporal. El largo puede venir del programa
// (range(n) |> map(...)): si n × esz no entra en 64 bits, falla en vez de reservar
// de menos y escribir fuera.
void *duna_alloc_n(int64_t a, int64_t n, int64_t esz) {
    if (n < 0 || (esz > 0 && n > INT64_MAX / esz)) failure(M("sin memoria"));
    return duna_alloc(a, n * esz);
}

// Memoria que dura todo el programa: las constantes de tipo slice o diccionario,
// que se calculan una sola vez.
void *duna_alloc_fijo(int64_t bytes) {
    void *p = malloc(bytes > 0 ? (size_t)bytes : 1);
    if (!p) fatal(M("sin memoria"));
    return p;
}

// Vacía una lista de bloques conservando el más grande (el más reciente).
static void chunks_reset(Chunk *c) {
    if (!c) return;
    Chunk *r = c->next;
    while (r) {
        Chunk *nx = r->next;
        free(r);
        r = nx;
    }
    c->next = NULL;
    c->used = 0;
    c->last_off = NO_LAST;
    MUERTO((unsigned char *)c + HDR, c->cap);
}

// Los bloques de una arena que se descargó o se volvió a cargar dentro de un proceso
// (o del init): las variables locales del proceso pueden seguir apuntándolos, así
// que se liberan recién al terminar, junto con la memoria temporal.
static _Thread_local Chunk *retirados;

static void retirar(Chunk *c) {
    while (c) {
        Chunk *nx = c->next;
        c->next = retirados;
        retirados = c;
        c = nx;
    }
}

static void scratch_reset(void) {
    chunks_reset(scratch);
    while (retirados) {
        Chunk *nx = retirados->next;
        free(retirados);
        retirados = nx;
    }
}

// Un bucle de recursión de cola (una fn que se llama a sí misma al final) marca la
// memoria temporal al entrar. En la llamada de cola, lo único que pasa
// a la vuelta siguiente son los argumentos: duna_scratch_keep los copia, libera todo
// lo que se reservó en la vuelta y los vuelve a poner abajo. Así un bucle largo que
// arma un valor nuevo en cada vuelta (una simulación) no acumula memoria. El
// compilador solo lo usa si los argumentos no tienen punteros adentro (textos y
// slices de números o de structs de números).
static size_t round16(int64_t bytes);

typedef struct {
    Chunk *c;  // el bloque en uso al marcar (o NULL)
    size_t used, last_off, last_len;
} Marca;

void duna_scratch_mark(Marca *m) {
    m->c = scratch;
    m->used = scratch ? scratch->used : 0;
    m->last_off = scratch ? scratch->last_off : NO_LAST;
    m->last_len = scratch ? scratch->last_len : 0;
}

typedef struct {
    DunaSlice *v;  // el argumento (un texto o un slice), ya guardado en su variable
    int64_t esz;   // bytes por elemento
} Guardar;

void duna_scratch_keep(const Marca *m, const Guardar *g, int64_t k) {
    Chunk *head = scratch;
    if (!head) return;
    // La vuelta no reservó nada (lo común en un bucle de números): no hay nada que
    // liberar ni que mover. Es lo mismo que haría el camino largo.
    if (head == m->c && head->used == m->used) {
        head->last_off = m->last_off;
        head->last_len = m->last_len;
        return;
    }
    size_t piso = m->used;      // lo que queda en el bloque marcado
    int64_t cruza = -1, nuevos = 0;
    size_t total = 0;
    unsigned char *base = m->c ? (unsigned char *)m->c + HDR : NULL;
    // ¿Cada argumento es de esta vuelta? Lo de antes de la marca no se toca; uno que
    // empieza antes y crece más allá (acc + [x] en su lugar) sube el piso.
    // Un argumento que ya está al principio de lo que se libera (justo en el piso
    // del bloque marcado, o al principio del bloque más nuevo) se deja donde está: así
    // un acumulador que crece en su lugar (acc + [x]) no se copia en cada vuelta.
    bool fresco[16];
    int64_t en_cabeza = -1;
    if (k > 16) return;
    for (int64_t i = 0; i < k; i++) {
        fresco[i] = false;
        const unsigned char *p = g[i].v->p;
        size_t n = (size_t)(g[i].v->len * g[i].esz);
        if (!p || n == 0) continue;
        if (head != m->c && p == (unsigned char *)head + HDR) {
            en_cabeza = i;
            continue;
        }
        bool nuevo = false;
        for (Chunk *c = head; c && c != m->c; c = c->next)
            if (p >= (unsigned char *)c + HDR && p < (unsigned char *)c + HDR + c->cap) nuevo = true;
        if (!nuevo && base && p >= base && p < base + m->c->cap) {
            size_t off = (size_t)(p - base);
            if (off > m->used) nuevo = true;
            else if (off + n > piso) {
                piso = round16(off + n);
                cruza = i;
            }
        }
        if (nuevo) {
            fresco[i] = true;
            nuevos++;
            total += round16(n);
        }
    }
    unsigned char *tmp = NULL, pila[4096];
    if (nuevos) {
        tmp = total <= sizeof pila ? pila : malloc(total);
        if (!tmp) return;  // sin memoria para copiar: se deja todo como está
        size_t o = 0;
        for (int64_t i = 0; i < k; i++)
            if (fresco[i]) {
                memcpy(tmp + o, g[i].v->p, (size_t)(g[i].v->len * g[i].esz));
                o += round16((size_t)(g[i].v->len * g[i].esz));
            }
    }
    // Se libera: los bloques nuevos se vacían (se conserva el más reciente, el más
    // grande) y el bloque marcado vuelve a su piso.
    if (head != m->c) {
        Chunk *c = head->next;
        while (c && c != m->c) {
            Chunk *nx = c->next;
            free(c);
            c = nx;
        }
        head->next = m->c;
        head->used = 0;
        head->last_off = NO_LAST;
        MUERTO((unsigned char *)head + HDR, head->cap);
        if (en_cabeza >= 0) {  // se queda al principio del bloque, y puede seguir creciendo
            size_t n = (size_t)(g[en_cabeza].v->len * g[en_cabeza].esz);
            VIVO((unsigned char *)head + HDR, n);
            head->used = round16((int64_t)n);
            head->last_off = 0;
            head->last_len = n;
        }
    }
    if (m->c) {
        if (m->c->used > piso) MUERTO(base + piso, m->c->used - piso);
        m->c->used = piso;
        if (cruza >= 0 && piso == round16((size_t)((const unsigned char *)g[cruza].v->p - base) +
                                          (size_t)(g[cruza].v->len * g[cruza].esz))) {
            m->c->last_off = (size_t)((const unsigned char *)g[cruza].v->p - base);  // sigue pudiendo crecer
            m->c->last_len = (size_t)(g[cruza].v->len * g[cruza].esz);
        } else if (piso == m->used) {
            m->c->last_off = m->last_off;
            m->c->last_len = m->last_len;
        } else {
            m->c->last_off = NO_LAST;
        }
    }
    if (nuevos) {
        size_t o = 0;
        for (int64_t i = 0; i < k; i++)
            if (fresco[i]) {
                size_t n = (size_t)(g[i].v->len * g[i].esz);
                void *d = duna_alloc(0, (int64_t)n);
                memcpy(d, tmp + o, n);
                g[i].v->p = d;
                o += round16(n);
            }
        if (tmp != pila) free(tmp);
    }
}

// Cuántas veces se cargó o descargó cada arena: un trabajo de fondo no publica si
// una de sus arenas cambió mientras calculaba.
static uint64_t arena_gen[MAX_ARENAS];

void duna_arena_load(int64_t a) {
    arena_gen[a]++;
    retirar(arena_head[a]);  // no se reutilizan: una variable local puede seguir leyéndolos
    arena_head[a] = NULL;
    loaded_mask |= 1ull << a;
}

void duna_arena_unload(int64_t a) {
    arena_gen[a]++;
    retirar(arena_head[a]);
    arena_head[a] = NULL;
    loaded_mask &= ~(1ull << a);
}

// Con DUNA_MEMORY=1, al terminar se informa cuánta memoria reservó cada arena.
static size_t peak_reserved[MAX_ARENAS];

static void note_reserved(int64_t a) {
    size_t r = 0;
    for (Chunk *c = arena_head[a]; c; c = c->next) r += HDR + c->cap;
    if (r > peak_reserved[a]) peak_reserved[a] = r;
}

static void memory_report(void) {
    if (!getenv("DUNA_MEMORY")) return;
    fprintf(stderr, M("memoria por arena (KiB):\n  %-16s %12s %12s %12s\n"), "arena", M("en uso"), M("reservada"), "pico");
    for (int64_t a = 1; a <= duna_narenas; a++) {
        size_t used = 0, res = 0;
        for (Chunk *c = arena_head[a]; c; c = c->next) {
            used += c->used;
            res += HDR + c->cap;
        }
        fprintf(stderr, "  %-16s %12zu %12zu %12zu\n", duna_arena_names[a], used / 1024, res / 1024,
                peak_reserved[a] / 1024);
    }
}

static size_t round16(int64_t bytes) { return ((size_t)(bytes > 0 ? bytes : 0) + 15) & ~(size_t)15; }

// a + b sin copiar a: si a es exactamente lo último que se reservó en la memoria
// temporal de este hilo (mismo comienzo y mismo largo, así que no es un trozo de algo
// más grande) y el bloque tiene lugar, la reserva crece en su lugar. Lo que había en a
// no cambia: solo se escribe después de su final, donde no había nada. Convierte un
// fold que va agregando (acc + [x], acc + "x") de cuadrático en lineal.
static bool scratch_extend(const void *p, int64_t have, int64_t extra) {
    Chunk *c = scratch;
    if (!c || have <= 0 || extra <= 0 || c->last_off == NO_LAST) return false;
    if ((const unsigned char *)p != (unsigned char *)c + HDR + c->last_off || (size_t)have != c->last_len) return false;
    size_t nw = round16(have + extra);
    if (c->last_off + nw > c->cap) return false;
    c->used = c->last_off + nw;
    c->last_len = (size_t)(have + extra);
    VIVO((unsigned char *)c + HDR + c->last_off, c->last_len);
    return true;
}

// Si p es lo último que se reservó en la arena y hay espacio, lo agranda sin moverlo.
static bool grow_in_place(int64_t a, void *p, size_t old, size_t nw) {
    Chunk *c = arena_head[a];
    if (!c || (unsigned char *)p + old != (unsigned char *)c + HDR + c->used) return false;
    if (c->used - old + nw > c->cap) return false;
    c->used = c->used - old + nw;
    VIVO(p, nw);
    return true;
}

// Asegura que un buffer de la arena tenga lugar para n elementos. La capacidad se
// duplica (lo que queda abandonado en la arena suma menos que el bloque actual) y,
// si el bloque es el último de la arena, crece en su lugar. No conserva el contenido
// si se mueve.
static void grow_buf(void **buf, int64_t *cap, int64_t arena, int64_t n, int64_t esz) {
    if (n <= *cap && *buf) return;
    int64_t nc = *cap > INT64_MAX / 2 ? INT64_MAX : *cap * 2;
    if (nc < n) nc = n;
    if (nc < 4) nc = 4;
    if (esz > 0 && nc > INT64_MAX / esz) {  // como en duna_alloc_n
        if (n > INT64_MAX / esz) failure(M("sin memoria"));
        nc = n;
    }
    // Con el mutex de la arena: otros procesos pueden estar reservando en ella.
    mu_lock(&arena_mu[arena]);
    bool inplace = *buf && grow_in_place(arena, *buf, round16(*cap * esz), round16(nc * esz));
    if (!inplace) *buf = bump(&arena_head[arena], round16(nc * esz), round16(nc * esz));
    note_reserved(arena);
    mu_unlock(&arena_mu[arena]);
    *cap = nc;
}

// Cada dato slice tiene dos buffers en su arena: el publicado y uno de trabajo.
// Un proceso puede escribir su resultado directamente en el de trabajo.
void *duna_slot_reserve(void **wbuf, int64_t *wcap, int64_t arena, int64_t n, int64_t esz) {
    grow_buf(wbuf, wcap, arena, n, esz);
    return *wbuf;
}

// Publica un slice: si no está ya en el buffer de trabajo, lo copia ahí; después
// intercambia los buffers. El buffer publicado anterior no se toca hasta la próxima
// escritura del dato, así que los valores que apuntan a él siguen siendo válidos.
// Intercambia dos buffers con sus capacidades (publica el buffer de texto de trabajo).
void duna_bufs_swap(void **a, int64_t *ac, void **b, int64_t *bc) {
    void *p = *a;
    int64_t c = *ac;
    *a = *b;
    *ac = *bc;
    *b = p;
    *bc = c;
}

void duna_slot_commit(DunaSlice *slot, int64_t *cap, void **wbuf, int64_t *wcap, int64_t arena, void *data,
                      int64_t len, int64_t esz) {
    if (slot->p && data == slot->p) {  // el mismo valor que ya estaba publicado
        slot->len = len;
        return;
    }
    if (!*wbuf || data != *wbuf) {
        grow_buf(wbuf, wcap, arena, len, esz);
        if (len > 0) memmove(*wbuf, data, (size_t)(len * esz));
    }
    void *p = slot->p;
    int64_t c = *cap;
    slot->p = *wbuf;
    *cap = *wcap;
    *wbuf = p;
    *wcap = c;
    slot->len = len;
}

// ---------------------------------------------------------------- tiempo

#ifdef _WIN32
static LARGE_INTEGER qp_freq, qp0;

static void clock_start(void) {
    QueryPerformanceFrequency(&qp_freq);
    QueryPerformanceCounter(&qp0);
}

static double now(void) {
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (double)(c.QuadPart - qp0.QuadPart) / (double)qp_freq.QuadPart;
}

static long num_cores(void) {
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    return (long)si.dwNumberOfProcessors;
}
#else
static struct timespec t0;

static void clock_start(void) { clock_gettime(CLOCK_MONOTONIC, &t0); }

static double now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)(ts.tv_sec - t0.tv_sec) + (double)(ts.tv_nsec - t0.tv_nsec) * 1e-9;
}

static long num_cores(void) { return sysconf(_SC_NPROCESSORS_ONLN); }
#endif

double duna_time(void) { return now(); }

// Now: la hora del reloj, en segundos desde 1970-01-01 UTC (con fracción).
double duna_now(void) {
    struct timespec ts;
#ifdef _WIN32
    timespec_get(&ts, TIME_UTC);
#else
    clock_gettime(CLOCK_REALTIME, &ts);  // timespec_get llegó a Android recién en la API 29
#endif
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}


// ---------------------------------------------------------------- procesos

static bool *enabled, *last;
static atomic_bool *pending;
// Ticks en una grilla de milisegundos exactos: el próximo vencimiento de cada
// proceso es el instante de la oleada en que arrancó más un múltiplo de su período.
// Así los procesos que arrancan juntos vencen en los mismos instantes, y los ticks
// del mismo instante comparten oleada sin depender de cuándo despierta el bucle.
static int64_t *next_tick;
static bool *after_done;  // on after: ya venció (hasta el próximo start)
#define TICK_ACTIVO(k) (enabled[k] && duna_tick_ms[k] > 0 && !after_done[k])
static int64_t wave_ms;  // instante de la oleada actual (ms desde que arrancó el programa)

static int64_t now_ms(void) { return (int64_t)(now() * 1000.0); }
// ---- procesos de fondo: a lo sumo un trabajo en curso por proceso
typedef struct Job Job;
static Job **bg_job;          // por proceso: su trabajo en curso, o NULL
static bool *bg_again;        // por proceso: llegó otro pedido mientras calculaba
static bool *bg_force;        // por proceso: relanzar sin volver a revisar su when
static char *bg_note;         // para la traza: 1 lanzó, 2 seguía ocupado, 3 publicó
static int64_t *on_error;     // política del supervisor por proceso
static int64_t *nfailed;      // fallos de la última ejecución
static Buf *errbufs;          // mensajes de error de la última ejecución
static bool any_failed, in_init;

// Datos del sistema, en el orden de SYS_SLOTS (src/ast.h).
enum { SYS_ARGUMENTOS, SYS_LINEA, SYS_FIN, SYS_TECLA, SYS_MENSAJE, SYS_CONEXIONES,
       SYS_PANTALLA, SYS_CUADRO, SYS_TECLAS, SYS_RATON, SYS_GPU, SYS_DIBUJO, SYS_TOQUES, SYS_PETICION, SYS_PAQUETE, SYS_ENV,
       SYS_MANDOS, SYS_SONIDOS, SYS_MEZCLA, SYS_SONANDO, N_SYS };
#ifndef DUNA_JIT
extern const int64_t duna_sys_slot[];
#endif
static bool pantalla_nueva;  // un proceso escribió Pantalla: hay que mostrarla
static bool gpu_nueva, dibujo_nuevo;  // lo mismo con Gpu y Dibujo (sandstorm)
static bool sonidos_nuevos, mezcla_nueva;  // y con Sounds y Mixer (el mezclador)

static bool tracing;  // DUNA_TRACE=1

static void buf_add(Buf *b, const char *s, size_t n);

void duna_changed(int64_t slot) {
    if (tracing && current >= 0) {  // cada proceso escribe solo en su buffer
        Buf *b = &trbufs[current];
        buf_add(b, b->len ? ", " : " ", b->len ? 2 : 1);
        buf_add(b, duna_slot_names[slot], strlen(duna_slot_names[slot]));
    }
    if (slot == duna_sys_slot[SYS_PANTALLA]) pantalla_nueva = true;
    else if (slot == duna_sys_slot[SYS_GPU]) gpu_nueva = true;
    else if (slot == duna_sys_slot[SYS_DIBUJO]) dibujo_nuevo = true;
    else if (slot == duna_sys_slot[SYS_SONIDOS]) sonidos_nuevos = true;
    else if (slot == duna_sys_slot[SYS_MEZCLA]) mezcla_nueva = true;
    for (int64_t k = duna_slot_trig_off[slot]; k < duna_slot_trig_off[slot + 1]; k++) {
        int64_t p = duna_slot_trig[k];
        // un proceso no se reactiva a sí mismo
        if (p != current) atomic_store_explicit(&pending[p], true, memory_order_relaxed);
    }
}

// ---- colas de on each(Dato): una por proceso, con copias de los valores publicados
typedef struct {
    unsigned char *p;
    size_t head, len, cap;  // bytes: [head, len) están pendientes
    pthread_mutex_t mu;
    unsigned char *cur;  // el registro que se está procesando
    size_t curcap;
} Queue;

static Queue *queues;          // por entrada de duna_each_*
static int64_t *proc_each;     // por proceso: su cola, o -1

// Cada evento es un registro de tamaño variable: [n: 8 bytes][n bytes, rellenado a 8].
static size_t rec_size(size_t n) { return 8 + ((n + 7) & ~(size_t)7); }

static void queue_push(Queue *q, const void *v, size_t len) {
    size_t n = rec_size(len);
    mu_lock(&q->mu);
    if (q->len + n > q->cap) {
        if (q->head > 0) {  // compacta antes de crecer
            memmove(q->p, q->p + q->head, q->len - q->head);
            q->len -= q->head;
            q->head = 0;
        }
        if (q->len + n > q->cap) {
            size_t c = q->cap ? q->cap * 2 : 64 * n;
            while (c < q->len + n) c *= 2;
            q->p = realloc(q->p, c);
            if (!q->p) fatal(M("sin memoria"));
            q->cap = c;
        }
    }
    uint64_t l = len;
    memcpy(q->p + q->len, &l, 8);
    memcpy(q->p + q->len + 8, v, len);
    q->len += n;
    mu_unlock(&q->mu);
}

// Saca un registro a *cur (que crece si hace falta y sigue válido hasta el próximo pop).
static bool queue_pop(Queue *q, unsigned char **cur, size_t *curcap) {
    mu_lock(&q->mu);
    bool ok = q->head < q->len;
    if (ok) {
        uint64_t l;
        memcpy(&l, q->p + q->head, 8);
        if (l > *curcap) {
            free(*cur);
            *curcap = l * 2;
            *cur = alloc16((*curcap + 15) & ~(size_t)15);
            if (!*cur) fatal(M("sin memoria"));
        }
        memcpy(*cur, q->p + q->head + 8, l);
        q->head += rec_size(l);
        if (q->head == q->len) q->head = q->len = 0;
    }
    mu_unlock(&q->mu);
    return ok;
}

static void queue_clear(Queue *q) {
    mu_lock(&q->mu);
    q->head = q->len = 0;
    mu_unlock(&q->mu);
}

// Un dato se publicó: cada proceso con on each(dato) recibe una copia del valor.
// Reciben los procesos activos (y, durante init, todos: así ven los valores iniciales).
void duna_publish(int64_t slot, const void *v, int64_t size) {
    for (int64_t k = 0; k < duna_neach; k++) {
        if (duna_each_slot[k] != slot) continue;
        int64_t p = duna_each_proc[k];
        if (p == current || !(enabled[p] || in_init)) continue;
        queue_push(&queues[k], v, (size_t)size);
        atomic_store_explicit(&pending[p], true, memory_order_relaxed);
    }
}

void duna_start(int64_t p, int64_t policy) {
    on_error[p] = policy;
    if (enabled[p]) return;
    enabled[p] = true;
    if (duna_tick_ms[p] > 0) next_tick[p] = wave_ms + duna_tick_ms[p];
    after_done[p] = false;
    // on start: en la misma oleada del start (en init, en la primera oleada).
    if (duna_proc_flags[p] & FLAG_START) atomic_store(&pending[p], true);
}

static bool arenas_ok(int64_t i) { return (duna_proc_arenas[i] & loaded_mask) == duna_proc_arenas[i]; }

// ¿Hay procesos con on next listos para otra oleada?
static bool next_ready(void) {
    for (int64_t i = 0; i < duna_nprocs; i++)
        if ((duna_proc_flags[i] & FLAG_NEXT) && enabled[i] && arenas_ok(i) && !bg_job[i]) return true;
    return false;
}

void duna_stop(int64_t p) {
    enabled[p] = false;
    atomic_store(&pending[p], false);
    if (proc_each[p] >= 0) queue_clear(&queues[proc_each[p]]);
}

static void trace_run(int64_t i);

// ---- dunac test
static int64_t test_numero = -1;

int64_t duna_test_numero(void) { return test_numero; }

// Un assert que falló: el informe va a stderr y el test termina con código 1 (un
// error en ejecución, como un índice fuera de rango, termina con 101).
void duna_assert_fail(const char *p, int64_t n) {
    fflush(stdout);
    fprintf(stderr, "%s%.*s\n", M("assert falló: "), (int)n, p);
    fflush(stderr);
    exit(1);
}

void duna_exit(int64_t code) {
    if (tracing && current >= 0) {  // exit() dentro de un proceso: su línea y su salida
        trace_run(current);
        flush_buf(&outbufs[current]);
    }
    fflush(stdout);
    memory_report();
    exit((int)code);
}


static void buf_printf(Buf *b, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

// Una activación. Si falla, el proceso no publicó nada (publica al terminar):
// se descarta la memoria temporal y se anota el error para el supervisor.
static bool run_once(int64_t i) {
    duna_jmp_buf jb;
    volatile bool ok = true;
    fail_jmp = &jb;
    if (DUNA_SETJMP(jb) == 0) {
        bool run = true;
        if (bg_force[i]) {
            bg_force[i] = false;  // el when ya se cumplió mientras el trabajo anterior calculaba
        } else if (duna_guards[i]) {
            // when(cond): solo se activa cuando la condición pasa de falsa a verdadera.
            bool v = duna_guards[i]();
            scratch_reset();
            run = v && !last[i];
            last[i] = v;
        }
        if (run) {
            nruns[i]++;
            duna_procs[i]();
        } else {
            nskipped[i]++;
        }
    } else {
        ok = false;
        nfailed[i]++;
        const char *const what[] = {M("el proceso se detiene"), M("el proceso sigue activo"), M("el programa termina")};
        buf_printf(&errbufs[i], M("error en tiempo de ejecución (proceso '%s'): %s; %s\n"), duna_proc_names[i], fail_msg,
                   what[on_error[i]]);
    }
    fail_jmp = NULL;
    scratch_reset();
    return ok;
}

static void run_proc(int64_t i, bool buffered) {
    current = i;
    buffered = buffered || tracing;  // con la traza, la salida va debajo de la línea del proceso
    tl_out = buffered ? &outbufs[i] : NULL;
    int64_t k = proc_each[i];
    if (k < 0) {
        run_once(i);
    } else {
        // on each: una activación por cada valor en la cola, en orden. Un proceso de
        // fondo toma un evento por trabajo: los demás esperan en la cola.
        bool bg = duna_proc_flags[i] & FLAG_BACKGROUND;
        while (!(bg && bg_job[i]) && queue_pop(&queues[k], &queues[k].cur, &queues[k].curcap)) {
            memcpy(duna_each_buf[k], queues[k].cur, (size_t)duna_each_size[k]);
            *duna_each_base[k] = queues[k].cur;
            if (!run_once(i) && on_error[i] != ON_ERROR_CONTINUE) break;
        }
    }
    current = -1;
    tl_out = NULL;
}

// ---- DUNA_TRACE=1: en stderr, cada oleada con lo que la empezó, y cada proceso que
// corrió, con su nivel y los datos que cambió. Se escribe en el hilo principal, en
// el orden del plan, intercalado con la salida del programa.
static long wave_no, wave_pass;
static bool wave_shown;
static char wave_cause[160];

static void wave_header(void) {
    if (wave_shown) return;
    wave_shown = true;
    fflush(stdout);
    fprintf(stderr, M("── oleada %ld: %s\n"), wave_no, wave_cause);
}

static void trace_run(int64_t i) {
    bool failed = nfailed[i] > 0;
    if (!nruns[i] && !nskipped[i] && !failed) return;
    wave_header();
    fflush(stdout);
    fprintf(stderr, M("   nivel %lld  %s"), (long long)duna_proc_level[i], duna_proc_names[i]);
    if (wave_pass > 1) fprintf(stderr, M("  (pasada %ld)"), wave_pass);
    if (nruns[i] > 1) fprintf(stderr, M("  ×%lld"), (long long)nruns[i]);
    if (!nruns[i] && !failed)
        fprintf(stderr, "%s", last[i] ? M("  when: ya era verdadero, no corre") : M("  when: falso, no corre"));
    if (bg_note[i] == 1) fprintf(stderr, "%s", M("  lanza de fondo"));
    else if (bg_note[i] == 2) fprintf(stderr, "%s", M("  sigue calculando de fondo"));
    else if (bg_note[i] == 3) fprintf(stderr, "%s", M("  de fondo"));
    bg_note[i] = 0;
    if (failed) fprintf(stderr, "%s", M("  falló, no publica"));
    else if (trbufs[i].len) fprintf(stderr, M("  cambia:%.*s"), (int)trbufs[i].len, trbufs[i].p);
    fputc('\n', stderr);
}

// Después de cada ejecución (en el hilo principal y en orden): imprime la salida y
// los errores, y el supervisor aplica la política del proceso si falló.
static void after_run(int64_t i) {
    if (tracing) trace_run(i);
    trbufs[i].len = 0;
    nruns[i] = nskipped[i] = 0;
    flush_buf(&outbufs[i]);
    if (!nfailed[i]) return;
    nfailed[i] = 0;
    if (on_error[i] == ON_ERROR_STOP) any_failed = true;  // con continue, el fallo estaba previsto
    fflush(stdout);
    fwrite(errbufs[i].p, 1, errbufs[i].len, stderr);
    errbufs[i].len = 0;
    if (on_error[i] == ON_ERROR_EXIT) {
        memory_report();
        exit(101);
    }
    if (on_error[i] == ON_ERROR_STOP) duna_stop(i);
}


// ---------------------------------------------------------------- paralelismo dentro de un proceso
// Una tubería de map grande se reparte en tramos [lo, hi) entre hilos auxiliares
// (aparte de los que corren procesos). Cada elemento i va a la posición i, así que el
// resultado no depende del reparto. Un fallo en un tramo se vuelve a lanzar en el
// hilo que llamó, después de que terminan todos.

typedef void (*ParFn)(void *, int64_t, int64_t);
static pthread_mutex_t par_busy = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t par_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t par_cv = PTHREAD_COND_INITIALIZER, par_done = PTHREAD_COND_INITIALIZER;
static _Atomic int par_helpers = -1;  // -1: todavía sin crear (se publica con par_min ya fijado)
static ParFn par_fn;
static void *par_ctx;
static int64_t par_n, par_chunk;
static _Atomic int64_t par_next;
static unsigned long par_gen;
static int par_active;
static bool par_failed;
static char par_msg[320];
static int64_t par_min = 10000;

// Dentro de un tramo (en cualquier hilo), un parallel_for anidado corre ahí mismo,
// sin tocar el estado compartido.
static _Thread_local bool par_inside;

static void par_run(bool helper) {
    par_inside = true;
    for (;;) {
        int64_t lo = atomic_fetch_add(&par_next, par_chunk);
        if (lo >= par_n) break;
        int64_t hi = lo + par_chunk < par_n ? lo + par_chunk : par_n;
        duna_jmp_buf jb, *saved = fail_jmp;
        fail_jmp = &jb;
        if (DUNA_SETJMP(jb) == 0) {
            par_fn(par_ctx, lo, hi);
        } else {
            mu_lock(&par_mu);
            if (!par_failed) snprintf(par_msg, sizeof par_msg, "%s", fail_msg);
            par_failed = true;
            mu_unlock(&par_mu);
            atomic_store(&par_next, par_n);  // los demás tramos no hace falta calcularlos
        }
        fail_jmp = saved;
        if (helper) scratch_reset();  // el resultado no apunta a la memoria temporal
    }
    par_inside = false;
}

static void *par_helper(void *arg) {
    (void)arg;
    PILA_ALTERNA_HILO();
    unsigned long seen = 0;
    for (;;) {
        mu_lock(&par_mu);
        while (par_gen == seen) pthread_cond_wait(&par_cv, &par_mu);
        seen = par_gen;
        mu_unlock(&par_mu);
        par_run(true);
        mu_lock(&par_mu);
        if (--par_active == 0) pthread_cond_signal(&par_done);
        mu_unlock(&par_mu);
    }
    return NULL;
}

// La primera vez, crea los ayudantes (DUNA_THREADS - 1, o uno menos que los núcleos).
// Devuelve false si otro hilo los está creando justo ahora.
static bool par_init(void) {
    if (par_helpers >= 0) return true;
    if (pthread_mutex_trylock(&par_busy) != 0) return false;
    if (par_helpers < 0) {
        const char *h = getenv("DUNA_THREADS"), *m = getenv("DUNA_PAR_MIN");
        long cores = h ? atol(h) : num_cores();
        if (m) par_min = atol(m);
        int k = cores > 1 ? (int)cores - 1 : 0, creados = 0;
        for (int i = 0; i < k; i++) {
            pthread_t th;
            if (pthread_create(&th, NULL, par_helper, NULL) != 0) break;
            pthread_detach(th);
            creados++;
        }
        atomic_store(&par_helpers, creados);
    }
    pthread_mutex_unlock(&par_busy);
    return true;
}

// ¿Conviene repartir n elementos entre hilos? (Las reducciones lo preguntan antes de
// armar el contexto: si no, corren en orden, en la función que llama.)
bool duna_par_vale(int64_t n) {
    if (par_inside || !par_init()) return false;
    return par_helpers > 0 && n >= par_min;
}

static void par_go(ParFn fn, void *ctx, int64_t n, int64_t chunk);

// Tareas del runtime (como los tramos de sort): n tareas, de a una, entre los hilos;
// fn(ctx, i, i + 1). Sin ayudantes, todas en este hilo. Las tareas no deben reservar
// memoria temporal (los ayudantes la vacían al terminar cada tramo).
static void par_tasks(ParFn fn, void *ctx, int64_t n) {
    if (n <= 1 || par_inside || !par_init() || par_helpers == 0 || pthread_mutex_trylock(&par_busy) != 0) {
        fn(ctx, 0, n);
        return;
    }
    par_go(fn, ctx, n, 1);
}

// Cuántos hilos pueden trabajar en un reparto (los ayudantes y el que llama).
static int par_threads(void) {
    if (par_inside || !par_init()) return 1;
    return par_helpers + 1;
}

void duna_parallel_for(ParFn fn, void *ctx, int64_t n) {
    if (par_inside || !par_init()) {
        fn(ctx, 0, n);
        return;
    }
    // Sin ayudantes, con pocos elementos o si otro proceso los está usando: en este hilo.
    if (par_helpers == 0 || n < par_min || pthread_mutex_trylock(&par_busy) != 0) {
        fn(ctx, 0, n);
        return;
    }
    int64_t c = n / (4 * (par_helpers + 1));
    par_go(fn, ctx, n, c < 256 ? 256 : c);
}

// Reparte n elementos en tramos de chunk entre los ayudantes y este hilo. Llamar con
// par_busy tomado (lo suelta al terminar).
static void par_go(ParFn fn, void *ctx, int64_t n, int64_t chunk) {
    mu_lock(&par_mu);
    par_fn = fn;
    par_ctx = ctx;
    par_n = n;
    par_chunk = chunk;
    atomic_store(&par_next, 0);
    par_failed = false;
    par_active = par_helpers;
    par_gen++;
    pthread_cond_broadcast(&par_cv);
    mu_unlock(&par_mu);
    par_run(false);
    mu_lock(&par_mu);
    while (par_active > 0) pthread_cond_wait(&par_done, &par_mu);
    bool failed = par_failed;
    char msg[320];
    snprintf(msg, sizeof msg, "%s", par_msg);
    mu_unlock(&par_mu);
    pthread_mutex_unlock(&par_busy);
    if (failed) failure(msg);
}

// ---------------------------------------------------------------- hilos

static int nthreads = 1;  // incluye el hilo principal
static int nworkers;
static pthread_mutex_t pool_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t pool_cv = PTHREAD_COND_INITIALIZER, done_cv = PTHREAD_COND_INITIALIZER;
static const int64_t *batch;
static int64_t batch_n;
static atomic_long batch_next;
static unsigned long batch_gen;
static int busy;

static void work(void) {
    for (;;) {
        long k = atomic_fetch_add(&batch_next, 1);
        if (k >= batch_n) return;
        run_proc(batch[k], true);
    }
}

static void *worker(void *arg) {
    (void)arg;
    PILA_ALTERNA_HILO();
    unsigned long seen = 0;
    for (;;) {
        mu_lock(&pool_mu);
        while (batch_gen == seen) cond_wait(&pool_cv, &pool_mu);
        seen = batch_gen;
        mu_unlock(&pool_mu);
        work();
        mu_lock(&pool_mu);
        if (--busy == 0) pthread_cond_signal(&done_cv);
        mu_unlock(&pool_mu);
    }
    return NULL;
}

static void run_parallel(const int64_t *items, int64_t n) {
    if (nworkers == 0) {
        nworkers = nthreads - 1;
        for (int k = 0; k < nworkers; k++) {
            pthread_t th;
            if (pthread_create(&th, NULL, worker, NULL) != 0) fatal(M("no pude crear un hilo"));
            pthread_detach(th);
        }
    }
    mu_lock(&pool_mu);
    batch = items;
    batch_n = n;
    atomic_store(&batch_next, 0);
    busy = nworkers;
    batch_gen++;
    pthread_cond_broadcast(&pool_cv);
    mu_unlock(&pool_mu);
    work();  // el hilo principal también trabaja
    mu_lock(&pool_mu);
    while (busy > 0) cond_wait(&done_cv, &pool_mu);
    mu_unlock(&pool_mu);
    for (int64_t k = 0; k < n; k++) after_run(items[k]);
}

// ---------------------------------------------------------------- planificador

static int64_t *par_items, *exc_items;

static void run_passes(void);

static void run_waves(void) {
    wave_no++;
    wave_shown = false;
    run_passes();
}

static void run_passes(void) {
    long passes = 0;
    for (;;) {
        wave_pass = passes + 1;
        int64_t i = 0;
        while (i < duna_nprocs) {
            int64_t lvl = duna_proc_level[i], np = 0, ne = 0;
            for (; i < duna_nprocs && duna_proc_level[i] == lvl; i++) {
                if (!atomic_exchange(&pending[i], false)) continue;
                if (!enabled[i] || !arenas_ok(i)) continue;
                // Lanzar un trabajo de fondo es corto y toca el estado del runtime: en el hilo principal.
                if (duna_proc_flags[i] & (FLAG_EXCLUSIVE | FLAG_BACKGROUND)) exc_items[ne++] = i;
                else par_items[np++] = i;
            }
            if (np >= 2 && nthreads > 1) run_parallel(par_items, np);
            else
                for (int64_t k = 0; k < np; k++) {
                    run_proc(par_items[k], false);
                    after_run(par_items[k]);
                }
            for (int64_t k = 0; k < ne; k++) {
                run_proc(exc_items[k], false);
                after_run(exc_items[k]);
            }
        }
        bool again = false;
        for (int64_t k = 0; k < duna_nprocs && !again; k++) again = atomic_load(&pending[k]) && enabled[k];
        if (!again) return;
        if (++passes > 1000000)
            fatal(M("demasiadas activaciones seguidas: un ciclo entre procesos (unsafe) no se estabiliza"));
    }
}


// Una oleada que empieza un dato del sistema (con un detalle, para la traza).
static const char *const sys_names[] = {"Args", "Line",  "InputEnd", "Key",     "Message", "Connections",
                                        "Screen", "Frame", "Keys",   "Mouse", "Gpu",     "Drawing", "Touches",
                                        "Request", "Packet", "Env", "Pads", "Sounds", "Mixer", "Playing"};

static void wave_from(int k, const char *detail, int n) {
    wave_ms = now_ms();
    if (tracing) {
        if (detail) snprintf(wave_cause, sizeof wave_cause, "%s %.*s", sys_names[k], n, detail);
        else snprintf(wave_cause, sizeof wave_cause, "%s", sys_names[k]);
    }
    run_waves();
}

// ---------------------------------------------------------------- fuentes externas
// Los datos de la arena Sistema los escribe el runtime, entre oleadas:
//   Argumentos (al empezar), Linea y FinEntrada (entrada estándar línea por línea),
//   Tecla (entrada en modo raw, tecla por tecla), Mensaje y Conexiones (red TCP).
// El bucle principal espera con poll() a la vez los ticks, la entrada y los sockets.

#ifndef DUNA_JIT
extern const int64_t duna_sys_arena, duna_sys_used, duna_sys_escrito;
extern const int64_t duna_sys_slot[];
extern void *const duna_sys_ptr[];
#endif
#define USED(k) (duna_sys_used & (1ll << (k)))
// Con una ventana abierta, Tecla trae las teclas de la ventana y no de la terminal.
#define TECLA_DE_TERMINAL (USED(SYS_TECLA) && !vt_abierta())

typedef struct {
    const char *p;
    int64_t len;
} SysStr;

static void set_arguments(int argc, char **argv) {
    SysStr *xs = malloc((size_t)(argc > 1 ? argc - 1 : 1) * sizeof(SysStr));
    if (!xs) fatal(M("sin memoria"));
    for (int i = 1; i < argc; i++) xs[i - 1] = (SysStr){argv[i], (int64_t)strlen(argv[i])};
    DunaSlice *slot = duna_sys_ptr[SYS_ARGUMENTOS];
    slot->p = xs;
    slot->len = argc - 1;
}

// Env: las variables de entorno, como diccionario [string: string] (entradas
// { clave, valor } ordenadas por clave; si una se repite, queda la primera).
typedef struct {
    SysStr k, v;
} SysEnv;

typedef struct {
    SysEnv e;
    size_t i;  // la posición en environ: desempate para que quede la primera
} SysEnvPos;

int64_t duna_str_cmp(const char *a, int64_t an, const char *b, int64_t bn);

static int env_cmp(const void *a, const void *b) {
    const SysEnvPos *x = a, *y = b;
    int64_t c = duna_str_cmp(x->e.k.p, x->e.k.len, y->e.k.p, y->e.k.len);
    return c ? (int)c : (x->i < y->i ? -1 : x->i > y->i);
}

#ifndef _WIN32
extern char **environ;
#endif

static void set_env(void) {
#ifdef _WIN32
    char **env = _environ;
#else
    char **env = environ;
#endif
    size_t n = 0;
    while (env && env[n]) n++;
    SysEnvPos *ps = malloc((n ? n : 1) * sizeof(SysEnvPos));
    SysEnv *xs = malloc((n ? n : 1) * sizeof(SysEnv));
    if (!ps || !xs) fatal(M("sin memoria"));
    size_t k = 0;
    for (size_t i = 0; i < n; i++) {
        const char *e = env[i], *eq = strchr(e, '=');
        if (!eq || eq == e) continue;  // en Windows hay entradas como "=C:=C:\\"
        ps[k].e.k = (SysStr){e, (int64_t)(eq - e)};
        ps[k].e.v = (SysStr){eq + 1, (int64_t)strlen(eq + 1)};
        ps[k].i = i;
        k++;
    }
    qsort(ps, k, sizeof(SysEnvPos), env_cmp);
    size_t w = 0;
    for (size_t i = 0; i < k; i++)
        if (w == 0 || duna_str_cmp(xs[w - 1].k.p, xs[w - 1].k.len, ps[i].e.k.p, ps[i].e.k.len) != 0) xs[w++] = ps[i].e;
    free(ps);
    DunaSlice *slot = duna_sys_ptr[SYS_ENV];
    slot->p = xs;
    slot->len = (int64_t)w;
}

// Los textos publicados viven en memoria del runtime; se conservan los dos últimos
// de cada dato (los procesos lo leen antes de que llegue el siguiente).
static char *kept[N_SYS][2];

static const char *keep_text(int k, const char *p, size_t n) {
    char *c = malloc(n ? n : 1);
    if (!c) fatal(M("sin memoria"));
    memcpy(c, p, n);
    free(kept[k][1]);
    kept[k][1] = kept[k][0];
    kept[k][0] = c;
    return c;
}

// Publica un string (Linea o Tecla): el valor, changed y each (como registro).
static void publish_text(int k, const char *p, size_t n) {
    SysStr *g = duna_sys_ptr[k];
    g->p = keep_text(k, p, n);
    g->len = (int64_t)n;
    int64_t slot = duna_sys_slot[k];
    duna_changed(slot);
    unsigned char *rec = malloc(16 + n);
    SysStr h = {(const char *)16, (int64_t)n};
    memcpy(rec, &h, 16);
    memcpy(rec + 16, p, n);
    duna_publish(slot, rec, (int64_t)(16 + n));
    free(rec);
}

static void publish_int(int k, int64_t v, size_t size) {
    if (size == 1) *(bool *)duna_sys_ptr[k] = v != 0;
    else *(int64_t *)duna_sys_ptr[k] = v;
    duna_changed(duna_sys_slot[k]);
    duna_publish(duna_sys_slot[k], duna_sys_ptr[k], (int64_t)size);
}

// Mensaje es un MensajeRed { cliente: int, texto: string }.
static void publish_message(int64_t client, const char *p, size_t n) {
    struct {
        int64_t cliente;
        SysStr texto;
    } *g = duna_sys_ptr[SYS_MENSAJE];
    g->cliente = client;
    g->texto.p = keep_text(SYS_MENSAJE, p, n);
    g->texto.len = (int64_t)n;
    duna_changed(duna_sys_slot[SYS_MENSAJE]);
    unsigned char *rec = malloc(24 + n);
    int64_t hdr[3] = {client, 24, (int64_t)n};
    memcpy(rec, hdr, 24);
    memcpy(rec + 24, p, n);
    duna_publish(duna_sys_slot[SYS_MENSAJE], rec, (int64_t)(24 + n));
    free(rec);
}

// ---- entrada estándar
static bool input_open;           // todavía hay entrada por leer
static bool raw_mode;
static Buf line_buf;

#ifdef _WIN32
// En Windows no se puede esperar la consola junto con los sockets: un hilo lee la
// entrada (la consola como UTF-16, o bytes de una tubería o archivo) y la pasa por
// un par de sockets locales; el bucle principal lee el otro extremo como si fuera
// la entrada estándar. Al terminar la entrada, el hilo cierra su extremo.
static sock_t in_sock = BAD_SOCK;
static HANDLE in_handle;
static DWORD saved_mode;

static void net_init(void) {
    static bool done;
    if (done) return;
    WSADATA d;
    if (WSAStartup(MAKEWORD(2, 2), &d) != 0) fatal(M("no pude iniciar Winsock"));
    done = true;
}

// Dos sockets TCP conectados entre sí en 127.0.0.1 (Windows no tiene socketpair).
static bool sock_pair(sock_t sv[2]) {
    net_init();
    sock_t l = socket(AF_INET, SOCK_STREAM, 0);
    if (l == BAD_SOCK) return false;
    struct sockaddr_in a = {0};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int al = sizeof a;
    sv[0] = sv[1] = BAD_SOCK;
    if (bind(l, (struct sockaddr *)&a, sizeof a) == 0 && listen(l, 1) == 0 && getsockname(l, (struct sockaddr *)&a, &al) == 0 &&
        (sv[1] = socket(AF_INET, SOCK_STREAM, 0)) != BAD_SOCK && connect(sv[1], (struct sockaddr *)&a, sizeof a) == 0)
        sv[0] = accept(l, NULL, NULL);
    closesocket(l);
    if (sv[0] == BAD_SOCK) {
        if (sv[1] != BAD_SOCK) closesocket(sv[1]);
        return false;
    }
    return true;
}

static bool send_all(sock_t s, const char *p, size_t n) {
    while (n > 0) {
        int r = send(s, p, (int)(n > 65536 ? 65536 : n), 0);
        if (r <= 0) return false;
        p += r;
        n -= (size_t)r;
    }
    return true;
}

static DWORD WINAPI input_thread(LPVOID arg) {
    sock_t w = (sock_t)(uintptr_t)arg;
    DWORD mode;
    if (GetConsoleMode(in_handle, &mode)) {
        wchar_t wb[1025];
        char ub[4 * 1025];
        DWORD carry = 0;  // la mitad alta de un par sustituto que quedó para la próxima lectura
        for (;;) {
            DWORD n = 0;
            if (!ReadConsoleW(in_handle, wb + carry, 1024, &n, NULL) || n == 0) break;
            n += carry;
            carry = 0;
            if (wb[n - 1] >= 0xD800 && wb[n - 1] <= 0xDBFF) {
                carry = 1;
                n--;
            }
            // En modo línea, Ctrl-Z (y Enter) es el fin de la entrada, como Ctrl-D en Linux.
            bool eof = false;
            if (!raw_mode)
                for (DWORD i = 0; i < n; i++)
                    if (wb[i] == 0x1A) {
                        n = i;
                        eof = true;
                        break;
                    }
            int u = n ? WideCharToMultiByte(CP_UTF8, 0, wb, (int)n, ub, sizeof ub, NULL, NULL) : 0;
            if (u > 0 && !send_all(w, ub, (size_t)u)) break;
            if (carry) wb[0] = wb[n];
            if (eof) break;
        }
    } else {
        char b[4096];
        DWORD n;
        while (ReadFile(in_handle, b, sizeof b, &n, NULL) && n > 0)
            if (!send_all(w, b, n)) break;
    }
    shutdown(w, SD_SEND);
    closesocket(w);
    return 0;
}

static void restore_terminal(void) {
    if (raw_mode) SetConsoleMode(in_handle, saved_mode);
    raw_mode = false;
}

static BOOL WINAPI on_ctrl(DWORD type) {
    (void)type;
    restore_terminal();
    return FALSE;  // y que siga el manejo normal (terminar el programa)
}

static void start_input(void) {
    input_open = USED(SYS_LINEA) || USED(SYS_FIN) || TECLA_DE_TERMINAL;
    if (!input_open) return;
    in_handle = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode;
    if (TECLA_DE_TERMINAL && GetConsoleMode(in_handle, &mode)) {
        // Tecla: sin eco ni espera de Enter; las flechas llegan como secuencias ANSI.
        saved_mode = mode;
        DWORD raw = (mode & ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT)) | ENABLE_VIRTUAL_TERMINAL_INPUT;
        if (SetConsoleMode(in_handle, raw)) {
            raw_mode = true;
            atexit(restore_terminal);
            SetConsoleCtrlHandler(on_ctrl, TRUE);
        }
    }
    sock_t sv[2];
    if (!sock_pair(sv)) fatal(M("no pude preparar la lectura de la entrada"));
    in_sock = sv[0];
    HANDLE th = CreateThread(NULL, 0, input_thread, (LPVOID)(uintptr_t)sv[1], 0, NULL);
    if (!th) fatal(M("no pude crear el hilo de la entrada"));
    CloseHandle(th);
}

static int input_read(void *buf, size_t n) { return recv(in_sock, buf, (int)n, 0); }
static sock_t input_fd(void) { return in_sock; }
#else
static struct termios saved_tio;

static void restore_terminal(void) {
    if (raw_mode) tcsetattr(STDIN_FILENO, TCSANOW, &saved_tio);
    raw_mode = false;
}

static void on_signal(int sig) {
    restore_terminal();
    signal(sig, SIG_DFL);
    raise(sig);
}

// Una recursión sin fin desborda la pila: en vez de morir con «Segmentation fault»
// sin explicación, el programa termina como en cualquier error de ejecución (código
// 101) y dice qué pasó. El manejador corre en una pila aparte de cada hilo (la del
// hilo ya no tiene lugar). No en Android (ART usa SIGSEGV para sus propias
// comprobaciones) ni con los sanitizadores, que también la usan.
#if !defined(__ANDROID__) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
#define PILA_ALTERNA 1
static _Thread_local char pila_alterna_mem[32768];
static _Thread_local uintptr_t pila_baja;  // el comienzo de la pila del hilo (o 0)
static char msg_pila[256], msg_memoria[256];
static size_t msg_pila_n, msg_memoria_n;

static void on_segv(int sig, siginfo_t *si, void *ctx) {
    (void)ctx;
    restore_terminal();
    uintptr_t a = (uintptr_t)si->si_addr;
    // La página de guarda está justo debajo de la pila (se mira hasta 1 MiB de margen).
    bool pila = pila_baja && a < pila_baja + 65536 && a + (1u << 20) > pila_baja;
    if (pila) {
        if (write(STDERR_FILENO, msg_pila, msg_pila_n) < 0) {}
    } else {
        if (write(STDERR_FILENO, msg_memoria, msg_memoria_n) < 0) {}
    }
    (void)sig;
    _exit(101);
}

// Cada hilo que corre código del programa la llama al empezar.
static void pila_alterna_de(void) {
    stack_t st = {0};
    st.ss_sp = pila_alterna_mem;
    st.ss_size = sizeof pila_alterna_mem;
    sigaltstack(&st, NULL);
#if defined(__APPLE__)
    pila_baja = (uintptr_t)pthread_get_stackaddr_np(pthread_self()) - pthread_get_stacksize_np(pthread_self());
#elif defined(__linux__)
    // El hilo principal (en dunac jit el programa corre en otro hilo de dunac).
    if (getpid() == (pid_t)syscall(SYS_gettid)) {
        // La pila del hilo principal crece a pedido: pthread_getattr_np da lo que ya
        // está en uso. Su límite es RLIMIT_STACK por debajo de donde empezó main.
        struct rlimit rl;
        char aqui;
        if (getrlimit(RLIMIT_STACK, &rl) == 0 && rl.rlim_cur != RLIM_INFINITY && rl.rlim_cur < (uintptr_t)&aqui)
            pila_baja = (uintptr_t)&aqui - (uintptr_t)rl.rlim_cur;
        return;
    }
    pthread_attr_t at;
    void *base = NULL;
    size_t tam = 0;
    if (pthread_getattr_np(pthread_self(), &at) == 0) {
        if (pthread_attr_getstack(&at, &base, &tam) == 0) pila_baja = (uintptr_t)base;
        pthread_attr_destroy(&at);
    }
#endif
}

static void pila_alterna(void) { pila_alterna_de(); }

static void instalar_pila_alterna(void) {
    msg_pila_n = (size_t)snprintf(msg_pila, sizeof msg_pila, "%s: %s\n", M("\nerror en tiempo de ejecución"),
                                  M("se desbordó la pila: ¿una recursión sin fin o demasiado profunda?"));
    msg_memoria_n = (size_t)snprintf(msg_memoria, sizeof msg_memoria, "%s: %s\n", M("\nerror en tiempo de ejecución"),
                                     M("acceso a memoria inválida (¿un puntero de unsafe o una función de C?)"));
    if (msg_pila_n >= sizeof msg_pila) msg_pila_n = sizeof msg_pila - 1;
    if (msg_memoria_n >= sizeof msg_memoria) msg_memoria_n = sizeof msg_memoria - 1;
    pila_alterna_de();
    struct sigaction sa = {0};
    sa.sa_sigaction = on_segv;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);
}
#endif

static void start_input(void) {
    input_open = USED(SYS_LINEA) || USED(SYS_FIN) || TECLA_DE_TERMINAL;
    if (!TECLA_DE_TERMINAL || !isatty(STDIN_FILENO)) return;
    // Tecla: modo raw (sin eco ni espera de Enter); Ctrl-C sigue funcionando.
    if (tcgetattr(STDIN_FILENO, &saved_tio) != 0) return;
    struct termios t = saved_tio;
    t.c_lflag &= ~(tcflag_t)(ICANON | ECHO);
    t.c_cc[VMIN] = 1;
    t.c_cc[VTIME] = 0;
    if (tcsetattr(STDIN_FILENO, TCSANOW, &t) != 0) return;
    raw_mode = true;
    atexit(restore_terminal);
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
}

static int input_read(void *buf, size_t n) { return (int)read(STDIN_FILENO, buf, n); }
static sock_t input_fd(void) { return STDIN_FILENO; }
#endif

static void end_input(void) {
    input_open = false;
    restore_terminal();
    if (USED(SYS_FIN)) {
        publish_int(SYS_FIN, 1, 1);
        wave_from(SYS_FIN, NULL, 0);
    }
}

// Nombre de la tecla que empieza en p (n bytes disponibles); devuelve cuántos usa.
static size_t key_name(const unsigned char *p, size_t n, const char **name, size_t *len) {
    static const struct {
        const char *seq, *name;
    } esc[] = {{"\x1b[A", "up"}, {"\x1b[B", "down"},   {"\x1b[C", "right"}, {"\x1b[D", "left"},
               {"\x1bOA", "up"}, {"\x1bOB", "down"},   {"\x1bOC", "right"}, {"\x1bOD", "left"},
               {"\x1b[H", "home"}, {"\x1b[F", "end"},     {"\x1b[3~", "delete"}};
    if (p[0] == 0x1b) {
        for (size_t k = 0; k < sizeof esc / sizeof esc[0]; k++) {
            size_t l = strlen(esc[k].seq);
            if (l <= n && memcmp(p, esc[k].seq, l) == 0) {
                *name = esc[k].name;
                *len = strlen(esc[k].name);
                return l;
            }
        }
        *name = "esc";
        *len = 3;
        return 1;
    }
    switch (p[0]) {
        case '\r':
        case '\n': *name = "enter"; *len = 5; return 1;
        case '\t': *name = "tab"; *len = 3; return 1;
        case ' ': *name = "space"; *len = 5; return 1;
        case 127:
        case 8: *name = "backspace"; *len = 9; return 1;
    }
    size_t l = 1;  // un carácter UTF-8 completo
    while (l < n && (p[l] & 0xC0) == 0x80) l++;
    *name = (const char *)p;
    *len = l;
    return l;
}

static void read_input(void) {
    unsigned char buf[4096];
    int r = input_read(buf, sizeof buf);
    if (r <= 0) {
        if (USED(SYS_LINEA) && line_buf.len) {  // última línea sin salto final
            publish_text(SYS_LINEA, line_buf.p, line_buf.len);
            wave_from(SYS_LINEA, line_buf.p, (int)line_buf.len);
            line_buf.len = 0;
        }
        end_input();
        return;
    }
    if (USED(SYS_TECLA)) {
        for (size_t i = 0; i < (size_t)r;) {
            if (buf[i] == 4) {  // Ctrl-D
                end_input();
                return;
            }
            const char *name;
            size_t len;
            i += key_name(buf + i, (size_t)r - i, &name, &len);
            publish_text(SYS_TECLA, name, len);
            wave_from(SYS_TECLA, name, (int)len);
        }
        return;
    }
    // Linea: una activación por línea (sin el salto de línea).
    for (int i = 0; i < r; i++) {
        if (buf[i] != '\n') {
            Buf *saved = tl_out;
            tl_out = &line_buf;
            out((const char *)buf + i, 1);
            tl_out = saved;
            continue;
        }
        size_t n = line_buf.len;
        if (n && line_buf.p[n - 1] == '\r') n--;
        if (USED(SYS_LINEA)) publish_text(SYS_LINEA, line_buf.p, n);
        wave_from(SYS_LINEA, line_buf.p, (int)n);
        line_buf.len = 0;
    }
}

// ---- TLS: connect_tls(host, puerto). OpenSSL (3.x) se carga con dlopen la primera
// vez que se usa, así que el runtime no depende de libssl: donde no está, connect_tls
// devuelve un error. Se verifica el certificado del servidor con los certificados del
// sistema (SSL_CERT_FILE y SSL_CERT_DIR permiten usar otros) y se manda el nombre
// del host (SNI). Después del saludo el socket queda sin bloqueo: leer y escribir no
// detienen el bucle principal esperando un registro a medias.
#ifdef _WIN32
typedef HMODULE LibTls;
static LibTls tls_abrir_lib(const char *n) { return LoadLibraryA(n); }
static void *tls_sim(LibTls h, const char *s) { return h ? (void *)GetProcAddress(h, s) : NULL; }
#else
#include <dlfcn.h>
typedef void *LibTls;
static LibTls tls_abrir_lib(const char *n) { return dlopen(n, RTLD_NOW | RTLD_LOCAL); }
static void *tls_sim(LibTls h, const char *s) { return h ? dlsym(h, s) : NULL; }
#endif

static struct {
    int cargada;  // 0: sin intentar, 1: lista, -1: no está
    void *ctx;
    const void *(*client_method)(void);
    void *(*ctx_new)(const void *);
    int (*ctx_default_paths)(void *);
    void (*ctx_set_verify)(void *, int, void *);
    void *(*ssl_new)(void *);
    int (*set_fd)(void *, int);
    long (*ctrl)(void *, int, long, void *);
    int (*set1_host)(void *, const char *);
    int (*connect)(void *);
    int (*get_error)(const void *, int);
    int (*read)(void *, void *, int);
    int (*write)(void *, const void *, int);
    int (*pending)(const void *);
    int (*shutdown)(void *);
    void (*free)(void *);
    long (*verify_result)(const void *);
    const char *(*verify_string)(long);
    unsigned long (*err_get)(void);
    void (*err_string)(unsigned long, char *, size_t);
} ossl;

static bool tls_cargar_una(char *m, size_t mn) {
    if (ossl.cargada) {
        if (ossl.cargada < 0) snprintf(m, mn, "%s", M("TLS no disponible: no encontré OpenSSL 3 (libssl)"));
        return ossl.cargada > 0;
    }
    ossl.cargada = -1;
#if defined(_WIN32)
    const char *ssl_n[] = {"libssl-3-x64.dll", "libssl-3.dll", NULL}, *cry_n[] = {"libcrypto-3-x64.dll", "libcrypto-3.dll", NULL};
#elif defined(__APPLE__)
    const char *ssl_n[] = {"libssl.3.dylib", "/opt/homebrew/opt/openssl@3/lib/libssl.3.dylib", "/usr/local/opt/openssl@3/lib/libssl.3.dylib", NULL},
               *cry_n[] = {"libcrypto.3.dylib", "/opt/homebrew/opt/openssl@3/lib/libcrypto.3.dylib", "/usr/local/opt/openssl@3/lib/libcrypto.3.dylib", NULL};
#else
    const char *ssl_n[] = {"libssl.so.3", "libssl.so", NULL}, *cry_n[] = {"libcrypto.so.3", "libcrypto.so", NULL};
#endif
    LibTls s = NULL, c = NULL;
    for (int i = 0; !s && ssl_n[i]; i++) s = tls_abrir_lib(ssl_n[i]);
    for (int i = 0; !c && cry_n[i]; i++) c = tls_abrir_lib(cry_n[i]);
    if (!s || !c) return tls_cargar_una(m, mn);
#define TLS_SIM(campo, lib, nombre) \
    if (!(*(void **)&ossl.campo = tls_sim(lib, nombre))) return tls_cargar_una(m, mn);
    TLS_SIM(client_method, s, "TLS_client_method")
    TLS_SIM(ctx_new, s, "SSL_CTX_new")
    TLS_SIM(ctx_default_paths, s, "SSL_CTX_set_default_verify_paths")
    TLS_SIM(ctx_set_verify, s, "SSL_CTX_set_verify")
    TLS_SIM(ssl_new, s, "SSL_new")
    TLS_SIM(set_fd, s, "SSL_set_fd")
    TLS_SIM(ctrl, s, "SSL_ctrl")
    TLS_SIM(set1_host, s, "SSL_set1_host")
    TLS_SIM(connect, s, "SSL_connect")
    TLS_SIM(get_error, s, "SSL_get_error")
    TLS_SIM(read, s, "SSL_read")
    TLS_SIM(write, s, "SSL_write")
    TLS_SIM(pending, s, "SSL_pending")
    TLS_SIM(shutdown, s, "SSL_shutdown")
    TLS_SIM(free, s, "SSL_free")
    TLS_SIM(verify_result, s, "SSL_get_verify_result")
    TLS_SIM(verify_string, c, "X509_verify_cert_error_string")
    TLS_SIM(err_get, c, "ERR_get_error")
    TLS_SIM(err_string, c, "ERR_error_string_n")
#undef TLS_SIM
    ossl.ctx = ossl.ctx_new(ossl.client_method());
    if (!ossl.ctx) return tls_cargar_una(m, mn);
    ossl.ctx_default_paths(ossl.ctx);
    ossl.ctx_set_verify(ossl.ctx, 1 /* SSL_VERIFY_PEER */, NULL);
    ossl.cargada = 1;
    return true;
}

// OpenSSL se carga una sola vez, aunque se pida desde varios hilos a la vez (el
// cliente HTTP puede correr en un proceso de fondo).
static bool tls_cargar(char *m, size_t mn) {
    static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_lock(&mu);
    bool ok = tls_cargar_una(m, mn);
    pthread_mutex_unlock(&mu);
    return ok;
}

static void tls_no_bloquear(sock_t fd) {
#ifdef _WIN32
    u_long uno = 1;
    ioctlsocket(fd, FIONBIO, &uno);
#else
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
#endif
}

// El saludo TLS sobre un socket ya conectado (con bloqueo). Devuelve la conexión o
// NULL con el motivo en m.
static void *tls_saludar(sock_t fd, const char *host, char *m, size_t mn) {
    if (!tls_cargar(m, mn)) return NULL;
    void *ssl = ossl.ssl_new(ossl.ctx);
    if (!ssl) {
        snprintf(m, mn, "%s", M("TLS: no pude crear la conexión"));
        return NULL;
    }
    ossl.set_fd(ssl, (int)fd);
    ossl.ctrl(ssl, 55 /* SSL_CTRL_SET_TLSEXT_HOSTNAME */, 0 /* TLSEXT_NAMETYPE_host_name */, (void *)host);
    ossl.set1_host(ssl, host);
    while (ossl.err_get()) {
    }
    if (ossl.connect(ssl) != 1) {
        long v = ossl.verify_result(ssl);
        if (v != 0) snprintf(m, mn, M("TLS: el certificado de %s no es válido: %s"), host, ossl.verify_string(v));
        else {
            char e[200] = "";
            unsigned long c = ossl.err_get();
            if (c) ossl.err_string(c, e, sizeof e);
            snprintf(m, mn, M("TLS: falló el saludo con %s%s%s"), host, *e ? ": " : "", e);
        }
        ossl.free(ssl);
        return NULL;
    }
    tls_no_bloquear(fd);
    return ssl;
}

// Lee lo que haya: > 0 bytes, 0 si la conexión terminó, -2 si todavía no hay nada.
static int tls_leer(void *ssl, void *buf, int n) {
    int r = ossl.read(ssl, buf, n);
    if (r > 0) return r;
    int e = ossl.get_error(ssl, r);
    return e == 2 /* WANT_READ */ || e == 3 /* WANT_WRITE */ ? -2 : 0;
}

// Escribe todo (esperando si el socket está lleno).
static void tls_escribir(void *ssl, sock_t fd, const char *p, int64_t n) {
    while (n > 0) {
        int r = ossl.write(ssl, p, n > INT32_MAX ? INT32_MAX : (int)n);
        if (r > 0) {
            p += r;
            n -= r;
            continue;
        }
        int e = ossl.get_error(ssl, r);
        if (e != 2 && e != 3) return;  // la conexión se cortó: la lectura lo va a notar
        pollfd_t f = {fd, (short)(e == 2 ? POLLIN : POLLOUT), 0};
#ifdef _WIN32
        WSAPoll(&f, 1, 1000);
#else
        poll(&f, 1, 1000);
#endif
    }
}

static void tls_cerrar(void *ssl) {
    ossl.shutdown(ssl);
    ossl.free(ssl);
}

// ---- red: listen(puerto), listen_public(puerto), connect(host, puerto), send(id, texto),
// broadcast(texto), disconnect(id). Los clientes aceptados y las conexiones salientes
// van en la misma lista: cada una tiene su número, sus líneas llegan por Message y
// Connections cuenta todas. broadcast escribe solo a los clientes aceptados.
#define MAX_CLIENTS 64
static sock_t listen_fd = BAD_SOCK;
static struct {
    sock_t fd;
    int64_t id;
    Buf in;
    bool saliente;  // abierta con connect
    void *tls;      // la conexión TLS (connect_tls), o NULL
    bool cerrar;    // disconnect: se cierra entre oleadas (las oleadas no cambian la lista)
    bool binario;   // mensajes con el largo delante (ver binario.inc)
    bool flujo;     // binaria sin largo: los bytes llegan tal cual (listen_stream, connect_stream)
} clients[MAX_CLIENTS];
static void leer_binario(int i);
static sock_t listen_flujo_fd = BAD_SOCK;
static void aceptar_flujo(void);
static int nclients;
static int64_t next_client = 1;
static int conexiones_publicadas;  // el último valor de Connections

static void publicar_conexiones(void) {
    conexiones_publicadas = nclients;
    publish_int(SYS_CONEXIONES, nclients, 8);
    wave_from(SYS_CONEXIONES, NULL, 0);
}

static void escuchar(int64_t port, int64_t line, bool publico);
void duna_escuchar(int64_t port, int64_t line) { escuchar(port, line, false); }
void duna_escuchar_publico(int64_t port, int64_t line) { escuchar(port, line, true); }

static void escuchar(int64_t port, int64_t line, bool publico) {
    char m[160];
    if (listen_fd != BAD_SOCK) return;
#ifdef _WIN32
    net_init();
#endif
    sock_t fd = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;
#ifdef _WIN32
    // En Windows, SO_REUSEADDR deja que otro programa use el mismo puerto: se usa lo contrario.
    setsockopt(fd, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char *)&one, sizeof one);
#else
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
#endif
    struct sockaddr_in a = {0};
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)port);
    a.sin_addr.s_addr = htonl(publico ? INADDR_ANY : INADDR_LOOPBACK);  // todas las interfaces, o solo esta máquina
    if (fd == BAD_SOCK || port <= 0 || port > 65535 || bind(fd, (struct sockaddr *)&a, sizeof a) != 0 || listen(fd, 16) != 0) {
#ifdef _WIN32
        char why[40];
        snprintf(why, sizeof why, M("error de Winsock %d"), WSAGetLastError());
#else
        const char *why = strerror(errno);
#endif
        snprintf(m, sizeof m, M("línea %lld: no pude escuchar en el puerto %lld: %s"), (long long)line, (long long)port, why);
        if (fd != BAD_SOCK) sock_close(fd);
        failure(m);
    }
    listen_fd = fd;
#if !defined(_WIN32) && !defined(MSG_NOSIGNAL) && !defined(SO_NOSIGPIPE)
    signal(SIGPIPE, SIG_IGN);
#endif
}

static int find_client_fd(sock_t fd) {
    for (int i = 0; i < nclients; i++)
        if (clients[i].fd == fd) return i;
    return -1;
}

static int find_client(int64_t id) {
    for (int i = 0; i < nclients; i++)
        if (clients[i].id == id) return i;
    return -1;
}

static void send_line(sock_t fd, const char *p, int64_t n) {
#ifdef _WIN32
    WSABUF v[2] = {{(ULONG)n, (char *)p}, {1, "\n"}};
    DWORD sent;
    (void)WSASend(fd, v, 2, &sent, 0, NULL, NULL);
#else
    struct iovec v[2] = {{(void *)p, (size_t)n}, {"\n", 1}};
    struct msghdr mh = {0};
    mh.msg_iov = v;
    mh.msg_iovlen = 2;
    (void)sendmsg(fd, &mh, DUNA_NOSIGNAL);
#endif
}

void duna_enviar(int64_t id, const char *p, int64_t n) {
    int i = find_client(id);
    if (i >= 0 && clients[i].binario && !clients[i].cerrar) {
        char m[120];
        snprintf(m, sizeof m, M("la conexión %lld es binaria: usa send_bytes"), (long long)id);
        failure(m);
    }
    if (i >= 0 && !clients[i].cerrar) {
        if (clients[i].tls) {
            tls_escribir(clients[i].tls, clients[i].fd, p, n);
            tls_escribir(clients[i].tls, clients[i].fd, "\n", 1);
        } else
            send_line(clients[i].fd, p, n);
    }
}

void duna_difundir(const char *p, int64_t n) {
    for (int i = 0; i < nclients; i++)
        if (!clients[i].saliente && !clients[i].cerrar && !clients[i].binario) send_line(clients[i].fd, p, n);
}

void duna_desconectar(int64_t id) {
    int i = find_client(id);
    if (i >= 0) clients[i].cerrar = true;
}

static void *net_error(int64_t line, const char *m) {
    size_t k = strlen(m);
    char *d = scratch_bytes((int64_t)k);
    memcpy(d, m, k);
    return duna_make_err(d, (int64_t)k, line);
}

// connect(host, puerto): abre una conexión TCP y devuelve su número (o un error).
// Espera a que la conexión se establezca: corre en un proceso exclusivo.
static void *conectar(const char *hp, int64_t hn, int64_t port, int64_t line, int64_t *id, bool tls);
void *duna_conectar(const char *hp, int64_t hn, int64_t port, int64_t line, int64_t *id) {
    return conectar(hp, hn, port, line, id, false);
}
void *duna_conectar_tls(const char *hp, int64_t hn, int64_t port, int64_t line, int64_t *id) {
    return conectar(hp, hn, port, line, id, true);
}

static void *conectar(const char *hp, int64_t hn, int64_t port, int64_t line, int64_t *id, bool tls) {
    char m[400];
    *id = 0;
#ifdef _WIN32
    net_init();
#endif
    if (port <= 0 || port > 65535) {
        snprintf(m, sizeof m, M("puerto inválido: %lld"), (long long)port);
        return net_error(line, m);
    }
    if (nclients == MAX_CLIENTS) {
        snprintf(m, sizeof m, M("hay demasiadas conexiones abiertas (%d)"), MAX_CLIENTS);
        return net_error(line, m);
    }
    char *host = cpath(hp, hn), serv[16];
    snprintf(serv, sizeof serv, "%lld", (long long)port);
    struct addrinfo hints = {0}, *res = NULL;
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    int g = getaddrinfo(host, serv, &hints, &res);
    if (g != 0) {
        snprintf(m, sizeof m, M("no encontré '%s': %s"), host, gai_strerror(g));
        free(host);
        return net_error(line, m);
    }
    sock_t fd = BAD_SOCK;
    int err = 0;
    for (struct addrinfo *a = res; a; a = a->ai_next) {
        fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (fd == BAD_SOCK) continue;
        if (connect(fd, a->ai_addr, (int)a->ai_addrlen) == 0) break;
        err = errno;
        sock_close(fd);
        fd = BAD_SOCK;
    }
    freeaddrinfo(res);
    if (fd == BAD_SOCK) {
#ifdef _WIN32
        snprintf(m, sizeof m, M("no pude conectarme a %s:%lld: error de Winsock %d"), host, (long long)port, WSAGetLastError());
#else
        snprintf(m, sizeof m, M("no pude conectarme a %s:%lld: %s"), host, (long long)port, strerror(err ? err : ECONNREFUSED));
#endif
        free(host);
        return net_error(line, m);
    }
    void *ssl = NULL;
    if (tls && !(ssl = tls_saludar(fd, host, m, sizeof m))) {
        sock_close(fd);
        free(host);
        return net_error(line, m);
    }
    free(host);
#if !defined(MSG_NOSIGNAL) && defined(SO_NOSIGPIPE)
    int nosig = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &nosig, sizeof nosig);
#endif
#if !defined(_WIN32) && !defined(MSG_NOSIGNAL) && !defined(SO_NOSIGPIPE)
    signal(SIGPIPE, SIG_IGN);
#endif
    // Se agrega al final: las oleadas no mueven a los demás de su lugar.
    clients[nclients].fd = fd;
    clients[nclients].id = next_client++;
    clients[nclients].in = (Buf){0};
    clients[nclients].saliente = true;
    clients[nclients].cerrar = false;
    clients[nclients].tls = ssl;
    clients[nclients].binario = false;
    clients[nclients].flujo = false;
    *id = clients[nclients].id;
    nclients++;
    return NULL;
}

static void quitar_cliente(int i) {
    if (clients[i].tls) tls_cerrar(clients[i].tls);
    sock_close(clients[i].fd);
    free(clients[i].in.p);
    clients[i] = clients[--nclients];
}

// Entre oleadas: cierra las conexiones pedidas con disconnect y publica Connections
// si cambió (connect y disconnect no lo publican en medio de una oleada).
static void net_pendientes(void) {
    for (int i = nclients - 1; i >= 0; i--)
        if (clients[i].cerrar) quitar_cliente(i);
    if (nclients != conexiones_publicadas) publicar_conexiones();
}

static void accept_client(void) {
    sock_t fd = accept(listen_fd, NULL, NULL);
    if (fd == BAD_SOCK) return;
#if !defined(MSG_NOSIGNAL) && defined(SO_NOSIGPIPE)
    int nosig = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &nosig, sizeof nosig);
#endif
    if (nclients == MAX_CLIENTS) {
        sock_close(fd);
        return;
    }
    clients[nclients].fd = fd;
    clients[nclients].id = next_client++;
    clients[nclients].in = (Buf){0};
    clients[nclients].saliente = false;
    clients[nclients].cerrar = false;
    clients[nclients].tls = NULL;
    clients[nclients].binario = false;
    clients[nclients].flujo = false;
    nclients++;
    publicar_conexiones();
}

static void read_client(int i) {
    if (clients[i].binario) {
        leer_binario(i);
        return;
    }
    char buf[4096];
    int r = clients[i].tls ? tls_leer(clients[i].tls, buf, sizeof buf) : (int)recv(clients[i].fd, buf, sizeof buf, 0);
    if (r == -2) return;  // TLS: llegó un registro a medias o un mensaje de control
    int64_t id = clients[i].id;
    if (r <= 0) {
        // La última línea, aunque no termine en salto de línea (una respuesta HTTP).
        Buf *b = &clients[i].in;
        if (b->len && !clients[i].cerrar) {
            size_t n = b->len;
            if (b->p[n - 1] == '\r') n--;
            publish_message(id, b->p, n);
            wave_from(SYS_MENSAJE, b->p, (int)n);
        }
        i = find_client(id);  // la oleada pudo agregar conexiones, pero no quitarlas
        quitar_cliente(i);
        publicar_conexiones();
        return;
    }
    Buf *b = &clients[i].in;  // las oleadas no cambian la lista de clientes
    for (int k = 0; k < r; k++) {
        if (buf[k] != '\n') {
            Buf *saved = tl_out;
            tl_out = b;
            out(buf + k, 1);
            tl_out = saved;
            continue;
        }
        size_t n = b->len;
        if (n && b->p[n - 1] == '\r') n--;
        publish_message(id, b->p, n);
        wave_from(SYS_MENSAJE, b->p, (int)n);
        b->len = 0;
    }
    // TLS: OpenSSL puede tener datos ya descifrados que poll no ve.
    i = find_client(id);
    if (i >= 0 && clients[i].tls && !clients[i].cerrar && ossl.pending(clients[i].tls) > 0) read_client(i);
}

#include "http.inc"
#include "binario.inc"

// ---- ventana
// Con una ventana abierta, el bucle publica un Cuadro por cada cuadro del monitor:
// antes actualiza Teclas y Raton, después de las oleadas muestra Pantalla si
// cambió. Si el sistema espera la sincronía vertical al mostrar, el ritmo lo marca
// el monitor; si no, el reloj (proximo_cuadro).

static double proximo_cuadro, ultimo_cuadro;
static int64_t cuadros;
static int64_t ventana_w, ventana_h;
static bool modo_gpu;  // el programa escribe Gpu o Dibujo: la ventana dibuja con sandstorm
static SysStr teclas_buf[2][64];  // las dos últimas listas publicadas (como kept)
static int teclas_ix, nteclas_antes;
static VtRaton raton_antes;
static VtToque toques_buf[2][16];  // como teclas_buf: las dos últimas listas publicadas
static int toques_ix, ntoques_antes;

// Los mandos con la forma de Pad (ver addSystem en src/sema.cpp).
typedef struct {
    int64_t id;
    SysStr nombre;
    double ix, iy, dx, dy, gi, gd;
    DunaSlice botones;  // []string
} Pad;
static Pad mandos_buf[2][VT_MANDOS];
static SysStr botones_buf[2][VT_MANDOS][VT_BOTONES];
static char nombres_buf[2][VT_MANDOS][128];
static int mandos_ix, nmandos_antes;

void duna_ventana(const char *p, int64_t n, int64_t w, int64_t h, int64_t line) {
    char titulo[256];
    snprintf(titulo, sizeof titulo, "%.*s", (int)(n < 255 ? n : 255), p);
    modo_gpu = duna_sys_escrito & (1ll << SYS_GPU | 1ll << SYS_DIBUJO);
    if (!vt_abrir(titulo, (int)w, (int)h, modo_gpu)) {
        char m[400];
        snprintf(m, sizeof m, M("línea %lld: no se pudo abrir la ventana: %s"), (long long)line, vt_error());
        failure(m);
    }
    if (modo_gpu) {
        char e[300];
        if (!ss_iniciar((int)w, (int)h, e, sizeof e)) {
            char m[400];
            snprintf(m, sizeof m, M("línea %lld: no se pudo usar la GPU: %s"), (long long)line, e);
            vt_cerrar();
            failure(m);
        }
        gpu_nueva = dibujo_nuevo = true;  // lo que se escribió antes de abrir la ventana
    }
    static bool registrado;
    if (!registrado) atexit(vt_cerrar);  // al terminar, SDL devuelve el ratón y cierra la ventana
    registrado = true;
    ventana_w = w;
    ventana_h = h;
    proximo_cuadro = now();
}

void duna_capturar_raton(bool si) { vt_capturar(si); }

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
        bool ya = false;
        for (int j = 0; j < n && !ya; j++) ya = strcmp(ns[j], t->tecla) == 0;
        if (!ya) ns[n++] = t->tecla;
        if (cuadros == t->desde) al_pulsar(t->tecla);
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
    int n = vt_mandos(ms, VT_MANDOS);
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

static void mostrar_gpu(void) {
    if (!pantalla_nueva && !gpu_nueva && !dibujo_nuevo) return;
    char e[300];
    if (gpu_nueva) {
        gpu_nueva = false;
        if (!ss_recursos(duna_sys_ptr[SYS_GPU], e, sizeof e)) fatal(e);
    }
    pantalla_nueva = dibujo_nuevo = false;
    DunaSlice *s = duna_sys_ptr[SYS_PANTALLA];
    // Pantalla es opcional en modo gpu: si el programa no la escribe, no hay capa.
    if (s->len != 0 && s->len != ventana_w * ventana_h) {
        char m[200];
        snprintf(m, sizeof m, M("Pantalla tiene %lld píxeles, pero la ventana es de %lld × %lld = %lld"),
                 (long long)s->len, (long long)ventana_w, (long long)ventana_h, (long long)(ventana_w * ventana_h));
        fatal(m);
    }
    if (!ss_cuadro(duna_sys_ptr[SYS_DIBUJO], s->len ? s->p : NULL, e, sizeof e)) fatal(e);
}

static void mostrar_pantalla(void) {
    if (modo_gpu) {
        mostrar_gpu();
        return;
    }
    if (!pantalla_nueva) return;
    pantalla_nueva = false;
    DunaSlice *s = duna_sys_ptr[SYS_PANTALLA];
    if (s->len != ventana_w * ventana_h) {
        char m[200];
        snprintf(m, sizeof m, M("Pantalla tiene %lld píxeles, pero la ventana es de %lld × %lld = %lld"),
                 (long long)s->len, (long long)ventana_w, (long long)ventana_h, (long long)(ventana_w * ventana_h));
        fatal(m);
    }
    vt_presentar(s->p);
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

// ---- bucle principal
// ---------------------------------------------------------------- recarga en caliente
// Con `dunac run --live`, DUNA_LIVE es una carpeta. Cuando dunac recompila manda
// SIGUSR1; el programa termina la onda en curso y, entre ondas (cuando ningún
// proceso corre), guarda en esa carpeta las arenas que escriben sus procesos (con
// el formato de unload ... to) y sale. El programa nuevo, al cargar cada una de
// esas arenas por primera vez, la lee de ahí: los campos se emparejan por nombre.
// Experimental, y solo en sistemas POSIX.

#ifndef DUNA_JIT
extern void duna_vivo_guardar(void);
#endif
static const char *vivo_dir;
static bool vivo_flex;  // el próximo duna_file_open lee de forma flexible
#ifndef _WIN32
static int vivo_pipe[2] = {-1, -1};
static void vivo_senal(int sig) {
    (void)sig;
    char c = 1;
    ssize_t r = write(vivo_pipe[1], &c, 1);
    (void)r;
}
#endif

static void vivo_iniciar(void) {
    const char *d = getenv("DUNA_LIVE");
    if (!d || !*d) return;
#ifndef _WIN32
    if (pipe(vivo_pipe) != 0) return;
    fcntl(vivo_pipe[0], F_SETFL, O_NONBLOCK);
    fcntl(vivo_pipe[1], F_SETFL, O_NONBLOCK);
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = vivo_senal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;
    sigaction(SIGUSR1, &sa, NULL);
    vivo_dir = d;
#endif
}

static char *vivo_ruta(const char *nombre) {
    const char *d = vivo_dir ? vivo_dir : ".";  // en Windows nunca se asigna
    size_t n = strlen(d) + strlen(nombre) + 16;
    char *r = malloc(n);
    if (!r) abort();
    snprintf(r, n, "%s/%s.estado", d, nombre);
    return r;
}

// ¿Hay estado guardado para esta arena? Solo la primera vez que se carga.
bool duna_vivo_tomar(int64_t a, const char *arena, DunaStr *o) {
    static bool tomada[MAX_ARENAS];
    if (!vivo_dir || tomada[a]) return false;
    tomada[a] = true;
    char *r = vivo_ruta(arena);
    if (access(r, R_OK) != 0) {
        free(r);
        return false;
    }
    o->p = r;  // queda reservada hasta el final: son unas pocas
    o->len = (int64_t)strlen(r);
    vivo_flex = true;
    return true;
}

void duna_file_write(const char *pp, int64_t pn, const char *d, int64_t n, int64_t line);

void duna_vivo_escribir(const char *arena, const char *p, int64_t n) {
    char *r = vivo_ruta(arena);
    duna_file_write(r, (int64_t)strlen(r), p, n, 0);
    free(r);
}

bool duna_arena_cargada(int64_t a) { return (loaded_mask >> a) & 1; }

static void vivo_recargar(void) {
    duna_vivo_guardar();
    char *r = vivo_ruta(".listo");  // para dunac: se guardó y hay que seguir con el nuevo
    FILE *f = fopen(r, "w");
    if (f) fclose(f);
    free(r);
    fflush(stdout);
    exit(0);
}

// ---------------------------------------------------------------- procesos de fondo
// Al activarse, el proceso copia en un registro lo que lee (en la oleada, en el hilo
// principal) y el cálculo corre en un hilo propio, con su propia memoria. El
// resultado es un evento externo más: el hilo principal lo publica en una oleada
// propia. Con DUNA_BACKGROUND=wait (o DUNA_THREADS=1) el cálculo corre enseguida, en
// el mismo hilo, y se publica en la oleada siguiente: el programa es determinista.

typedef void (*BgFn)(void *);
struct Job {
    int64_t proc;
    void *rec;               // las copias de lo que lee y lo que escribió
    BgFn calc, commit;
    Chunk *mem;              // memoria del trabajo: las copias y lo que calcula
    Buf out;                 // lo que imprimió (se muestra al publicar)
    bool failed;
    char msg[320];
    uint64_t gen[MAX_ARENAS];
    Job *next;
};

static Job *bg_head, *bg_tail;  // trabajos terminados, en orden
static pthread_mutex_t bg_mu = PTHREAD_MUTEX_INITIALIZER;
static int bg_running;          // lanzados y todavía sin publicar (solo el hilo principal)
static bool bg_wait;            // modo determinista
static _Thread_local Chunk *bg_saved_scratch;
#ifndef _WIN32
static int bg_pipe[2] = {-1, -1};  // un hilo terminó: despierta al poll
#endif

static void bg_setup(void) {
    const char *w = getenv("DUNA_BACKGROUND"), *h = getenv("DUNA_THREADS");
    bg_wait = (w && strcmp(w, "wait") == 0) || (h && atol(h) == 1);
#ifndef _WIN32
    if (!bg_wait) {
        bool any = false;
        for (int64_t i = 0; i < duna_nprocs; i++) any = any || (duna_proc_flags[i] & FLAG_BACKGROUND);
        if (any && pipe(bg_pipe) != 0) bg_wait = true;
        if (any && !bg_wait) {
            fcntl(bg_pipe[0], F_SETFL, fcntl(bg_pipe[0], F_GETFL) | O_NONBLOCK);
            fcntl(bg_pipe[1], F_SETFL, fcntl(bg_pipe[1], F_GETFL) | O_NONBLOCK);
        }
    }
#endif
}

// Empieza un trabajo: devuelve dónde copiar lo que lee, o NULL si el proceso ya
// tiene uno en curso. Lo que se reserva hasta duna_bg_launch va a la memoria del trabajo.
void *duna_bg_begin(int64_t i, int64_t size) {
    if (bg_job[i]) {
        // changed, when y start: al terminar, otra vez con los valores nuevos. Los
        // ticks solos se saltan, como los atrasados; each espera en su cola.
        if (duna_proc_flags[i] & FLAG_REPEAT) bg_again[i] = true;
        bg_note[i] = 2;
        return NULL;
    }
    bg_note[i] = 1;
    Job *j = calloc(1, sizeof(Job));
    if (!j) fatal(M("sin memoria"));
    j->proc = i;
    bg_job[i] = j;
    bg_saved_scratch = scratch;
    scratch = NULL;
    j->rec = duna_alloc(0, size);
    return j->rec;
}

static void bg_calc(Job *j) {
    Chunk *saved = scratch;
    Buf *saved_out = tl_out;
    int64_t saved_cur = current;
    duna_jmp_buf jb, *saved_jmp = fail_jmp;
    scratch = j->mem;
    tl_out = &j->out;
    current = j->proc;
    fail_jmp = &jb;
    if (DUNA_SETJMP(jb) == 0) {
        j->calc(j->rec);
    } else {
        j->failed = true;
        snprintf(j->msg, sizeof j->msg, "%s", fail_msg);
    }
    j->mem = scratch;
    scratch = saved;
    tl_out = saved_out;
    current = saved_cur;
    fail_jmp = saved_jmp;
}

static void bg_finish(Job *j) {
    mu_lock(&bg_mu);
    if (bg_tail) bg_tail->next = j;
    else bg_head = j;
    bg_tail = j;
    mu_unlock(&bg_mu);
#ifndef _WIN32
    if (bg_pipe[1] >= 0) {
        char c = 1;
        ssize_t w = write(bg_pipe[1], &c, 1);  // si el pipe está lleno, ya hay un aviso pendiente
        (void)w;
    }
#endif
}

static void *bg_thread(void *arg) {
    Job *j = arg;
    PILA_ALTERNA_HILO();
    bg_calc(j);
    bg_finish(j);
    return NULL;
}

void duna_bg_launch(int64_t i, void *rec, void *calc, void *commit) {
    Job *j = bg_job[i];
    (void)rec;
    j->calc = (BgFn)calc;
    j->commit = (BgFn)commit;
    j->mem = scratch;
    scratch = bg_saved_scratch;
    memcpy(j->gen, arena_gen, sizeof arena_gen);
    bg_running++;
    if (!bg_wait) {
        pthread_t th;
        if (pthread_create(&th, NULL, bg_thread, j) == 0) {
            pthread_detach(th);
            return;
        }
    }
    bg_calc(j);  // modo determinista (o no se pudo crear el hilo)
    bg_finish(j);
}

static void bg_free(Job *j) {
    for (Chunk *c = j->mem; c;) {
        Chunk *nx = c->next;
        free(c);
        c = nx;
    }
    free(j->out.p);
    free(j);
}

// Publica un trabajo terminado, en una oleada propia. Devuelve false si no había ninguno.
static bool bg_commit(void) {
    mu_lock(&bg_mu);
    Job *j = bg_head;
    if (j) {
        bg_head = j->next;
        if (!bg_head) bg_tail = NULL;
    }
    mu_unlock(&bg_mu);
    if (!j) return false;
    int64_t i = j->proc;
    bg_running--;
    bg_job[i] = NULL;
    // Si el proceso se detuvo o una de sus arenas se cargó o descargó mientras
    // calculaba, el resultado ya no corresponde: se descarta, sin error.
    bool valid = enabled[i] && arenas_ok(i);
    for (int64_t a = 0; valid && a < MAX_ARENAS; a++)
        if ((duna_proc_arenas[i] >> a & 1) && j->gen[a] != arena_gen[a]) valid = false;
    wave_ms = now_ms();
    if (tracing) snprintf(wave_cause, sizeof wave_cause, "background %s", duna_proc_names[i]);
    wave_no++;
    wave_shown = false;
    wave_pass = 1;
    if (valid) {
        buf_add(&outbufs[i], j->out.p ? j->out.p : "", j->out.len);
        current = i;
        nruns[i]++;
        bg_note[i] = 3;
        if (j->failed) {
            nfailed[i]++;
            const char *const what[] = {M("el proceso se detiene"), M("el proceso sigue activo"), M("el programa termina")};
            buf_printf(&errbufs[i], M("error en tiempo de ejecución (proceso '%s'): %s; %s\n"), duna_proc_names[i], j->msg,
                       what[on_error[i]]);
        } else {
            j->commit(j->rec);
        }
        current = -1;
        after_run(i);
    }
    bg_free(j);
    // El pedido siguiente, si llegó alguno mientras calculaba.
    if (enabled[i]) {
        if (proc_each[i] >= 0) {
            Queue *q = &queues[proc_each[i]];
            mu_lock(&q->mu);
            bool more = q->head < q->len;
            mu_unlock(&q->mu);
            if (more) atomic_store(&pending[i], true);
        } else if (bg_again[i]) {
            atomic_store(&pending[i], true);
            bg_force[i] = true;
        }
    }
    bg_again[i] = false;
    run_passes();
    return true;
}

static void event_loop(void) {
    start_input();
    for (;;) {
        // Un trabajo de fondo terminado empieza su propia oleada, antes que lo demás.
        if (bg_commit()) continue;
        aplicar_audio();  // lo que la oleada anterior escribió en Sounds y Mixer
        net_pendientes();
        http_pendientes();
        double best = INFINITY;
        for (int64_t i = 0; i < duna_nprocs; i++)
            if (TICK_ACTIVO(i) && arenas_ok(i) && (double)next_tick[i] / 1000.0 < best)
                best = (double)next_tick[i] / 1000.0;
        pollfd_t fds[6 + MAX_CLIENTS + HTTP_PUERTOS + HTTP_CONEXIONES];
        int nfds = 0, in_ix = -1, ls_ix = -1, cl0 = 0, vivo_ix = -1;
        if (input_open) fds[in_ix = nfds++] = (pollfd_t){input_fd(), POLLIN, 0};
        if (listen_fd != BAD_SOCK) fds[ls_ix = nfds++] = (pollfd_t){listen_fd, POLLIN, 0};
        int lb_ix = listen_bin_fd != BAD_SOCK ? nfds++ : -1;
        if (lb_ix >= 0) fds[lb_ix] = (pollfd_t){listen_bin_fd, POLLIN, 0};
        int lf_ix = listen_flujo_fd != BAD_SOCK ? nfds++ : -1;
        if (lf_ix >= 0) fds[lf_ix] = (pollfd_t){listen_flujo_fd, POLLIN, 0};
        cl0 = nfds;
        for (int i = 0; i < nclients; i++) fds[nfds++] = (pollfd_t){clients[i].fd, POLLIN, 0};
        int http0 = nfds, nhttp = http_preparar(fds + nfds);
        nfds += nhttp;
        bool con_ventana = vt_abierta();
        if (con_ventana) mostrar_pantalla();  // lo que dibujó init o un proceso fuera de un cuadro
        if (con_ventana && proximo_cuadro < best) best = proximo_cuadro;
        // on next: no se espera, pero se atiende lo que ya llegó (teclas, líneas, red).
        bool siguiente = next_ready();
        // Mientras suena algo, el programa no termina (se revisa cada 50 ms).
        double sonando = vt_sonando();
        if (sonando > 0 && now() + (sonando < 0.05 ? sonando : 0.05) < best) best = now() + (sonando < 0.05 ? sonando : 0.05);
        if (best == INFINITY && nfds == 0 && !siguiente && bg_running == 0) {
            // Antes de terminar, lo último de Playing (algo dejó de sonar): un proceso
            // puede reaccionar, como la música que pide la parte siguiente.
            if (!con_ventana && publicar_sonando()) {
                wave_from(SYS_SONANDO, NULL, 0);
                continue;
            }
            break;  // nada más que esperar
        }
        int bg_ix = -1;
#ifndef _WIN32
        if (vivo_dir) fds[vivo_ix = nfds++] = (pollfd_t){vivo_pipe[0], POLLIN, 0};
        if (bg_running > 0 && bg_pipe[0] >= 0) fds[bg_ix = nfds++] = (pollfd_t){bg_pipe[0], POLLIN, 0};
#else
        // Sin pipe en WSAPoll: mientras haya trabajos de fondo, se revisa cada 2 ms.
        if (bg_running > 0 && (best == INFINITY || best > now() + 0.002)) best = now() + 0.002;
#endif
        fflush(stdout);
        int timeout = -1;
        if (siguiente) timeout = 0;
        else if (best != INFINITY) {
            double d = (best - now()) * 1000.0;
            timeout = d <= 0 ? 0 : (int)ceil(d);
        }
#ifdef _WIN32
        int r = 0;
        if (nfds == 0) Sleep((DWORD)timeout);  // WSAPoll no acepta una lista vacía
        else if ((r = WSAPoll(fds, (ULONG)nfds, timeout)) < 0) fatal(M("WSAPoll falló"));
#else
        int r = poll(fds, (nfds_t)nfds, timeout);
        if (r < 0 && errno != EINTR) fatal(M("poll falló"));
#endif
        if (r > 0 && vivo_ix >= 0 && fds[vivo_ix].revents) vivo_recargar();
#ifndef _WIN32
        if (r > 0 && bg_ix >= 0 && fds[bg_ix].revents) {
            char drain[64];
            while (read(bg_pipe[0], drain, sizeof drain) > 0) {
            }
        }
#else
        (void)bg_ix;
#endif
        if (r > 0) {
            if (in_ix >= 0 && fds[in_ix].revents) read_input();
            if (ls_ix >= 0 && fds[ls_ix].revents) accept_client();
            if (lb_ix >= 0 && fds[lb_ix].revents) aceptar_binario();
            if (lf_ix >= 0 && fds[lf_ix].revents) aceptar_flujo();
            http_atender(fds + http0, nhttp);
            // De atrás hacia adelante: read_client puede quitar un cliente de la lista.
            for (int k = http0 - 1; k >= cl0; k--)
                if (fds[k].revents) {
                    int i = find_client_fd(fds[k].fd);
                    if (i >= 0 && !clients[i].cerrar) read_client(i);
                }
        }
        if (con_ventana) paso_ventana();
        else if (publicar_sonando()) wave_from(SYS_SONANDO, NULL, 0);  // con ventana, va con cada cuadro
        // Ticks vencidos: una oleada por instante de la grilla, del más viejo al más
        // nuevo; los ticks del mismo instante van juntos en la misma oleada.
        int64_t t = now_ms();
        for (;;) {
            int64_t at = INT64_MAX;
            for (int64_t k = 0; k < duna_nprocs; k++)
                if (TICK_ACTIVO(k) && next_tick[k] <= t && next_tick[k] < at) at = next_tick[k];
            if (at == INT64_MAX) break;
            int n = 0;
            if (tracing) snprintf(wave_cause, sizeof wave_cause, "tick");
            for (int64_t k = 0; k < duna_nprocs; k++) {
                if (!TICK_ACTIVO(k) || next_tick[k] != at) continue;
                atomic_store(&pending[k], true);
                if (duna_proc_flags[k] & FLAG_AFTER) after_done[k] = true;
                int64_t ms = duna_tick_ms[k];
                next_tick[k] += ms;
                // Atrasado: salta los vencimientos perdidos, sin salirse de la grilla.
                if (next_tick[k] <= t) next_tick[k] += ((t - next_tick[k]) / ms + 1) * ms;
                if (tracing) {
                    size_t l = strlen(wave_cause);
                    snprintf(wave_cause + l, sizeof wave_cause - l, "%s%s", n++ ? ", " : " ", duna_proc_names[k]);
                }
            }
            wave_ms = at;
            run_waves();
        }
        // on next: una oleada propia, fuera de la grilla de los ticks, con todos los
        // procesos on next activos. Así una simulación corre a toda velocidad sin
        // romper el agrupamiento de los ticks.
        if (next_ready()) {
            int n = 0;
            if (tracing) snprintf(wave_cause, sizeof wave_cause, "next");
            for (int64_t k = 0; k < duna_nprocs; k++) {
                if (!(duna_proc_flags[k] & FLAG_NEXT) || !enabled[k] || !arenas_ok(k) || bg_job[k]) continue;
                atomic_store(&pending[k], true);
                if (tracing) {
                    size_t l = strlen(wave_cause);
                    snprintf(wave_cause + l, sizeof wave_cause - l, "%s%s", n++ ? ", " : " ", duna_proc_names[k]);
                }
            }
            wave_ms = now_ms();
            run_waves();
        }
    }
}

// ---------------------------------------------------------------- archivos
// unload A to "f" guarda una línea "Nombre = valor" por dato (con la sintaxis de
// Duna); load A from "f" la lee. Los datos que falten en el archivo toman su valor
// inicial, y si el archivo no existe, todos. Los nombres desconocidos se ignoran.

void duna_print_quoted(const char *p, int64_t n) {
    out("\"", 1);
    int64_t a = 0;
    for (int64_t i = 0; i < n; i++) {
        const char *e = p[i] == '"' ? "\\\"" : p[i] == '\\' ? "\\\\" : p[i] == '\n' ? "\\n" : p[i] == '\t' ? "\\t" : NULL;
        if (!e) continue;
        out(p + a, (size_t)(i - a));
        out(e, 2);
        a = i + 1;
    }
    out(p + a, (size_t)(n - a));
    out("\"", 1);
}

static char *cpath(const char *p, int64_t n) {
    char *c = malloc((size_t)n + 1);
    if (!c) fatal(M("sin memoria"));
    memcpy(c, p, (size_t)n);
    c[n] = 0;
    return c;
}

// rename reemplaza el destino en POSIX; en Windows falla si ya existe.
static int replace_file(const char *from, const char *to) {
#ifdef _WIN32
    wchar_t wf[MAX_PATH * 2], wt[MAX_PATH * 2];
    if (!MultiByteToWideChar(CP_UTF8, 0, from, -1, wf, MAX_PATH * 2) || !MultiByteToWideChar(CP_UTF8, 0, to, -1, wt, MAX_PATH * 2))
        return -1;
    if (MoveFileExW(wf, wt, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return 0;
    errno = EACCES;
    return -1;
#else
    return rename(from, to);
#endif
}

// Escribe a un archivo temporal y lo renombra: el archivo nunca queda a medias.
void duna_file_write(const char *pp, int64_t pn, const char *d, int64_t n, int64_t line) {
    char *path = cpath(pp, pn), m[400];
    size_t tl = strlen(path) + 8;
    char *tmp = malloc(tl);
    snprintf(tmp, tl, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    bool ok = f && fwrite(d, 1, (size_t)n, f) == (size_t)n;
    if (f && fclose(f) != 0) ok = false;
    if (ok && replace_file(tmp, path) != 0) ok = false;
    if (!ok) {
        snprintf(m, sizeof m, M("línea %lld: no pude guardar '%s': %s"), (long long)line, path, strerror(errno));
        remove(tmp);
        free(tmp);
        free(path);
        failure(m);
    }
    free(tmp);
    free(path);
}

// Formato de los archivos de unload: la primera línea dice su versión,
// "// duna: guardado 1". Uno sin esa línea es de antes y se lee igual.
#define GUARDADO_VERSION 1

// Un carácter de nombre (con '.', por el prefijo del módulo: geo.Punto).
// ---- archivos propios: read_file, read_bytes, write_file, write_bytes, append_file,
// file_exists y list_dir. Leer puede fallar como valor (!string); escribir, como un
// fallo del proceso (igual que unload).

static void *file_err(int64_t line, const char *fmt, const char *path) {
    char m[400];
    int k = snprintf(m, sizeof m, fmt, path, strerror(errno));
    if (k < 0) k = 0;
    if ((size_t)k >= sizeof m) k = sizeof m - 1;
    char *d = scratch_bytes(k);
    memcpy(d, m, (size_t)k);
    return duna_make_err(d, k, line);
}

// Lee todo el archivo en la memoria temporal; devuelve el error o NULL.
static void *read_all(const char *pp, int64_t pn, int64_t line, char **data, int64_t *len) {
    char *path = cpath(pp, pn);
    *data = NULL;
    *len = 0;
    FILE *f = fopen(path, "rb");
    if (!f) {
        void *e = file_err(line, M("no pude leer '%s': %s"), path);
        free(path);
        return e;
    }
    Buf b = {0};
    char tmp[65536];
    size_t r;
    while ((r = fread(tmp, 1, sizeof tmp, f)) > 0) buf_add(&b, tmp, r);
    bool bad = ferror(f);
    fclose(f);
    if (bad) {
        free(b.p);
        void *e = file_err(line, M("no pude leer '%s': %s"), path);
        free(path);
        return e;
    }
    free(path);
    char *d = scratch_bytes((int64_t)b.len);
    if (b.len) memcpy(d, b.p, b.len);
    free(b.p);
    *data = d;
    *len = (int64_t)b.len;
    return NULL;
}

void *duna_read_file(const char *pp, int64_t pn, int64_t line, DunaStr *o) {
    char *d;
    int64_t n;
    void *e = read_all(pp, pn, line, &d, &n);
    o->p = d;
    o->len = n;
    return e;
}

void *duna_read_bytes(const char *pp, int64_t pn, int64_t line, DunaSlice *o) {
    char *d;
    int64_t n;
    void *e = read_all(pp, pn, line, &d, &n);
    o->p = d;
    o->len = n;
    return e;
}

void duna_append_file(const char *pp, int64_t pn, const char *d, int64_t n, int64_t line) {
    char *path = cpath(pp, pn), m[400];
    FILE *f = fopen(path, "ab");
    bool ok = f && fwrite(d, 1, (size_t)n, f) == (size_t)n;
    if (f && fclose(f) != 0) ok = false;
    if (!ok) {
        snprintf(m, sizeof m, M("línea %lld: no pude escribir en '%s': %s"), (long long)line, path, strerror(errno));
        free(path);
        failure(m);
    }
    free(path);
}

bool duna_file_exists(const char *pp, int64_t pn) {
    char *path = cpath(pp, pn);
    struct stat st;
    bool r = stat(path, &st) == 0;
    free(path);
    return r;
}

// make_dir(ruta): crea la carpeta y las que falten en el camino (como mkdir -p).
// Si ya existe, no hace nada; si no se puede crear, el proceso falla.
static int crear_carpeta(const char *p) {
#ifdef _WIN32
    return mkdir(p);
#else
    return mkdir(p, 0777);
#endif
}

static bool es_carpeta(const char *p) {
    struct stat st;
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

void duna_make_dir(const char *pp, int64_t pn, int64_t line) {
    char *path = cpath(pp, pn), m[400];
    size_t n = strlen(path);
    bool ok = n > 0;
    for (size_t i = 1; ok && i <= n; i++) {
        bool sep = i == n || path[i] == '/' || path[i] == '\\';
        if (!sep || path[i - 1] == '/' || path[i - 1] == '\\' || path[i - 1] == ':') continue;  // C:
        char c = path[i];
        path[i] = 0;
        struct stat st;
        if (stat(path, &st) == 0) {
            if (!S_ISDIR(st.st_mode)) {  // un archivo en el camino
                errno = ENOTDIR;
                ok = false;
            }
        } else if (crear_carpeta(path) != 0 && !(errno == EEXIST && es_carpeta(path))) {
            ok = false;
        }
        path[i] = c;
    }
    if (!ok) {
        snprintf(m, sizeof m, M("línea %lld: no pude crear la carpeta '%s': %s"), (long long)line, path,
                 n ? strerror(errno) : M("la ruta está vacía"));
        free(path);
        failure(m);
    }
    free(path);
}

static int cmp_str(const void *a, const void *b) {
    const DunaStr *x = a, *y = b;
    int64_t n = x->len < y->len ? x->len : y->len;
    int c = memcmp(x->p, y->p, (size_t)n);
    return c ? c : (x->len > y->len) - (x->len < y->len);
}

// Los nombres de una carpeta (sin . ni ..), ordenados: así la salida no depende del sistema.
void *duna_list_dir(const char *pp, int64_t pn, int64_t line, DunaSlice *o) {
    char *path = cpath(pp, pn);
    o->p = NULL;
    o->len = 0;
    DIR *dir = opendir(pn ? path : ".");
    if (!dir) {
        void *e = file_err(line, M("no pude leer la carpeta '%s': %s"), path);
        free(path);
        return e;
    }
    free(path);
    int64_t n = 0, cap = 0;
    DunaStr *xs = NULL;
    struct dirent *de;
    while ((de = readdir(dir))) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        if (n == cap) {
            int64_t nc = cap ? cap * 2 : 16;
            DunaStr *nx = (DunaStr *)scratch_bytes(nc * (int64_t)sizeof(DunaStr));
            if (n) memcpy(nx, xs, (size_t)n * sizeof(DunaStr));
            xs = nx;
            cap = nc;
        }
        size_t l = strlen(de->d_name);
        char *c = scratch_bytes((int64_t)l);
        memcpy(c, de->d_name, l);
        xs[n].p = c;
        xs[n].len = (int64_t)l;
        n++;
    }
    closedir(dir);
    if (n) qsort(xs, (size_t)n, sizeof(DunaStr), cmp_str);
    o->p = xs;
    o->len = n;
    return NULL;
}

// ---- sistema: exec, remove_file, rename y file_info. Como los archivos propios:
// exec y file_info fallan como valor (!ExecOutput, !FileInfo); remove_file y
// rename, como un fallo del proceso.

typedef struct {
    int64_t code;
    DunaStr out, err;
} DunaExecOutput;

typedef struct {
    int64_t size;
    double modified;
    bool is_dir;
} DunaFileInfo;

#ifdef _WIN32
void *duna_exec(const char *pp, int64_t pn, const DunaStr *args, int64_t na, int64_t line, DunaExecOutput *o) {
    (void)args;
    (void)na;
    memset(o, 0, sizeof *o);
    char *path = cpath(pp, pn);
    errno = ENOSYS;
    void *e = file_err(line, M("no pude ejecutar '%s': exec todavía no está en Windows%.0s"), path);
    free(path);
    return e;
}
#else
#if defined(__ANDROID__) && __ANDROID_API__ < 28
#define DUNA_SIN_SPAWN  // posix_spawn llega con Android 9: antes, fork y exec
#else
#include <spawn.h>
#endif
#include <sys/wait.h>
extern char **environ;

// Pasa un Buf a la memoria temporal y lo libera.
static DunaStr buf_temporal(Buf *b) {
    char *d = scratch_bytes((int64_t)b->len);
    if (b->len) memcpy(d, b->p, b->len);
    free(b->p);
    return (DunaStr){d, (int64_t)b->len};
}

// Una tubería cuyos extremos no heredan los programas que se lancen en otros hilos.
static int tuberia(int p[2]) {
#if defined(__linux__) || defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__)
    return pipe2(p, O_CLOEXEC);
#else
    if (pipe(p) != 0) return -1;
    fcntl(p[0], F_SETFD, FD_CLOEXEC);
    fcntl(p[1], F_SETFD, FD_CLOEXEC);
    return 0;
#endif
}

// Lanza argv[0] (buscándolo en PATH) con la entrada vacía y la salida y los errores
// en las tuberías. Devuelve 0 o el código de errno.
static int lanzar(char **argv, int sal, int err, pid_t *pid) {
#ifdef DUNA_SIN_SPAWN
    int aviso[2];  // el hijo escribe aquí el errno si exec falla
    if (tuberia(aviso) != 0) return errno;
    pid_t p = fork();
    if (p < 0) {
        int e = errno;
        close(aviso[0]);
        close(aviso[1]);
        return e;
    }
    if (p == 0) {  // solo llamadas seguras tras fork en un programa con hilos
        int nul = open("/dev/null", O_RDONLY);
        if (nul >= 0) dup2(nul, 0);
        dup2(sal, 1);
        dup2(err, 2);
        signal(SIGPIPE, SIG_DFL);
        execvp(argv[0], argv);
        int e = errno;
        if (write(aviso[1], &e, sizeof e) < 0) _exit(127);
        _exit(127);
    }
    close(aviso[1]);
    int e = 0;
    ssize_t r;
    while ((r = read(aviso[0], &e, sizeof e)) < 0 && errno == EINTR) {
    }
    close(aviso[0]);
    if (r == (ssize_t)sizeof e) {
        while (waitpid(p, NULL, 0) < 0 && errno == EINTR) {
        }
        return e;
    }
    *pid = p;
    return 0;
#else
    posix_spawn_file_actions_t fa;
    posix_spawnattr_t at;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&fa, sal, 1);
    posix_spawn_file_actions_adddup2(&fa, err, 2);
    posix_spawnattr_init(&at);
    sigset_t def, vacio;
    sigemptyset(&def);
    sigaddset(&def, SIGPIPE);  // el runtime puede ignorar SIGPIPE: el programa no
    sigemptyset(&vacio);
    posix_spawnattr_setsigdefault(&at, &def);
    posix_spawnattr_setsigmask(&at, &vacio);
    posix_spawnattr_setflags(&at, POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK);
    int r = posix_spawnp(pid, argv[0], &fa, &at, argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    posix_spawnattr_destroy(&at);
    return r;
#endif
}

// exec(programa, args): corre el programa sin shell, espera a que termine y
// devuelve su código y lo que escribió. Lee la salida y los errores a la vez, para
// que un programa que llena los dos no se trabe. Fallar al lanzarlo (no existe, no
// se puede ejecutar) es el error; un código distinto de 0, no. Si lo mata una
// señal, el código es 128 + la señal, como en la shell.
void *duna_exec(const char *pp, int64_t pn, const DunaStr *args, int64_t na, int64_t line, DunaExecOutput *o) {
    memset(o, 0, sizeof *o);
    char **argv = malloc(((size_t)na + 2) * sizeof *argv);
    if (!argv) fatal(M("sin memoria"));
    argv[0] = cpath(pp, pn);
    for (int64_t i = 0; i < na; i++) argv[i + 1] = cpath(args[i].p, args[i].len);
    argv[na + 1] = NULL;
    int ps[2] = {-1, -1}, pe[2] = {-1, -1};
    pid_t pid = 0;
    int r = tuberia(ps) != 0 || tuberia(pe) != 0 ? errno : lanzar(argv, ps[1], pe[1], &pid);
    if (ps[1] >= 0) close(ps[1]);
    if (pe[1] >= 0) close(pe[1]);
    void *e = NULL;
    if (r != 0) {
        if (ps[0] >= 0) close(ps[0]);
        if (pe[0] >= 0) close(pe[0]);
        errno = r;
        e = file_err(line, M("no pude ejecutar '%s': %s"), argv[0]);
    } else {
        Buf b[2] = {{0}, {0}};
        struct pollfd fds[2] = {{ps[0], POLLIN, 0}, {pe[0], POLLIN, 0}};
        int abiertas = 2;
        char tmp[65536];
        while (abiertas > 0) {
            if (poll(fds, 2, -1) < 0) {
                if (errno == EINTR) continue;
                break;
            }
            for (int i = 0; i < 2; i++) {
                if (fds[i].fd < 0 || !(fds[i].revents & (POLLIN | POLLHUP | POLLERR))) continue;
                ssize_t k = read(fds[i].fd, tmp, sizeof tmp);
                if (k > 0) {
                    buf_add(&b[i], tmp, (size_t)k);
                } else if (k == 0 || errno != EINTR) {
                    close(fds[i].fd);
                    fds[i].fd = -1;
                    abiertas--;
                }
            }
        }
        for (int i = 0; i < 2; i++)
            if (fds[i].fd >= 0) close(fds[i].fd);
        int st = 0;
        while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {
        }
        o->code = WIFEXITED(st) ? WEXITSTATUS(st) : WIFSIGNALED(st) ? 128 + WTERMSIG(st) : -1;
        o->out = buf_temporal(&b[0]);
        o->err = buf_temporal(&b[1]);
    }
    for (int64_t i = 0; i <= na; i++) free(argv[i]);
    free(argv);
    return e;
}
#endif

// remove_file(ruta): borra un archivo (o una carpeta vacía).
void duna_remove_file(const char *pp, int64_t pn, int64_t line) {
    char *path = cpath(pp, pn), m[400];
#ifdef _WIN32
    bool ok = remove(path) == 0 || (es_carpeta(path) && rmdir(path) == 0);
#else
    bool ok = remove(path) == 0;
#endif
    if (!ok) {
        snprintf(m, sizeof m, M("línea %lld: no pude borrar '%s': %s"), (long long)line, path, strerror(errno));
        free(path);
        failure(m);
    }
    free(path);
}

// rename(de, a): mueve o renombra; si el destino existe, lo reemplaza.
void duna_rename(const char *fp, int64_t fn, const char *tp, int64_t tn, int64_t line) {
    char *de = cpath(fp, fn), *a = cpath(tp, tn), m[600];
    if (replace_file(de, a) != 0) {
        snprintf(m, sizeof m, M("línea %lld: no pude mover '%s' a '%s': %s"), (long long)line, de, a, strerror(errno));
        free(de);
        free(a);
        failure(m);
    }
    free(de);
    free(a);
}

// file_info(ruta): tamaño en bytes, fecha de modificación (segundos Unix, como Now)
// y si es una carpeta.
void *duna_file_info(const char *pp, int64_t pn, int64_t line, DunaFileInfo *o) {
    char *path = cpath(pp, pn);
    memset(o, 0, sizeof *o);
    struct stat st;
    if (stat(path, &st) != 0) {
        void *e = file_err(line, M("no pude leer '%s': %s"), path);
        free(path);
        return e;
    }
    free(path);
    o->size = (int64_t)st.st_size;
    o->modified = (double)st.st_mtime;
#if defined(__linux__) || defined(__ANDROID__)
    o->modified += st.st_mtim.tv_nsec / 1e9;
#elif defined(__APPLE__)
    o->modified += st.st_mtimespec.tv_nsec / 1e9;
#endif
    o->is_dir = S_ISDIR(st.st_mode);
    return NULL;
}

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

#ifdef _WIN32
// Consola en UTF-8 con secuencias ANSI, salida sin traducir \n a \r\n (igual que en
// Linux), rutas de archivo en UTF-8, ticks con resolución de 1 ms y los argumentos
// en UTF-8 (los de main vienen en la página de códigos del sistema).
static char **windows_setup(int *argc) {
    setlocale(LC_CTYPE, ".UTF8");
    _setmode(0, _O_BINARY);
    _setmode(1, _O_BINARY);
    _setmode(2, _O_BINARY);
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    DWORD m;
    for (DWORD h = STD_OUTPUT_HANDLE; h != STD_INPUT_HANDLE; h = h == STD_OUTPUT_HANDLE ? STD_ERROR_HANDLE : STD_INPUT_HANDLE) {
        HANDLE hh = GetStdHandle(h);
        if (GetConsoleMode(hh, &m)) SetConsoleMode(hh, m | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
    }
    timeBeginPeriod(1);
    int n = 0;
    wchar_t **w = CommandLineToArgvW(GetCommandLineW(), &n);
    if (!w) return NULL;
    char **a = calloc((size_t)n + 1, sizeof(char *));
    for (int i = 0; i < n; i++) {
        int len = WideCharToMultiByte(CP_UTF8, 0, w[i], -1, NULL, 0, NULL, NULL);
        a[i] = malloc((size_t)len);
        WideCharToMultiByte(CP_UTF8, 0, w[i], -1, a[i], len, NULL, NULL);
    }
    LocalFree(w);
    *argc = n;
    return a;
}
#endif

static void buscar_programa_dir(void);
static void leer_pruebas(void);

int main(int argc, char **argv) {
    en_espanol();  // el idioma de los mensajes se decide antes de crear los hilos
#ifdef PILA_ALTERNA
    instalar_pila_alterna();
#endif
#ifdef _WIN32
    char **wargv = windows_setup(&argc);
    if (wargv) argv = wargv;
#endif
    clock_start();
    // dunac test: --duna-test=N corre el test N (y no es un argumento del programa).
    if (argc > 1 && strncmp(argv[1], "--duna-test=", 12) == 0) {
        test_numero = atoll(argv[1] + 12);
        argv[1] = argv[0];
        argv++;
        argc--;
    }
    for (int a = 0; a < MAX_ARENAS; a++) pthread_mutex_init(&arena_mu[a], NULL);
    size_t n = duna_nprocs > 0 ? (size_t)duna_nprocs : 1;
    enabled = calloc(n, sizeof(bool));
    last = calloc(n, sizeof(bool));
    pending = calloc(n, sizeof(atomic_bool));
#ifdef DUNA_HELGRIND
    // pending solo se accede con operaciones atómicas; en x86 una escritura atómica
    // relajada es un mov normal y Helgrind no la distingue de una escritura común.
    ANNOTATE_BENIGN_RACE_SIZED(pending, n * sizeof(atomic_bool), "pending es atómico");
#endif
    next_tick = calloc(n, sizeof(int64_t));
    after_done = calloc(n, sizeof(bool));
    outbufs = calloc(n, sizeof(Buf));
    trbufs = calloc(n, sizeof(Buf));
    nruns = calloc(n, sizeof(int64_t));
    nskipped = calloc(n, sizeof(int64_t));
    tracing = getenv("DUNA_TRACE") && strcmp(getenv("DUNA_TRACE"), "0") != 0;
    errbufs = calloc(n, sizeof(Buf));
    on_error = calloc(n, sizeof(int64_t));
    nfailed = calloc(n, sizeof(int64_t));
    bg_job = calloc(n, sizeof(Job *));
    bg_again = calloc(n, sizeof(bool));
    bg_force = calloc(n, sizeof(bool));
    bg_note = calloc(n, 1);
    bg_setup();
    proc_each = malloc(n * sizeof(int64_t));
    for (size_t i = 0; i < n; i++) proc_each[i] = -1;
    queues = calloc(duna_neach > 0 ? (size_t)duna_neach : 1, sizeof(Queue));
    for (int64_t k = 0; k < duna_neach; k++) {
        pthread_mutex_init(&queues[k].mu, NULL);
        proc_each[duna_each_proc[k]] = k;
    }
    par_items = calloc(n, sizeof(int64_t));
    exc_items = calloc(n, sizeof(int64_t));

    const char *h = getenv("DUNA_THREADS");
    long cores = h ? atol(h) : num_cores();
    if (cores < 1) cores = 1;
    nthreads = (int)(cores < (long)n ? cores : (long)n);

    loaded_mask |= 1ull << duna_sys_arena;  // la arena Sistema siempre está cargada
    buscar_programa_dir();  // antes de set_env: DUNA_PROGRAM_DIR no es del programa
    leer_pruebas();
    set_arguments(argc, argv);
    set_env();
    vivo_iniciar();
    in_init = true;
    wave_ms = now_ms();
    duna_program_init();
    in_init = false;
    scratch_reset();
    snprintf(wave_cause, sizeof wave_cause, "init");
    run_waves();

    event_loop();
    fflush(stdout);
    memory_report();
    return any_failed ? 101 : 0;
}

// ---------------------------------------------------------------- impresión

void duna_print_str(const char *s) { out(s, strlen(s)); }

#include <stdarg.h>
static void buf_printf(Buf *b, const char *fmt, ...) {
    char m[512];
    va_list ap;
    va_start(ap, fmt);
    int k = vsnprintf(m, sizeof m, fmt, ap);
    va_end(ap);
    if (k < 0) return;
    if ((size_t)k >= sizeof m) k = sizeof m - 1;
    Buf *saved = tl_out;
    tl_out = b;
    out(m, (size_t)k);
    tl_out = saved;
}

// Los dígitos de v en buf (al menos 21 bytes), sin snprintf: de a dos dígitos por
// tabla. Devuelve cuántos escribió.
static int fmt_int(char *buf, int64_t v) {
    static const char pares[] =
        "00010203040506070809101112131415161718192021222324252627282930313233343536373839"
        "40414243444546474849505152535455565758596061626364656667686970717273747576777879"
        "8081828384858687888990919293949596979899";
    char tmp[24];
    int i = 24;
    uint64_t u = v < 0 ? 0 - (uint64_t)v : (uint64_t)v;  // también INT64_MIN
    while (u >= 100) {
        unsigned d = (unsigned)(u % 100) * 2;
        u /= 100;
        tmp[--i] = pares[d + 1];
        tmp[--i] = pares[d];
    }
    if (u >= 10) {
        tmp[--i] = pares[u * 2 + 1];
        tmp[--i] = pares[u * 2];
    } else {
        tmp[--i] = (char)('0' + u);
    }
    if (v < 0) tmp[--i] = '-';
    int k = 24 - i;
    memcpy(buf, tmp + i, (size_t)k);
    return k;
}

void duna_print_int(int64_t v) {
    char buf[24];
    out(buf, (size_t)fmt_int(buf, v));
}

// str(v) de un entero: lo mismo que imprimiría print, directo en la memoria temporal.
void duna_str_int(DunaStr *o, int64_t v) {
    char buf[24];
    int k = fmt_int(buf, v);
    char *d = scratch_bytes(k);
    memcpy(d, buf, (size_t)k);
    o->p = d;
    o->len = k;
}

// Imprime el float más corto que, al volver a leerse, da exactamente el mismo valor.
void duna_print_ptr(const void *p) {
    char buf[32];
    snprintf(buf, sizeof buf, p ? "%p" : "nulo", p);
    out(buf, strlen(buf));
}

// f32: el texto más corto que vuelve al mismo f32.
// El texto con la menor precisión (decimales en plain, cifras si no) que vuelve a d al
// leerlo. Con más precisión el texto queda igual o más cerca de d, y como el redondeo
// es simétrico alrededor de d, también vuelve: se busca en forma binaria (unas 5
// pruebas en vez de hasta 17). En una potencia de dos el valor de abajo está más
// cerca que el de arriba (el redondeo no es simétrico): ahí se prueba una por una.
static void float_corto(char *buf, size_t sz, double d, bool f32, bool plain) {
    int lo = plain ? 0 : 1, hi = plain ? 24 : (f32 ? 9 : 17);
    const char *fmt = plain ? "%.*f" : "%.*g";
    int e;
    bool vuelve_igual = !(isfinite(d) && d != 0 && frexp(fabs(d), &e) == 0.5);
#define FLOAT_VUELVE(p) (snprintf(buf, sz, fmt, (p), d), f32 ? strtof(buf, NULL) == (float)d : strtod(buf, NULL) == d)
    if (!vuelve_igual) {
        for (int p = lo; p <= hi; p++)
            if (FLOAT_VUELVE(p)) return;
        return;
    }
    if (FLOAT_VUELVE(lo)) return;  // un entero (2.0) o un número corto: el caso común
    lo++;
    while (lo < hi) {  // la menor en [lo, hi] que vuelve (hi si ninguna)
        int m = (lo + hi) / 2;
        if (FLOAT_VUELVE(m)) hi = m;
        else lo = m + 1;
    }
#undef FLOAT_VUELVE
    snprintf(buf, sz, fmt, lo, d);
}

void duna_print_f32(float f) {
    char buf[64];
    double a = fabs((double)f);
    bool plain = isfinite(f) && (a == 0 || (a >= 1e-4 && a < 1e15));
    float_corto(buf, sizeof buf, (double)f, true, plain);
    if (plain && strchr(buf, '.')) {
        size_t n = strlen(buf);
        while (n > 2 && buf[n - 1] == '0' && buf[n - 2] != '.') buf[--n] = 0;
    }
    if (!strpbrk(buf, ".eEn")) strcat(buf, ".0");
    out(buf, strlen(buf));
}

void duna_print_float(double d) {
    char buf[400];
    double a = fabs(d);
    bool plain = isfinite(d) && (a == 0 || (a >= 1e-4 && a < 1e15));
    float_corto(buf, sizeof buf, d, false, plain);
    if (plain && strchr(buf, '.')) {  // sin ceros sobrantes al final
        size_t n = strlen(buf);
        while (n > 2 && buf[n - 1] == '0' && buf[n - 2] != '.') buf[--n] = 0;
    }
    if (!strpbrk(buf, ".eEn")) strcat(buf, ".0");
    duna_print_str(buf);
}

void duna_print_bool(bool b) { duna_print_str(b ? "true" : "false"); }

// ---------------------------------------------------------------- errores

void duna_panic_index(int64_t line, int64_t idx, int64_t len) {
    char m[160];
    snprintf(m, sizeof m, M("línea %lld: índice %lld fuera de rango (el slice tiene %lld elementos)"), (long long)line,
             (long long)idx, (long long)len);
    failure(m);
}

void duna_panic_div(int64_t line) {
    char m[96];
    snprintf(m, sizeof m, M("línea %lld: división entre cero"), (long long)line);
    failure(m);
}

void duna_panic_empty(int64_t line, const char *what) {
    char m[128];
    snprintf(m, sizeof m, M("línea %lld: %s de un flujo vacío"), (long long)line, what);
    failure(m);
}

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

#ifdef DUNA_JIT
// ---------------------------------------------------------------- dunac jit

DunaPrograma duna_programa;

static void (*al_salir[16])(void);
static int n_al_salir;
static pthread_mutex_t salir_mu = PTHREAD_MUTEX_INITIALIZER;

int duna_jit_atexit(void (*f)(void)) {
    pthread_mutex_lock(&salir_mu);
    int ok = n_al_salir < 16;
    if (ok) al_salir[n_al_salir++] = f;
    pthread_mutex_unlock(&salir_mu);
    return ok ? 0 : -1;
}

#ifdef __ANDROID__
// El ejecutor de Android (android/ejecutor) muestra el final en su consola y espera
// a que cierren la actividad; en dunac por adb no existe y se sale como siempre.
__attribute__((weak)) void duna_android_fin(int codigo);
#endif

// Como exit: la limpieza en orden inverso, stdio y fuera. Si dos hilos salen a la
// vez, el segundo espera (el primero termina el proceso).
_Noreturn void duna_jit_exit(int code) {
    pthread_mutex_lock(&salir_mu);
    while (n_al_salir > 0) al_salir[--n_al_salir]();
    fflush(NULL);
#ifdef __ANDROID__
    if (duna_android_fin) duna_android_fin(code);
#endif
    _exit(code);
}

const char *duna_jit_enlazar(void *(*buscar)(const char *nombre)) {
#define ENLAZAR(campo, nombre)                                   \
    if (!(*(void **)&duna_programa.campo = buscar(nombre))) return nombre;
    ENLAZAR(nprocs, "duna_nprocs")
    ENLAZAR(procs, "duna_procs")
    ENLAZAR(guards, "duna_guards")
    ENLAZAR(tick_ms, "duna_tick_ms")
    ENLAZAR(proc_arenas, "duna_proc_arenas")
    ENLAZAR(proc_names, "duna_proc_names")
    ENLAZAR(proc_level, "duna_proc_level")
    ENLAZAR(proc_flags, "duna_proc_flags")
    ENLAZAR(nslots, "duna_nslots")
    ENLAZAR(slot_trig_off, "duna_slot_trig_off")
    ENLAZAR(slot_trig, "duna_slot_trig")
    ENLAZAR(slot_names, "duna_slot_names")
    ENLAZAR(narenas, "duna_narenas")
    ENLAZAR(arena_names, "duna_arena_names")
    ENLAZAR(neach, "duna_neach")
    ENLAZAR(each_slot, "duna_each_slot")
    ENLAZAR(each_proc, "duna_each_proc")
    ENLAZAR(each_size, "duna_each_size")
    ENLAZAR(each_buf, "duna_each_buf")
    ENLAZAR(each_base, "duna_each_base")
    ENLAZAR(program_init, "duna_program_init")
    ENLAZAR(sys_slot, "duna_sys_slot")
    ENLAZAR(sys_arena, "duna_sys_arena")
    ENLAZAR(sys_used, "duna_sys_used")
    ENLAZAR(sys_escrito, "duna_sys_escrito")
    ENLAZAR(sys_ptr, "duna_sys_ptr")
    ENLAZAR(vivo_guardar, "duna_vivo_guardar")
#undef ENLAZAR
    return NULL;
}
#endif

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
