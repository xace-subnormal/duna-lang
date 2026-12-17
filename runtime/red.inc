// Parte del runtime de Duna (se incluye en duna_rt.c, una sola unidad de compilación).
// Red: TLS (OpenSSL con dlopen), conexiones por líneas, HTTP (http.inc) y
// conexiones binarias y de flujo (binario.inc).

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
#ifdef _WIN32
        err = WSAGetLastError();  // antes de cerrar: closesocket lo cambia
#else
        err = errno;
#endif
        sock_close(fd);
        fd = BAD_SOCK;
    }
    freeaddrinfo(res);
    if (fd == BAD_SOCK) {
#ifdef _WIN32
        snprintf(m, sizeof m, M("no pude conectarme a %s:%lld: error de Winsock %d"), host, (long long)port, err);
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
