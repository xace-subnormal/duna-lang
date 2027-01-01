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

// Crea un hilo que nadie espera. Nace suelto (DETACHED): con pthread_detach justo después
// de crearlo, en Windows (winpthreads) a veces la función no empezaba nunca.
static bool hilo_suelto(void *(*f)(void *), void *arg) {
    pthread_t th;
    pthread_attr_t at;
    if (pthread_attr_init(&at) != 0) return false;
    bool ok = pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED) == 0 && pthread_create(&th, &at, f, arg) == 0;
    pthread_attr_destroy(&at);
    return ok;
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
#if (defined(_WIN32) && !defined(__SANITIZE_ADDRESS__)) || \
    (!defined(_WIN32) && !defined(__ANDROID__) && !defined(__wasm__) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__))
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

// Los últimos textos y slices que salieron de copiar con + en la memoria temporal.
// Si uno de ellos vuelve a crecer, la copia siguiente lleva capacidad de sobra y
// desde ahí acc + [x] solo escribe x, aunque calcular x haya reservado memoria (ver
// crecer). Solo crece en su lugar un valor que termina justo donde termina lo escrito:
// los demás valores que comparten el buffer no ven lo nuevo.
typedef struct {
    const unsigned char *p;
    size_t used, cap;  // bytes escritos y bytes reservados
} Creciente;

#define CRECIENTES 8
static _Thread_local Creciente crecientes[CRECIENTES];
static _Thread_local unsigned creciente_sig;

// Cómo quedó la memoria temporal al terminar el último duna_scratch_keep, y de qué
// bucle era. Si no se reservó nada desde entonces (los acumuladores solo crecieron en
// su lugar), no hay nada que liberar.
static _Thread_local struct {
    const void *m;            // la marca del bucle, y lo que decía: un bucle anidado tiene otra
    const Chunk *mc, *head;
    size_t mused, last_off;
} asentado;

// Al liberar o cambiar la memoria temporal: sus direcciones se pueden reutilizar.
static void crecientes_olvidar(void) {
    memset(crecientes, 0, sizeof crecientes);
    asentado.m = NULL;
}

static Creciente *creciente_de(const void *p) {
    for (int i = 0; p && i < CRECIENTES; i++)
        if (crecientes[i].p == p) return &crecientes[i];
    return NULL;
}

// Anota un buffer (o cambia lo anotado del que empieza en el mismo lugar).
static void creciente_poner(const void *p, size_t used, size_t cap) {
    Creciente *e = creciente_de(p);
    if (!e) e = &crecientes[creciente_sig++ % CRECIENTES];
    *e = (Creciente){p, used, cap};
}

static void scratch_reset(void) {
    crecientes_olvidar();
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

// Olvida los buffers reservados después de la marca, que se van a liberar. Los de antes
// siguen: el acumulador de un bucle no pierde su capacidad porque otro, adentro, libere.
static void crecientes_liberar(const Marca *m) {
    asentado.m = NULL;
    for (int i = 0; i < CRECIENTES; i++) {
        const unsigned char *p = crecientes[i].p;
        if (!p) continue;
        bool libre = m->c && p >= (unsigned char *)m->c + HDR + m->used && p < (unsigned char *)m->c + HDR + m->c->cap;
        for (Chunk *c = scratch; c && c != m->c && !libre; c = c->next)
            libre = p >= (unsigned char *)c + HDR && p < (unsigned char *)c + HDR + c->cap;
        if (libre) crecientes[i].p = NULL;
    }
}

// fin: la función termina y g es su resultado. No hay vuelta siguiente: se libera ya,
// y sin dejar capacidad de sobra.
static void conservar(const Marca *m, const Guardar *g, int64_t k, bool fin) {
    Chunk *head = scratch;
    if (!head) return;
    // La vuelta no reservó nada (lo común en un bucle de números): no hay nada que
    // liberar ni que mover.
    if (head == m->c && head->used == m->used) return;
    if (!fin && asentado.m == m && asentado.head == head && asentado.last_off == head->last_off && asentado.mc == m->c &&
        asentado.mused == m->used)
        return;
    size_t piso = m->used;      // lo que queda en el bloque marcado
    int64_t cruza = -1, nuevos = 0;
    size_t total = 0;
    unsigned char *base = m->c ? (unsigned char *)m->c + HDR : NULL;
    // ¿Cada argumento es de esta vuelta? Lo de antes de la marca no se toca; uno que
    // empieza antes y crece más allá (acc + [x] en su lugar) sube el piso.
    // Un argumento que ya está al principio de lo que se libera (justo en el piso
    // del bloque marcado, o al principio del bloque más nuevo) se deja donde está: así
    // un acumulador que crece en su lugar (acc + [x]) no se copia en cada vuelta.
    // Su capacidad de sobra (ver crecer) también se conserva.
    bool fresco[16];
    Creciente queda = {0}, en_piso = {0};
    int64_t en_cabeza = -1;
    size_t n_cabeza = 0;
    if (k > 16) return;
    for (int64_t i = 0; i < k; i++) {
        fresco[i] = false;
        const unsigned char *p = g[i].v->p;
        size_t n = (size_t)(g[i].v->len * g[i].esz);
        if (!p || n == 0) continue;
        if (head != m->c && p == (unsigned char *)head + HDR) {
            en_cabeza = i;
            if (n > n_cabeza) n_cabeza = n;  // puede haber varios que empiezan ahí
            Creciente *e = fin ? NULL : creciente_de(p);
            if (e && e->cap >= n) queda = *e;
            continue;
        }
        bool nuevo = false;
        for (Chunk *c = head; c && c != m->c; c = c->next)
            if (p >= (unsigned char *)c + HDR && p < (unsigned char *)c + HDR + c->cap) nuevo = true;
        if (!nuevo && base && p >= base && p < base + m->c->cap) {
            size_t off = (size_t)(p - base);
            if (off > m->used) nuevo = true;
            else if (off + n > piso) {
                Creciente *e = fin ? NULL : creciente_de(p);
                en_piso = e && e->cap >= n ? *e : (Creciente){p, n, n};
                piso = round16(off + en_piso.cap);
                cruza = i;
            }
        }
        if (nuevo) {
            fresco[i] = true;
            nuevos++;
            total += round16(n);
        }
    }
    // Compactar copia `total` bytes. Con un acumulador que crece (ver crecer) se espera
    // a que haya mucho más que eso para liberar: así no se copia en cada vuelta, y lo
    // que queda sin liberar no pasa de un múltiplo de lo que está en uso. El margen
    // cubre el buffer abandonado y la capacidad de sobra del que lo reemplaza.
    // Uno chico se compacta enseguida: queda en el piso del bucle, donde agregarle en
    // su lugar no obliga a revisar nada en cada vuelta.
    bool crece[16] = {false};
    bool alguno = false;
    for (int64_t i = 0; i < k; i++)
        if (!fin && fresco[i] && creciente_de(g[i].v->p)) crece[i] = alguno = true;
    if (alguno && total > 256) {
        size_t reservado = m->c ? m->c->used - m->used : 0;
        for (Chunk *c = head; c && c != m->c; c = c->next) reservado += c->used;
        if (reservado / 4 < total) return;
    }
    crecientes_liberar(m);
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
            if (queda.cap < n_cabeza) queda = (Creciente){(unsigned char *)head + HDR, n_cabeza, n_cabeza};
            VIVO((unsigned char *)head + HDR, queda.used);
            head->used = round16((int64_t)queda.cap);
            head->last_off = 0;
            head->last_len = queda.cap;
            creciente_poner(queda.p, queda.used, queda.cap);
        }
    }
    if (m->c) {
        if (m->c->used > piso) MUERTO(base + piso, m->c->used - piso);
        m->c->used = piso;
        if (cruza >= 0) {  // sigue pudiendo crecer
            m->c->last_off = (size_t)(en_piso.p - base);
            m->c->last_len = en_piso.cap;
            creciente_poner(en_piso.p, en_piso.used, en_piso.cap);
        } else if (m->c->last_off != m->last_off) {
            // Lo último de antes de la marca pudo crecer dentro de su redondeo, y no se
            // sabe cuánto: no se vuelve a agrandar en su lugar (pisaría a quien creció).
            m->c->last_off = NO_LAST;
        }
    }
    if (nuevos) {
        size_t o = 0;
        for (int64_t i = 0; i < k; i++)
            if (fresco[i]) {
                size_t n = (size_t)(g[i].v->len * g[i].esz);
                size_t cap = crece[i] && n > 256 ? n * 2 : n;  // sigue creciendo sin copiarse
                unsigned char *d = duna_alloc(0, (int64_t)cap);
                memcpy(d, tmp + o, n);
                MUERTO(d + n, cap - n);
                g[i].v->p = d;
                if (crece[i]) creciente_poner(d, n, cap);
                o += round16(n);
            }
        if (tmp != pila) free(tmp);
    }
    if (!fin && scratch->last_off != NO_LAST) {
        asentado.m = m;
        asentado.mc = m->c;
        asentado.mused = m->used;
        asentado.head = scratch;
        asentado.last_off = scratch->last_off;
    }
}

void duna_scratch_keep(const Marca *m, const Guardar *g, int64_t k) { conservar(m, g, k, false); }

// Al salir de una función con un bucle así: de lo que reservó solo queda su resultado.
void duna_scratch_fin(const Marca *m, const Guardar *g, int64_t k) { conservar(m, g, k, true); }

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

// p (have bytes) seguido de los extra bytes de q, en la memoria temporal: lo que hace +
// con textos y slices cuando p no es lo último reservado (eso ya lo probó quien llama,
// con scratch_extend). Crece en su lugar si su buffer tiene capacidad de sobra; si no,
// copia.
static inline void copia_corta(unsigned char *d, const unsigned char *s, size_t n);

static void *crecer(const void *p, int64_t have, const void *q, int64_t extra) {
    if (extra > INT64_MAX / 4 - have) failure(M("sin memoria"));
    size_t n = (size_t)(have + extra), cap = n;
    Creciente *e = have > 0 ? creciente_de(p) : NULL;
    if (e) {
        if (e->used == (size_t)have && n <= e->cap) {
            VIVO(p, n);
            copia_corta((unsigned char *)p + have, q, (size_t)extra);
            e->used = n;
            return (void *)p;
        }
        // Ya creció antes: que la próxima no copie. Si es lo último reservado, solo se
        // llenó el bloque: el siguiente es más grande y scratch_extend sigue alcanzando.
        Chunk *c = scratch;
        bool ultimo = c && c->last_off != NO_LAST && p == (unsigned char *)c + HDR + c->last_off &&
                      c->last_len == (size_t)have;
        if (!ultimo) cap = n * 2;
    }
    unsigned char *d = duna_alloc(0, (int64_t)cap);
    if (have > 0) memcpy(d, p, (size_t)have);
    if (extra > 0) memcpy(d + have, q, (size_t)extra);
    MUERTO(d + n, cap - n);
    creciente_poner(d, n, cap);
    return d;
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
       SYS_MANDOS, SYS_SONIDOS, SYS_MEZCLA, SYS_SONANDO, SYS_PASADAS, SYS_VENTANA, SYS_NOMBRES, N_SYS };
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
    else if (slot == duna_sys_slot[SYS_DIBUJO] || slot == duna_sys_slot[SYS_PASADAS]) dibujo_nuevo = true;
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

// Modos de un reparto (los elige el compilador para cada map):
// PAR_PESADO: cada elemento es caro (adentro hay bucles: tuberías, fold, recursión),
//   así que se reparte desde tantos elementos como hilos, en tramos de hasta 1.
// PAR_ENTREGAR: el resultado apunta a memoria temporal (elementos con slices o
//   textos). Los ayudantes no la vacían al terminar cada tramo: al final del
//   reparto le entregan sus bloques al hilo que llamó, que los suma a
//   su propia memoria temporal.
#define PAR_PESADO 1
#define PAR_ENTREGAR 2
static int64_t par_flags;
static struct Chunk *par_entregados;  // bloques de los ayudantes, con par_mu
static void par_entregar(void);
static void par_recibir(void);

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
        // El resultado no apunta a la memoria temporal, salvo con PAR_ENTREGAR.
        if (helper && !(par_flags & PAR_ENTREGAR)) scratch_reset();
    }
    if (helper && (par_flags & PAR_ENTREGAR)) par_entregar();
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
            if (!hilo_suelto(par_helper, NULL)) break;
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

static void par_go_x(ParFn fn, void *ctx, int64_t n, int64_t chunk, int64_t flags);

void duna_parallel_for_x(ParFn fn, void *ctx, int64_t n, int64_t flags) {
    if (par_inside || !par_init()) {
        fn(ctx, 0, n);
        return;
    }
    // Sin ayudantes, con pocos elementos o si otro proceso los está usando: en este hilo.
    // Un map pesado con menos elementos que hilos tampoco: dejaría hilos sin usar, y
    // los repartos de adentro (sus tuberías) ya no se podrían repartir.
    int64_t minimo = (flags & PAR_PESADO) ? par_helpers + 1 : par_min;
    if (par_helpers == 0 || n < minimo || pthread_mutex_trylock(&par_busy) != 0) {
        fn(ctx, 0, n);
        return;
    }
    int64_t c = n / (4 * (par_helpers + 1));
    if (flags & PAR_PESADO) c = c < 1 ? 1 : c;
    else c = c < 256 ? 256 : c;
    par_go_x(fn, ctx, n, c, flags);
}

void duna_parallel_for(ParFn fn, void *ctx, int64_t n) { duna_parallel_for_x(fn, ctx, n, 0); }

// Al final de un reparto con PAR_ENTREGAR, en un ayudante: sus bloques temporales
// (con los resultados) pasan a par_entregados, y empieza con la memoria vacía.
static void par_entregar(void) {
    Chunk *c = scratch;
    if (!c || (c->used == 0 && !c->next)) return;
    Chunk *fin = c;
    while (fin->next) fin = fin->next;
    mu_lock(&par_mu);
    fin->next = par_entregados;
    par_entregados = c;
    mu_unlock(&par_mu);
    scratch = NULL;
    crecientes_olvidar();
}

// En el hilo que llamó: los bloques entregados pasan a ser los más nuevos de su memoria
// temporal. Así los libera quien libere lo que él mismo reservó: el final del proceso,
// la vuelta de un bucle (duna_scratch_keep) o el trabajo de un proceso de fondo.
static void par_recibir(void) {
    mu_lock(&par_mu);
    Chunk *c = par_entregados;
    par_entregados = NULL;
    mu_unlock(&par_mu);
    if (!c) return;
    Chunk *fin = c;
    while (fin->next) fin = fin->next;
    fin->next = scratch;
    scratch = c;
}

// Reparte n elementos en tramos de chunk entre los ayudantes y este hilo. Llamar con
// par_busy tomado (lo suelta al terminar).
static void par_go(ParFn fn, void *ctx, int64_t n, int64_t chunk) { par_go_x(fn, ctx, n, chunk, 0); }

static void par_go_x(ParFn fn, void *ctx, int64_t n, int64_t chunk, int64_t flags) {
    mu_lock(&par_mu);
    par_flags = flags;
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
    if (flags & PAR_ENTREGAR) par_recibir();  // antes de soltar los ayudantes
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
            if (!hilo_suelto(worker, NULL)) fatal(M("no pude crear un hilo"));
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
                                        "Request", "Packet", "Env", "Pads", "Sounds", "Mixer", "Playing",
                                        "Passes", "Window", "KeyNames"};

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

#include "entrada.inc"

#include "red.inc"


// ---- ventana
// Con una ventana abierta, el bucle publica un Cuadro por cada cuadro del monitor:
// antes actualiza Teclas y Raton, después de las oleadas muestra Pantalla si
// cambió. Si el sistema espera la sincronía vertical al mostrar, el ritmo lo marca
// el monitor; si no, el reloj (proximo_cuadro).

static double proximo_cuadro, ultimo_cuadro;
static int64_t cuadros;
static int64_t ventana_w, ventana_h;
static _Atomic int64_t cuadro_pedido;  // frame_size: ancho << 32 | alto (0: nada); lo aplica mostrar_pantalla
static bool pantalla_vieja;  // Pantalla se escribió para otro tamaño: no se muestra hasta que la reescriban
static bool modo_gpu;  // el programa escribe Gpu o Dibujo: la ventana dibuja con sandstorm
static SysStr teclas_buf[2][64];  // las dos últimas listas publicadas (como kept)
static int teclas_ix, nteclas_antes;
static VtRaton raton_antes;
static VtVentana ventana_antes;
static VtNombreTecla nombres_tec[2][VT_NOMBRES];  // como teclas_buf: las dos últimas listas publicadas
static SysEnv nombres_ent[2][VT_NOMBRES];
static int nombres_ix;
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
    modo_gpu = duna_sys_escrito & (1ll << SYS_GPU | 1ll << SYS_DIBUJO | 1ll << SYS_PASADAS);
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
    // Window ya vale para lo que corre antes del primer cuadro (on start), que es cuando
    // se publica.
    VtVentana v;
    vt_estado(&v);
    memcpy(duna_sys_ptr[SYS_VENTANA], &v, sizeof v);
    proximo_cuadro = now();
}

void duna_capturar_raton(bool si) { vt_capturar(si); }

void duna_cuadro(int64_t w, int64_t h, int64_t line) {
    char m[200];
    if (!vt_abierta()) snprintf(m, sizeof m, M("línea %lld: frame_size: no hay una ventana abierta"), (long long)line);
    else if (w <= 0 || h <= 0 || w > 16384 || h > 16384)
        snprintf(m, sizeof m, M("línea %lld: frame_size: tamaño inválido: %lld × %lld"), (long long)line, (long long)w, (long long)h);
    else {
        atomic_store(&cuadro_pedido, w << 32 | h);
        return;
    }
    failure(m);
}

void duna_pantalla_completa(bool si) { vt_completa(si); }

#include "sonido.inc"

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
#ifdef __wasm__
    vivo_dir = d;  // la página llama a duna_web_guardar entre un paso y otro
#elif !defined(_WIN32)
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
    crecientes_olvidar();
    j->rec = duna_alloc(0, size);
    return j->rec;
}

static void bg_calc(Job *j) {
    Chunk *saved = scratch;
    Buf *saved_out = tl_out;
    int64_t saved_cur = current;
    duna_jmp_buf jb, *saved_jmp = fail_jmp;
    scratch = j->mem;
    crecientes_olvidar();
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
    crecientes_olvidar();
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
    crecientes_olvidar();
    memcpy(j->gen, arena_gen, sizeof arena_gen);
    bg_running++;
    if (!bg_wait) {
        if (hilo_suelto(bg_thread, j)) return;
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

#ifdef __wasm__
// En una página no se puede esperar: en vez de poll(), event_loop vuelve y deja en
// web_espera los milisegundos que faltan (-1: hasta que llegue entrada). El navegador
// llama a duna_web_paso (al final de este archivo) cuando pasan, y sigue donde quedó.
static bool web_pausa;
static int web_espera;
__attribute__((import_module("web"), import_name("hay_entrada"))) int web_hay_entrada(void);
#endif

static void event_loop(void) {
#ifdef __wasm__
    if (!web_pausa)
#endif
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
#elif defined(__wasm__)
        if (!web_pausa) {
            web_pausa = true;
            web_espera = timeout;
            return;
        }
        web_pausa = false;
        int r = 0;
        if (in_ix >= 0 && web_hay_entrada()) fds[in_ix].revents = POLLIN, r = 1;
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

#include "archivos.inc"

#include "guardado.inc"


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
#ifdef __wasm__
    if (web_pausa) return -1;  // sigue en duna_web_paso
#endif
    fflush(stdout);
    memory_report();
    return any_failed ? 101 : 0;
}

#ifdef __wasm__
// Corre lo que toque y devuelve cuántos milisegundos esperar hasta la próxima llamada,
// o -1 si solo falta que llegue entrada. Cuando el programa termina, sale con exit.
__attribute__((export_name("duna_web_paso"))) int duna_web_paso(void) {
    event_loop();
    if (web_pausa) return web_espera;
    fflush(stdout);
    memory_report();
    exit(any_failed ? 101 : 0);
}
__attribute__((export_name("duna_web_espera"))) int duna_web_espera(void) { return web_espera; }
// Recarga en caliente: guarda las arenas con estado, que toma el programa siguiente.
__attribute__((export_name("duna_web_guardar"))) void duna_web_guardar(void) {
    fflush(stdout);
    duna_vivo_guardar();
}
#endif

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

#include "textos.inc"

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
// El ejecutor de Android (android/runner) muestra el final en su consola y espera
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

#include "colecciones.inc"
