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
// DUNA_HILOS=n fija la cantidad de hilos (1 = todo secuencial).
//
// Fallos: si un proceso falla (error(...), try o un pánico como un índice fuera de
// rango), la activación se abandona con longjmp y sus escrituras no se publican.
// El supervisor aplica lo que init indicó con start (stop por defecto). El programa
// termina con código 101 si algún proceso se detuvo por un fallo.
#define _GNU_SOURCE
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
#include <time.h>
#include <unistd.h>

typedef struct {
    void *p;
    int64_t len;
} DunaSlice;

// ---- tablas generadas por el compilador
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
extern const int64_t duna_narenas;
extern const char *const duna_arena_names[];
extern const int64_t duna_neach;
extern const int64_t duna_each_slot[];
extern const int64_t duna_each_proc[];
extern const int64_t duna_each_size[];
extern void *const duna_each_buf[];
extern void **const duna_each_base[];
extern void duna_program_init(void);

#define FLAG_EXCLUSIVE 1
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
static _Thread_local Buf *tl_out;     // NULL: escribir directo a stdout

static void out(const char *s, size_t n) {
    Buf *b = tl_out;
    if (!b) {
        fwrite(s, 1, n, stdout);
        return;
    }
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

static void flush_buf(Buf *b) {
    if (b->len) fwrite(b->p, 1, b->len, stdout);
    b->len = 0;
}

static void fatal(const char *msg) {
    if (tl_out) flush_buf(tl_out);
    fflush(stdout);
    fprintf(stderr, "\nerror en tiempo de ejecución");
    if (current >= 0) fprintf(stderr, " (proceso '%s')", duna_proc_names[current]);
    fprintf(stderr, ": %s\n", msg);
    _exit(101);
}

// Dentro de un proceso, un fallo vuelve a run_once; fuera (init), termina el programa.
static _Thread_local jmp_buf *fail_jmp;
static _Thread_local char fail_msg[320];

static void failure(const char *msg) {
    if (fail_jmp) {
        snprintf(fail_msg, sizeof fail_msg, "%s", msg);
        longjmp(*fail_jmp, 1);
    }
    fatal(msg);
}

typedef struct {
    const char *msg;
    int64_t len, line;
} DunaErr;

void duna_fail(const DunaErr *e) {
    char m[300];
    snprintf(m, sizeof m, "línea %lld: %.*s", (long long)e->line, (int)e->len, e->msg);
    failure(m);
}

// ---------------------------------------------------------------- arenas
// Cada arena es una lista de bloques; reservar es avanzar un puntero.
// Descargar una arena libera toda su memoria de una vez. La arena 0 (temporal)
// es propia de cada hilo; las demás se protegen con un mutex.

typedef struct Chunk {
    struct Chunk *next;
    size_t cap, used;
} Chunk;

#define HDR ((sizeof(Chunk) + 15) & ~(size_t)15)
#define MAX_ARENAS 64

static Chunk *arena_head[MAX_ARENAS];
static pthread_mutex_t arena_mu[MAX_ARENAS];
static _Thread_local Chunk *scratch;
static uint64_t loaded_mask = 1;  // la arena 0 (temporal) siempre está cargada

static void *bump(Chunk **head, size_t n) {
    Chunk *c = *head;
    if (!c || c->used + n > c->cap) {
        size_t cap = c ? c->cap * 2 : 64 * 1024;
        while (cap < n) cap *= 2;
        Chunk *nc = malloc(HDR + cap);
        if (!nc) fatal("sin memoria");
        nc->next = c;
        nc->cap = cap;
        nc->used = 0;
        *head = c = nc;
    }
    void *p = (unsigned char *)c + HDR + c->used;
    c->used += n;
    return p;
}

void *duna_alloc(int64_t a, int64_t bytes) {
    size_t n = ((size_t)(bytes > 0 ? bytes : 0) + 15) & ~(size_t)15;
    if (a == 0) return bump(&scratch, n);
    mu_lock(&arena_mu[a]);
    void *p = bump(&arena_head[a], n);
    mu_unlock(&arena_mu[a]);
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
}

static void scratch_reset(void) { chunks_reset(scratch); }

void duna_arena_load(int64_t a) {
    chunks_reset(arena_head[a]);
    loaded_mask |= 1ull << a;
}

void duna_arena_unload(int64_t a) {
    Chunk *c = arena_head[a];
    while (c) {
        Chunk *nx = c->next;
        free(c);
        c = nx;
    }
    arena_head[a] = NULL;
    loaded_mask &= ~(1ull << a);
}

// Con DUNA_MEMORIA=1, al terminar se informa cuánta memoria reservó cada arena.
static size_t peak_reserved[MAX_ARENAS];

static void note_reserved(int64_t a) {
    size_t r = 0;
    for (Chunk *c = arena_head[a]; c; c = c->next) r += HDR + c->cap;
    if (r > peak_reserved[a]) peak_reserved[a] = r;
}

static void memory_report(void) {
    if (!getenv("DUNA_MEMORIA")) return;
    fprintf(stderr, "memoria por arena (KiB):\n  %-16s %12s %12s %12s\n", "arena", "en uso", "reservada", "pico");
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

// Si p es lo último que se reservó en la arena y hay espacio, lo agranda sin moverlo.
static bool grow_in_place(int64_t a, void *p, size_t old, size_t nw) {
    Chunk *c = arena_head[a];
    if (!c || (unsigned char *)p + old != (unsigned char *)c + HDR + c->used) return false;
    if (c->used - old + nw > c->cap) return false;
    c->used = c->used - old + nw;
    return true;
}

// Asegura que un buffer de la arena tenga lugar para n elementos. La capacidad se
// duplica (lo que queda abandonado en la arena suma menos que el bloque actual) y,
// si el bloque es el último de la arena, crece en su lugar. No conserva el contenido
// si se mueve.
static void grow_buf(void **buf, int64_t *cap, int64_t arena, int64_t n, int64_t esz) {
    if (n <= *cap && *buf) return;
    int64_t nc = *cap * 2;
    if (nc < n) nc = n;
    if (nc < 4) nc = 4;
    // Con el mutex de la arena: otros procesos pueden estar reservando en ella.
    mu_lock(&arena_mu[arena]);
    bool inplace = *buf && grow_in_place(arena, *buf, round16(*cap * esz), round16(nc * esz));
    if (!inplace) *buf = bump(&arena_head[arena], round16(nc * esz));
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

static struct timespec t0;

static double now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)(ts.tv_sec - t0.tv_sec) + (double)(ts.tv_nsec - t0.tv_nsec) * 1e-9;
}

double duna_time(void) { return now(); }

static void sleep_until(double t) {
    double d = t - now();
    if (d <= 0) return;
    struct timespec ts;
    ts.tv_sec = (time_t)d;
    ts.tv_nsec = (long)((d - (double)ts.tv_sec) * 1e9);
    while (nanosleep(&ts, &ts) != 0) {
    }
}

// ---------------------------------------------------------------- procesos

static bool *enabled, *last;
static atomic_bool *pending;
static double *next_tick;
static int64_t *on_error;     // política del supervisor por proceso
static int64_t *nfailed;      // fallos de la última ejecución
static Buf *errbufs;          // mensajes de error de la última ejecución
static bool any_failed, in_init;

void duna_changed(int64_t slot) {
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
            if (!q->p) fatal("sin memoria");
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
            *cur = aligned_alloc(16, (*curcap + 15) & ~(size_t)15);
            if (!*cur) fatal("sin memoria");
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
    if (duna_tick_ms[p] > 0) next_tick[p] = now() + (double)duna_tick_ms[p] / 1000.0;
}

void duna_stop(int64_t p) {
    enabled[p] = false;
    atomic_store(&pending[p], false);
    if (proc_each[p] >= 0) queue_clear(&queues[proc_each[p]]);
}

void duna_exit(int64_t code) {
    fflush(stdout);
    memory_report();
    exit((int)code);
}

static bool arenas_ok(int64_t i) { return (duna_proc_arenas[i] & loaded_mask) == duna_proc_arenas[i]; }

static void buf_printf(Buf *b, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

// Una activación. Si falla, el proceso no publicó nada (publica al terminar):
// se descarta la memoria temporal y se anota el error para el supervisor.
static bool run_once(int64_t i) {
    jmp_buf jb;
    volatile bool ok = true;
    fail_jmp = &jb;
    if (setjmp(jb) == 0) {
        bool run = true;
        if (duna_guards[i]) {
            // when(cond): solo se activa cuando la condición pasa de falsa a verdadera.
            bool v = duna_guards[i]();
            scratch_reset();
            run = v && !last[i];
            last[i] = v;
        }
        if (run) duna_procs[i]();
    } else {
        ok = false;
        nfailed[i]++;
        static const char *const what[] = {"el proceso se detiene", "el proceso sigue activo", "el programa termina"};
        buf_printf(&errbufs[i], "error en tiempo de ejecución (proceso '%s'): %s; %s\n", duna_proc_names[i], fail_msg,
                   what[on_error[i]]);
    }
    fail_jmp = NULL;
    scratch_reset();
    return ok;
}

static void run_proc(int64_t i, bool buffered) {
    current = i;
    tl_out = buffered ? &outbufs[i] : NULL;
    int64_t k = proc_each[i];
    if (k < 0) {
        run_once(i);
    } else {
        // on each: una activación por cada valor en la cola, en orden.
        while (queue_pop(&queues[k], &queues[k].cur, &queues[k].curcap)) {
            memcpy(duna_each_buf[k], queues[k].cur, (size_t)duna_each_size[k]);
            *duna_each_base[k] = queues[k].cur;
            if (!run_once(i) && on_error[i] != ON_ERROR_CONTINUE) break;
        }
    }
    current = -1;
    tl_out = NULL;
}

// Después de cada ejecución (en el hilo principal y en orden): imprime la salida y
// los errores, y el supervisor aplica la política del proceso si falló.
static void after_run(int64_t i) {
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
            if (pthread_create(&th, NULL, worker, NULL) != 0) fatal("no pude crear un hilo");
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

static void run_waves(void) {
    long passes = 0;
    for (;;) {
        int64_t i = 0;
        while (i < duna_nprocs) {
            int64_t lvl = duna_proc_level[i], np = 0, ne = 0;
            for (; i < duna_nprocs && duna_proc_level[i] == lvl; i++) {
                if (!atomic_exchange(&pending[i], false)) continue;
                if (!enabled[i] || !arenas_ok(i)) continue;
                if (duna_proc_flags[i] & FLAG_EXCLUSIVE) exc_items[ne++] = i;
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
            fatal("demasiadas activaciones seguidas: un ciclo entre procesos (unsafe) no se estabiliza");
    }
}

int main(void) {
    clock_gettime(CLOCK_MONOTONIC, &t0);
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
    next_tick = calloc(n, sizeof(double));
    outbufs = calloc(n, sizeof(Buf));
    errbufs = calloc(n, sizeof(Buf));
    on_error = calloc(n, sizeof(int64_t));
    nfailed = calloc(n, sizeof(int64_t));
    proc_each = malloc(n * sizeof(int64_t));
    for (size_t i = 0; i < n; i++) proc_each[i] = -1;
    queues = calloc(duna_neach > 0 ? (size_t)duna_neach : 1, sizeof(Queue));
    for (int64_t k = 0; k < duna_neach; k++) {
        pthread_mutex_init(&queues[k].mu, NULL);
        proc_each[duna_each_proc[k]] = k;
    }
    par_items = calloc(n, sizeof(int64_t));
    exc_items = calloc(n, sizeof(int64_t));

    const char *h = getenv("DUNA_HILOS");
    long cores = h ? atol(h) : sysconf(_SC_NPROCESSORS_ONLN);
    if (cores < 1) cores = 1;
    nthreads = (int)(cores < (long)n ? cores : (long)n);

    in_init = true;
    duna_program_init();
    in_init = false;
    scratch_reset();
    run_waves();

    for (;;) {
        double best = INFINITY;
        for (int64_t i = 0; i < duna_nprocs; i++)
            if (enabled[i] && duna_tick_ms[i] > 0 && arenas_ok(i) && next_tick[i] < best) best = next_tick[i];
        if (best == INFINITY) break;  // nada más que hacer
        fflush(stdout);
        sleep_until(best);
        double t = now();
        for (int64_t i = 0; i < duna_nprocs; i++) {
            if (!enabled[i] || duna_tick_ms[i] <= 0 || next_tick[i] > t + 1e-6) continue;
            atomic_store(&pending[i], true);
            double ms = (double)duna_tick_ms[i] / 1000.0;
            next_tick[i] += ms;
            if (next_tick[i] < t) next_tick[i] = t + ms;  // no acumular retraso
        }
        run_waves();
    }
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

void duna_print_int(int64_t v) {
    char buf[32];
    int k = snprintf(buf, sizeof buf, "%lld", (long long)v);
    out(buf, (size_t)k);
}

// Imprime el float más corto que, al volver a leerse, da exactamente el mismo valor.
void duna_print_float(double d) {
    char buf[400];
    double a = fabs(d);
    bool plain = isfinite(d) && (a == 0 || (a >= 1e-4 && a < 1e15));
    for (int prec = plain ? 0 : 1; prec <= (plain ? 24 : 17); prec++) {
        snprintf(buf, sizeof buf, plain ? "%.*f" : "%.*g", prec, d);
        if (strtod(buf, NULL) == d) break;
    }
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
    snprintf(m, sizeof m, "línea %lld: índice %lld fuera de rango (el slice tiene %lld elementos)", (long long)line,
             (long long)idx, (long long)len);
    failure(m);
}

void duna_panic_div(int64_t line) {
    char m[96];
    snprintf(m, sizeof m, "línea %lld: división entre cero", (long long)line);
    failure(m);
}

void duna_panic_empty(int64_t line, const char *what) {
    char m[128];
    snprintf(m, sizeof m, "línea %lld: %s de un flujo vacío", (long long)line, what);
    failure(m);
}

// ---------------------------------------------------------------- strings
// Un string es { ptr, bytes } en UTF-8, inmutable. Los resultados se reservan en la
// arena temporal del hilo; al publicarse en un dato, el código generado los copia a
// la arena del dato.

typedef struct {
    const char *p;
    int64_t len;
} DunaStr;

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
int64_t duna_str_chars(const char *p, int64_t n) {
    int64_t k = 0;
    for (int64_t i = 0; i < n; i++) k += ((unsigned char)p[i] & 0xC0) != 0x80;
    return k;
}

void duna_str_concat(DunaStr *o, const char *a, int64_t an, const char *b, int64_t bn) {
    char *d = scratch_bytes(an + bn);
    if (an) memcpy(d, a, (size_t)an);
    if (bn) memcpy(d + an, b, (size_t)bn);
    o->p = d;
    o->len = an + bn;
}

static int64_t find(const char *h, int64_t hn, const char *s, int64_t sn, int64_t from) {
    if (sn == 0) return from <= hn ? from : -1;
    for (int64_t i = from; i + sn <= hn; i++)
        if (h[i] == s[0] && memcmp(h + i, s, (size_t)sn) == 0) return i;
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
    int k = snprintf(m, sizeof m, "\"%.*s\" no es un %s", (int)(n > 60 ? 60 : n), p, what);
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
    if (!*c || *end || errno) return parse_error(p, n, line, "número entero");
    *out = v;
    return NULL;
}

void *duna_parse_float(const char *p, int64_t n, int64_t line, double *out) {
    char *c = trimmed_cstr(p, n), *end;
    errno = 0;
    double v = strtod(c, &end);
    *out = 0;
    if (!*c || *end || errno == ERANGE) return parse_error(p, n, line, "número");
    *out = v;
    return NULL;
}

// s[a:b] con posiciones en caracteres (como len). s[i] es s[i:i+1].
void duna_str_slice(DunaStr *o, const char *p, int64_t n, int64_t lo, int64_t hi, bool toEnd, int64_t line) {
    int64_t chars = duna_str_chars(p, n);
    if (toEnd) hi = chars;
    if (lo < 0 || hi > chars || lo > hi) {
        char m[200];
        snprintf(m, sizeof m, "línea %lld: posiciones %lld:%lld fuera de rango (el string tiene %lld caracteres)",
                 (long long)line, (long long)lo, (long long)hi, (long long)chars);
        failure(m);
    }
    int64_t i = 0, c = 0, a = n, b = n;
    for (; i <= n; i++) {
        if (i == n || ((unsigned char)p[i] & 0xC0) != 0x80) {
            if (c == lo && a == n) a = i;
            if (c == hi) {
                b = i;
                break;
            }
            c++;
        }
    }
    o->p = p + a;
    o->len = b - a;
}

// find(s, t): posición (en caracteres) de la primera aparición de t, o -1.
int64_t duna_str_find(const char *h, int64_t hn, const char *s, int64_t sn) {
    int64_t i = find(h, hn, s, sn, 0);
    return i < 0 ? -1 : duna_str_chars(h, i);
}

void duna_slice_concat(DunaSlice *o, const void *a, int64_t an, const void *b, int64_t bn, int64_t esz) {
    unsigned char *d = duna_alloc(0, (an + bn) * esz);
    if (an) memcpy(d, a, (size_t)(an * esz));
    if (bn) memcpy(d + an * esz, b, (size_t)(bn * esz));
    o->p = d;
    o->len = an + bn;
}

void duna_panic_slice(int64_t line, int64_t lo, int64_t hi, int64_t len) {
    char m[200];
    snprintf(m, sizeof m, "línea %lld: trozo %lld:%lld fuera de rango (el slice tiene %lld elementos)", (long long)line,
             (long long)lo, (long long)hi, (long long)len);
    failure(m);
}
