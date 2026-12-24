// Parte del runtime de Duna (se incluye en duna_rt.c, una sola unidad de compilación).
// Archivos y sistema: las arenas en archivos, read_file y compañía, exec,
// remove_file, rename y file_info.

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
#if (defined(__ANDROID__) && __ANDROID_API__ < 28) || defined(__wasm__)
#define DUNA_SIN_SPAWN  // posix_spawn llega con Android 9: antes, fork y exec (en WebAssembly, fallan)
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
