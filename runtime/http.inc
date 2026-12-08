// ---- HTTP/1.1 sobre TCP. Se incluye desde duna_rt.c, después de la sección de red.
//
// Servidor: http_listen(puerto) y http_listen_public(puerto) abren un puerto; cada
// petición completa se publica en el dato del sistema Request (un HttpRequest, para
// on each(Request)) y queda pendiente hasta respond(id, estado, cabeceras, cuerpo).
// Las conexiones son aparte de las de listen/connect: no salen por Message ni cuentan
// en Connections. Sin TLS (para https, un proxy delante).
//
// Cliente: http_get, http_post y http_request. Bloqueante, como connect y exec: el
// proceso corre solo, y en un proceso de fondo no frena a nadie. Con https:// usa la
// TLS de connect_tls (tls_saludar y compañía).

#define HTTP_PUERTOS 8
#define HTTP_CONEXIONES 64
#define HTTP_MAX_CABECERA (64 * 1024)     // la línea de pedido y las cabeceras
#define HTTP_MAX_CUERPO (16 * 1024 * 1024)
#define HTTP_MAX_CABECERAS 100

#ifndef _WIN32
#include <sys/time.h>  // struct timeval
#endif

int64_t duna_str_cmp(const char *a, int64_t an, const char *b, int64_t bn);

typedef struct {
    DunaStr k, v;
} HttpPar;  // una entrada de [string: string]

typedef struct {
    int64_t id;
    DunaStr method, path, query;
    DunaSlice headers;  // []HttpPar ordenado por clave
    DunaStr body;
} HttpPeticion;

typedef struct {
    int64_t status;
    DunaSlice headers;
    DunaStr body;
} HttpRespuesta;

// ---------------------------------------------------------------- comunes

static const char *http_texto_estado(int64_t c) {
    switch (c) {
        case 100: return "Continue";
        case 101: return "Switching Protocols";
        case 200: return "OK";
        case 201: return "Created";
        case 202: return "Accepted";
        case 204: return "No Content";
        case 206: return "Partial Content";
        case 301: return "Moved Permanently";
        case 302: return "Found";
        case 303: return "See Other";
        case 304: return "Not Modified";
        case 307: return "Temporary Redirect";
        case 308: return "Permanent Redirect";
        case 400: return "Bad Request";
        case 401: return "Unauthorized";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 406: return "Not Acceptable";
        case 408: return "Request Timeout";
        case 409: return "Conflict";
        case 410: return "Gone";
        case 411: return "Length Required";
        case 413: return "Content Too Large";
        case 415: return "Unsupported Media Type";
        case 422: return "Unprocessable Content";
        case 429: return "Too Many Requests";
        case 431: return "Request Header Fields Too Large";
        case 500: return "Internal Server Error";
        case 501: return "Not Implemented";
        case 502: return "Bad Gateway";
        case 503: return "Service Unavailable";
        case 504: return "Gateway Timeout";
        default: return "";
    }
}

// Dónde empieza el cuerpo: después de la primera línea vacía (\r\n\r\n o \n\n), o 0.
static size_t http_fin_cabecera(const char *p, size_t n) {
    for (size_t i = 0; i + 1 < n; i++) {
        if (p[i] != '\n') continue;
        if (p[i + 1] == '\n') return i + 2;
        if (p[i + 1] == '\r' && i + 2 < n && p[i + 2] == '\n') return i + 3;
    }
    return 0;
}

static bool http_igual(const char *a, size_t an, const char *b) {
    size_t bn = strlen(b);
    if (an != bn) return false;
    for (size_t i = 0; i < an; i++)
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) return false;
    return true;
}

// ¿La lista separada por comas tiene la palabra? (connection: keep-alive, close)
static bool http_tiene(const char *v, size_t n, const char *palabra) {
    size_t i = 0;
    while (i < n) {
        while (i < n && (v[i] == ' ' || v[i] == '\t' || v[i] == ',')) i++;
        size_t a = i;
        while (i < n && v[i] != ',') i++;
        size_t b = i;
        while (b > a && (v[b - 1] == ' ' || v[b - 1] == '\t')) b--;
        if (http_igual(v + a, b - a, palabra)) return true;
    }
    return false;
}

typedef struct {
    char *k, *v;
    size_t kn, vn;
} Cab;

// Las cabeceras de [p, p + n): una por línea, "nombre: valor". Los nombres quedan en
// minúsculas (se cambian en el lugar). Devuelve cuántas, -1 si hay una mal formada o
// -2 si son demasiadas.
static int http_cabeceras(char *p, size_t n, Cab *cs) {
    int k = 0;
    size_t i = 0;
    while (i < n) {
        size_t a = i;
        while (i < n && p[i] != '\n') i++;
        size_t b = i;
        if (i < n) i++;
        if (b > a && p[b - 1] == '\r') b--;
        if (b == a) continue;  // la línea vacía del final
        if (p[a] == ' ' || p[a] == '\t') return -1;  // continuación de una línea anterior: obsoleta
        size_t c = a;
        while (c < b && p[c] != ':') c++;
        if (c == b || c == a) return -1;
        for (size_t j = a; j < c; j++) {
            if (p[j] == ' ' || p[j] == '\t') return -1;
            p[j] = (char)tolower((unsigned char)p[j]);
        }
        size_t va = c + 1, vb = b;
        while (va < vb && (p[va] == ' ' || p[va] == '\t')) va++;
        while (vb > va && (p[vb - 1] == ' ' || p[vb - 1] == '\t')) vb--;
        if (k == HTTP_MAX_CABECERAS) return -2;
        cs[k++] = (Cab){p + a, p + va, c - a, vb - va};
    }
    return k;
}

static const Cab *http_buscar(const Cab *cs, int n, const char *nombre) {
    for (int i = 0; i < n; i++)
        if (http_igual(cs[i].k, cs[i].kn, nombre)) return &cs[i];
    return NULL;
}

// Ordena por nombre (estable) y une las repetidas: con ", " (como dice el RFC), salvo
// set-cookie, que se une con "\n". Devuelve cuántas quedan; los valores unidos van en
// los Buf de us (hay que liberarlos).
typedef struct {
    const char *k;
    size_t kn;
    Buf v;
} CabUnida;

static int http_unir(Cab *cs, int n, CabUnida *us) {
    for (int i = 1; i < n; i++) {
        Cab t = cs[i];
        int j = i;
        while (j > 0 && duna_str_cmp(cs[j - 1].k, (int64_t)cs[j - 1].kn, t.k, (int64_t)t.kn) > 0) {
            cs[j] = cs[j - 1];
            j--;
        }
        cs[j] = t;
    }
    int m = 0;
    for (int i = 0; i < n; i++) {
        if (m > 0 && us[m - 1].kn == cs[i].kn && !memcmp(us[m - 1].k, cs[i].k, cs[i].kn)) {
            bool cookie = http_igual(cs[i].k, cs[i].kn, "set-cookie");
            buf_add(&us[m - 1].v, cookie ? "\n" : ", ", cookie ? 1 : 2);
        } else {
            us[m] = (CabUnida){cs[i].k, cs[i].kn, {0}};
            m++;
        }
        buf_add(&us[m - 1].v, cs[i].v, cs[i].vn);
    }
    return m;
}

// Un cuerpo "chunked" en [p, p + n). Devuelve 1 si está completo (y, si out no es
// NULL, lo deja ahí; *usados es cuánto ocupó), 0 si falta, -1 si está mal formado.
static int http_trozos(const char *p, size_t n, Buf *out, size_t *usados) {
    size_t i = 0;
    for (;;) {
        size_t a = i;
        while (i < n && p[i] != '\n') i++;
        if (i == n) return 0;
        uint64_t t = 0;
        size_t d = a;
        while (d < i && isxdigit((unsigned char)p[d])) {
            int c = tolower((unsigned char)p[d]);
            t = t * 16 + (uint64_t)(c <= '9' ? c - '0' : c - 'a' + 10);
            if (t > HTTP_MAX_CUERPO) return -1;
            d++;
        }
        if (d == a) return -1;
        i++;
        if (t == 0) {  // el último: puede tener cabeceras finales, hasta una línea vacía
            for (;;) {
                size_t b = i;
                while (i < n && p[i] != '\n') i++;
                if (i == n) return 0;
                bool vacia = i == b || (i == b + 1 && p[b] == '\r');
                i++;
                if (vacia) {
                    *usados = i;
                    return 1;
                }
            }
        }
        if (n - i < t + 1) return 0;
        if (out) buf_add(out, p + i, (size_t)t);
        i += (size_t)t;
        if (p[i] == '\r') {
            if (n - i < 2) return 0;
            i++;
        }
        if (p[i] != '\n') return -1;
        i++;
    }
}

// Deja la cabecera o el valor sin saltos de línea: lo que escribe el programa no puede
// agregar cabeceras ni cortar la respuesta.
static void http_agregar_limpio(Buf *b, const char *p, size_t n) {
    for (size_t i = 0; i < n; i++) {
        char c = p[i] == '\r' || p[i] == '\n' ? ' ' : p[i];
        buf_add(b, &c, 1);
    }
}

static void http_agregar(Buf *b, const char *s) { buf_add(b, s, strlen(s)); }

static bool http_bloquearia(void) {
#ifdef _WIN32
    return WSAGetLastError() == WSAEWOULDBLOCK;
#else
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
#endif
}

static void http_modo(sock_t fd, bool bloqueo) {
#ifdef _WIN32
    u_long no = bloqueo ? 0 : 1;
    ioctlsocket(fd, FIONBIO, &no);
#else
    int f = fcntl(fd, F_GETFL);
    fcntl(fd, F_SETFL, bloqueo ? f & ~O_NONBLOCK : f | O_NONBLOCK);
#endif
}

static int http_poll(pollfd_t *f, int n, int ms) {
#ifdef _WIN32
    return WSAPoll(f, (ULONG)n, ms);
#else
    return poll(f, (nfds_t)n, ms);
#endif
}

// ---------------------------------------------------------------- servidor

static sock_t http_puertos[HTTP_PUERTOS];
static int nhttp_puertos;
static struct {
    sock_t fd;
    Buf in, out;
    size_t enviado;      // lo de out que ya salió
    int64_t pendiente;   // la petición que espera respond, o 0
    bool cabeza;         // la pendiente es HEAD: la respuesta va sin cuerpo
    bool cerrar;         // cerrar después de responder (connection: close, o un error)
    bool fin;            // el otro lado cerró su mitad: no se lee más
    bool continuar;      // ya se mandó 100 Continue para la petición en curso
    bool muerta;         // se quita entre oleadas
} hc[HTTP_CONEXIONES];
static int nhc;
static int64_t http_proximo = 1;

// Abre un puerto TCP (en esta máquina o en todas las interfaces), sin bloqueo. Si
// no puede, el proceso falla. Lo usan HTTP y la red binaria.
static sock_t abrir_puerto(int64_t port, int64_t line, bool publico) {
    char m[160];
#ifdef _WIN32
    net_init();
#endif
    sock_t fd = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;
#ifdef _WIN32
    setsockopt(fd, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char *)&one, sizeof one);
#else
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
#endif
    struct sockaddr_in a = {0};
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)port);
    a.sin_addr.s_addr = htonl(publico ? INADDR_ANY : INADDR_LOOPBACK);
    if (fd == BAD_SOCK || port <= 0 || port > 65535 || bind(fd, (struct sockaddr *)&a, sizeof a) != 0 || listen(fd, 64) != 0) {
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
    http_modo(fd, false);
#if !defined(_WIN32) && !defined(MSG_NOSIGNAL) && !defined(SO_NOSIGPIPE)
    signal(SIGPIPE, SIG_IGN);
#endif
    return fd;
}

static void http_escuchar(int64_t port, int64_t line, bool publico) {
    char m[160];
    if (nhttp_puertos == HTTP_PUERTOS) {
        snprintf(m, sizeof m, M("línea %lld: no pude escuchar en el puerto %lld: %s"), (long long)line, (long long)port,
                 M("hay demasiados puertos HTTP abiertos"));
        failure(m);
    }
    http_puertos[nhttp_puertos++] = abrir_puerto(port, line, publico);
}

void duna_http_escuchar(int64_t port, int64_t line) { http_escuchar(port, line, false); }
void duna_http_escuchar_publico(int64_t port, int64_t line) { http_escuchar(port, line, true); }

static void http_aceptar(sock_t ls) {
    for (;;) {
        sock_t fd = accept(ls, NULL, NULL);
        if (fd == BAD_SOCK) return;
        if (nhc == HTTP_CONEXIONES) {
            static const char lleno[] = "HTTP/1.1 503 Service Unavailable\r\ncontent-length: 0\r\nconnection: close\r\n\r\n";
            (void)send(fd, lleno, sizeof lleno - 1, DUNA_NOSIGNAL);
            sock_close(fd);
            continue;
        }
#if !defined(MSG_NOSIGNAL) && defined(SO_NOSIGPIPE)
        int nosig = 1;
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &nosig, sizeof nosig);
#endif
        http_modo(fd, false);
        memset(&hc[nhc], 0, sizeof hc[nhc]);
        hc[nhc].fd = fd;
        nhc++;
    }
}

// Manda lo que se pueda de out; lo demás espera a que el socket acepte más.
static void http_vaciar(int i) {
    while (hc[i].enviado < hc[i].out.len) {
        size_t falta = hc[i].out.len - hc[i].enviado;
        int r = (int)send(hc[i].fd, hc[i].out.p + hc[i].enviado, falta > (1 << 30) ? (1 << 30) : (int)falta, DUNA_NOSIGNAL);
        if (r > 0) {
            hc[i].enviado += (size_t)r;
            continue;
        }
        if (r < 0 && http_bloquearia()) return;
        hc[i].muerta = true;  // el otro lado se fue
        return;
    }
    hc[i].out.len = 0;
    hc[i].enviado = 0;
    if (!hc[i].pendiente && (hc[i].cerrar || hc[i].fin)) hc[i].muerta = true;
}

// Una respuesta armada por el runtime (un error del pedido), y se cierra.
static void http_error(int i, int64_t estado) {
    char t[200];
    const char *texto = http_texto_estado(estado);
    int n = snprintf(t, sizeof t, "HTTP/1.1 %lld %s\r\ncontent-type: text/plain; charset=utf-8\r\ncontent-length: %zu\r\nconnection: close\r\n\r\n%s",
                     (long long)estado, texto, strlen(texto), texto);
    buf_add(&hc[i].out, t, (size_t)n);
    hc[i].cerrar = true;
    hc[i].in.len = 0;
    http_vaciar(i);
}

// La ruta sin los %xx (los mal formados quedan como están).
static size_t http_decodificar(const char *p, size_t n, char *o) {
    size_t k = 0;
    for (size_t i = 0; i < n; i++) {
        if (p[i] == '%' && i + 2 < n && isxdigit((unsigned char)p[i + 1]) && isxdigit((unsigned char)p[i + 2])) {
            char h[3] = {p[i + 1], p[i + 2], 0};
            o[k++] = (char)strtol(h, NULL, 16);
            i += 2;
        } else
            o[k++] = p[i];
    }
    return k;
}

// Publica una petición: el valor de Request (con punteros) y, para each, un
// registro con posiciones relativas.
static void http_publicar(int64_t id, const char *met, size_t mn, const char *ruta, size_t rn, const char *q, size_t qn,
                          const CabUnida *us, int nu, const char *cuerpo, size_t cn) {
    size_t total = sizeof(HttpPeticion) + (size_t)nu * sizeof(HttpPar) + mn + rn + qn + cn;
    for (int i = 0; i < nu; i++) total += us[i].kn + us[i].v.len;
    char *rec = malloc(total);
    if (!rec) fatal(M("sin memoria"));
    size_t pos = sizeof(HttpPeticion) + (size_t)nu * sizeof(HttpPar);
#define HTTP_TEXTO(dst, src, n)                       \
    do {                                              \
        if (n) memcpy(rec + pos, src, n);             \
        (dst).p = (const char *)(uintptr_t)pos;       \
        (dst).len = (int64_t)(n);                     \
        pos += (n);                                   \
    } while (0)
    HttpPeticion h;
    h.id = id;
    HTTP_TEXTO(h.method, met, mn);
    HTTP_TEXTO(h.path, ruta, rn);
    HTTP_TEXTO(h.query, q, qn);
    h.headers.p = (void *)(uintptr_t)sizeof(HttpPeticion);
    h.headers.len = nu;
    HttpPar *ps = (HttpPar *)(rec + sizeof(HttpPeticion));
    for (int i = 0; i < nu; i++) {
        HttpPar par;
        HTTP_TEXTO(par.k, us[i].k, us[i].kn);
        HTTP_TEXTO(par.v, us[i].v.p, us[i].v.len);
        memcpy(&ps[i], &par, sizeof par);
    }
    HTTP_TEXTO(h.body, cuerpo, cn);
#undef HTTP_TEXTO
    memcpy(rec, &h, sizeof h);
    // El valor que ven los procesos que leen Request: una copia con punteros de verdad.
    char *c = (char *)keep_text(SYS_PETICION, rec, total);
    HttpPeticion *a = (HttpPeticion *)c;
    a->method.p = c + (uintptr_t)a->method.p;
    a->path.p = c + (uintptr_t)a->path.p;
    a->query.p = c + (uintptr_t)a->query.p;
    a->body.p = c + (uintptr_t)a->body.p;
    a->headers.p = c + (uintptr_t)a->headers.p;
    HttpPar *as = a->headers.p;
    for (int i = 0; i < nu; i++) {
        as[i].k.p = c + (uintptr_t)as[i].k.p;
        as[i].v.p = c + (uintptr_t)as[i].v.p;
    }
    memcpy(duna_sys_ptr[SYS_PETICION], a, sizeof *a);
    int64_t slot = duna_sys_slot[SYS_PETICION];
    duna_changed(slot);
    duna_publish(slot, rec, (int64_t)total);
    free(rec);
    char detalle[120];
    int dn = snprintf(detalle, sizeof detalle, "%.*s %.*s", (int)(mn > 16 ? 16 : mn), met, (int)(rn > 80 ? 80 : rn), ruta);
    wave_from(SYS_PETICION, detalle, dn < 0 ? 0 : dn);
}

// Si en la entrada hay una petición completa, la publica (y queda pendiente).
static void http_procesar(int i) {
    if (hc[i].pendiente || hc[i].cerrar || hc[i].muerta || !hc[i].in.len) return;
    char *p = hc[i].in.p;
    size_t n = hc[i].in.len;
    size_t ini = 0;
    while (ini < n && (p[ini] == '\r' || p[ini] == '\n')) ini++;  // líneas vacías antes del pedido
    size_t fc = http_fin_cabecera(p + ini, n - ini);
    if (!fc) {
        if (n > HTTP_MAX_CABECERA) http_error(i, 431);
        return;
    }
    if (fc > HTTP_MAX_CABECERA) { http_error(i, 431); return; }
    // La línea de pedido: MÉTODO ruta HTTP/1.x
    char *l = p + ini, *fin_l = memchr(l, '\n', fc);
    size_t ln = (size_t)(fin_l - l);
    if (ln && l[ln - 1] == '\r') ln--;
    char *sp1 = memchr(l, ' ', ln), *sp2 = sp1 ? memchr(sp1 + 1, ' ', ln - (size_t)(sp1 + 1 - l)) : NULL;
    if (!sp1 || !sp2 || sp1 == l || sp2 == sp1 + 1) { http_error(i, 400); return; }
    const char *ver = sp2 + 1;
    size_t vn = ln - (size_t)(ver - l);
    if (vn != 8 || memcmp(ver, "HTTP/1.", 7) != 0) { http_error(i, 400); return; }
    bool v10 = ver[7] == '0';
    // Las cabeceras: en una copia, porque http_cabeceras las cambia y la entrada
    // puede no estar completa todavía.
    size_t hn = fc - (size_t)(fin_l + 1 - l);
    char *hs = malloc(hn ? hn : 1);
    if (!hs) fatal(M("sin memoria"));
    memcpy(hs, fin_l + 1, hn);
    Cab cs[HTTP_MAX_CABECERAS];
    int nc = http_cabeceras(hs, hn, cs);
    if (nc < 0) {
        free(hs);
        { http_error(i, nc == -1 ? 400 : 431); return; }
    }
    size_t cuerpo0 = ini + fc, cuerpo_n = 0, usados = 0;
    Buf trozos = {0};
    const Cab *te = http_buscar(cs, nc, "transfer-encoding"), *cl = http_buscar(cs, nc, "content-length");
    int listo = 1;
    if (te) {
        if (!http_tiene(te->v, te->vn, "chunked")) {
            free(hs);
            { http_error(i, 501); return; }
        }
        listo = http_trozos(p + cuerpo0, n - cuerpo0, NULL, &usados);
        if (listo < 0) {
            free(hs);
            { http_error(i, 400); return; }
        }
        if (listo) http_trozos(p + cuerpo0, n - cuerpo0, &trozos, &usados);
        else if (n - cuerpo0 > HTTP_MAX_CUERPO + HTTP_MAX_CABECERA) {
            free(hs);
            { http_error(i, 413); return; }
        }
    } else if (cl) {
        uint64_t v = 0;
        for (size_t k = 0; k < cl->vn; k++) {
            if (!isdigit((unsigned char)cl->v[k]) || v > HTTP_MAX_CUERPO) {
                free(hs);
                { http_error(i, isdigit((unsigned char)cl->v[k]) ? 413 : 400); return; }
            }
            v = v * 10 + (uint64_t)(cl->v[k] - '0');
        }
        if (v > HTTP_MAX_CUERPO) {
            free(hs);
            { http_error(i, 413); return; }
        }
        cuerpo_n = usados = (size_t)v;
        listo = n - cuerpo0 >= cuerpo_n;
    }
    if (!listo) {
        const Cab *ex = http_buscar(cs, nc, "expect");
        if (ex && http_igual(ex->v, ex->vn, "100-continue") && !hc[i].continuar && !v10) {
            http_agregar(&hc[i].out, "HTTP/1.1 100 Continue\r\n\r\n");
            hc[i].continuar = true;
            http_vaciar(i);
        }
        free(hs);
        return;
    }
    const Cab *co = http_buscar(cs, nc, "connection");
    bool cerrar = v10 ? !(co && http_tiene(co->v, co->vn, "keep-alive")) : (co && http_tiene(co->v, co->vn, "close"));
    CabUnida us[HTTP_MAX_CABECERAS];
    int nu = http_unir(cs, nc, us);
    // La ruta (decodificada) y la consulta (cruda, lo que va después de '?').
    const char *obj = sp1 + 1;
    size_t on = (size_t)(sp2 - obj);
    const char *qm = memchr(obj, '?', on);
    size_t rn = qm ? (size_t)(qm - obj) : on;
    size_t qn = qm ? on - rn - 1 : 0;
    char *ruta = malloc(rn ? rn : 1);
    if (!ruta) fatal(M("sin memoria"));
    rn = http_decodificar(obj, rn, ruta);
    int64_t id = http_proximo++;
    hc[i].pendiente = id;
    hc[i].cabeza = sp1 - l == 4 && !memcmp(l, "HEAD", 4);
    hc[i].cerrar = cerrar;
    hc[i].continuar = false;
    // Se saca de la entrada antes de publicar: la oleada puede responder y la
    // conexión seguir con la próxima petición.
    const char *cuerpo = te ? trozos.p : p + cuerpo0;
    size_t cn = te ? trozos.len : cuerpo_n;
    char *copia = malloc(cn ? cn : 1);
    if (!copia) fatal(M("sin memoria"));
    if (cn) memcpy(copia, cuerpo, cn);
    char metodo[32];
    size_t mn = (size_t)(sp1 - l) < sizeof metodo ? (size_t)(sp1 - l) : sizeof metodo;
    memcpy(metodo, l, mn);
    char *consulta = malloc(qn ? qn : 1);
    if (!consulta) fatal(M("sin memoria"));
    if (qn) memcpy(consulta, qm + 1, qn);
    size_t consumido = cuerpo0 + usados;
    memmove(p, p + consumido, n - consumido);
    hc[i].in.len = n - consumido;
    http_publicar(id, metodo, mn, ruta, rn, consulta, qn, us, nu, copia, cn);
    for (int k = 0; k < nu; k++) free(us[k].v.p);
    free(trozos.p);
    free(hs);
    free(ruta);
    free(copia);
    free(consulta);
}

static int http_buscar_fd(sock_t fd) {
    for (int i = 0; i < nhc; i++)
        if (hc[i].fd == fd) return i;
    return -1;
}

static void http_leer(int i) {
    char buf[16384];
    int r = (int)recv(hc[i].fd, buf, sizeof buf, 0);
    if (r < 0 && http_bloquearia()) return;
    if (r <= 0) {
        hc[i].fin = true;
        if (!hc[i].pendiente && hc[i].enviado >= hc[i].out.len) hc[i].muerta = true;
        return;
    }
    if (hc[i].cerrar) return;  // ya se decidió cerrar: lo que llegue se descarta
    buf_add(&hc[i].in, buf, (size_t)r);
    http_procesar(i);
}

// respond(id, estado, cabeceras, cuerpo). Si la petición ya no espera (se respondió o
// el cliente se fue), no hace nada.
void duna_http_responder(int64_t id, int64_t estado, const HttpPar *h, int64_t nh, const char *bp, int64_t bn) {
    int i = 0;
    while (i < nhc && hc[i].pendiente != id) i++;
    if (id <= 0 || i == nhc || hc[i].muerta) return;
    if (estado < 100 || estado > 999) estado = 500;
    char t[160];
    snprintf(t, sizeof t, "HTTP/1.1 %lld %s\r\n", (long long)estado, http_texto_estado(estado));
    Buf *o = &hc[i].out;
    http_agregar(o, t);
    bool tipo = false, fecha = false;
    for (int64_t k = 0; k < nh; k++) {
        const DunaStr *kk = &h[k].k;
        // El largo y la conexión los pone el runtime.
        if (http_igual(kk->p, (size_t)kk->len, "content-length") || http_igual(kk->p, (size_t)kk->len, "transfer-encoding") ||
            http_igual(kk->p, (size_t)kk->len, "connection") || !kk->len)
            continue;
        tipo = tipo || http_igual(kk->p, (size_t)kk->len, "content-type");
        fecha = fecha || http_igual(kk->p, (size_t)kk->len, "date");
        http_agregar_limpio(o, kk->p, (size_t)kk->len);
        http_agregar(o, ": ");
        http_agregar_limpio(o, h[k].v.p, (size_t)h[k].v.len);
        http_agregar(o, "\r\n");
    }
    bool sin_cuerpo = estado == 204 || estado == 304 || estado < 200;
    if (!tipo && !sin_cuerpo) http_agregar(o, "content-type: text/plain; charset=utf-8\r\n");
    if (!fecha) {
        time_t ahora = time(NULL);
        struct tm g;
#ifdef _WIN32
        gmtime_s(&g, &ahora);
#else
        gmtime_r(&ahora, &g);
#endif
        strftime(t, sizeof t, "date: %a, %d %b %Y %H:%M:%S GMT\r\n", &g);
        http_agregar(o, t);
    }
    if (!sin_cuerpo) {
        snprintf(t, sizeof t, "content-length: %lld\r\n", (long long)bn);
        http_agregar(o, t);
    }
    if (hc[i].cerrar || hc[i].fin) http_agregar(o, "connection: close\r\n");
    http_agregar(o, "\r\n");
    if (!sin_cuerpo && !hc[i].cabeza) buf_add(o, bp, (size_t)bn);
    hc[i].pendiente = 0;
    http_vaciar(i);
}

// Entre oleadas: quita las conexiones terminadas y atiende las peticiones que
// esperaban en la entrada (varias seguidas en la misma conexión).
static void http_pendientes(void) {
    for (int i = nhc - 1; i >= 0; i--)
        if (hc[i].muerta) {
            sock_close(hc[i].fd);
            free(hc[i].in.p);
            free(hc[i].out.p);
            hc[i] = hc[--nhc];
        }
    for (int i = 0; i < nhc; i++) http_procesar(i);
}

// Los sockets que el bucle principal espera: los puertos y las conexiones que tienen
// algo para leer o para mandar.
static int http_preparar(pollfd_t *fds) {
    int n = 0;
    for (int i = 0; i < nhttp_puertos; i++) fds[n++] = (pollfd_t){http_puertos[i], POLLIN, 0};
    for (int i = 0; i < nhc; i++) {
        short ev = 0;
        if (!hc[i].fin && !hc[i].muerta) ev |= POLLIN;
        if (hc[i].enviado < hc[i].out.len && !hc[i].muerta) ev |= POLLOUT;
        if (ev) fds[n++] = (pollfd_t){hc[i].fd, ev, 0};
    }
    return n;
}

static void http_atender(pollfd_t *fds, int n) {
    for (int k = 0; k < n; k++) {
        if (!fds[k].revents) continue;
        if (k < nhttp_puertos) {
            http_aceptar(fds[k].fd);
            continue;
        }
        int i = http_buscar_fd(fds[k].fd);
        if (i < 0 || hc[i].muerta) continue;
        if (fds[k].revents & POLLOUT) http_vaciar(i);
        if (!hc[i].muerta && (fds[k].revents & (POLLIN | POLLHUP | POLLERR))) http_leer(i);
    }
}

// ---------------------------------------------------------------- cliente

typedef struct {
    bool tls;
    char host[256];
    int port;
    char *ruta;  // con la consulta; malloc
} HttpUrl;

static bool http_url(const char *u, size_t n, HttpUrl *o, char *m, size_t mn) {
    o->ruta = NULL;
    size_t i;
    if (n >= 7 && http_igual(u, 7, "http://")) {
        o->tls = false;
        o->port = 80;
        i = 7;
    } else if (n >= 8 && http_igual(u, 8, "https://")) {
        o->tls = true;
        o->port = 443;
        i = 8;
    } else {
        snprintf(m, mn, M("la URL '%.*s' no empieza con http:// ni https://"), (int)(n > 200 ? 200 : n), u);
        return false;
    }
    size_t a = i;
    while (i < n && u[i] != '/' && u[i] != '?' && u[i] != '#') i++;
    const char *h = u + a;
    size_t hn = i - a;
    if (memchr(h, '@', hn)) {
        snprintf(m, mn, "%s", M("la URL no puede llevar usuario ni contraseña"));
        return false;
    }
    const char *dp = NULL;
    if (hn && h[0] == '[') {  // [::1]:8080
        const char *c = memchr(h, ']', hn);
        if (!c) goto mala;
        if (c + 1 < h + hn) {
            if (c[1] != ':') goto mala;
            dp = c + 1;
        }
        hn = dp ? (size_t)(dp - h) : hn;
        if (hn - 2 >= sizeof o->host) goto mala;
        memcpy(o->host, h + 1, hn - 2);
        o->host[hn - 2] = 0;
    } else {
        dp = memchr(h, ':', hn);
        size_t nn = dp ? (size_t)(dp - h) : hn;
        if (nn == 0 || nn >= sizeof o->host) goto mala;
        memcpy(o->host, h, nn);
        o->host[nn] = 0;
    }
    if (dp) {
        const char *pe = u + i;
        long port = 0;
        for (const char *c = dp + 1; c < pe; c++) {
            if (!isdigit((unsigned char)*c) || port > 65535) goto mala;
            port = port * 10 + (*c - '0');
        }
        if (port <= 0 || port > 65535) goto mala;
        o->port = (int)port;
    }
    size_t f = i;
    while (f < n && u[f] != '#') f++;
    size_t rn = f - i;
    o->ruta = malloc(rn + 2);
    if (!o->ruta) fatal(M("sin memoria"));
    size_t k = 0;
    if (rn == 0 || u[i] != '/') o->ruta[k++] = '/';
    memcpy(o->ruta + k, u + i, rn);
    o->ruta[k + rn] = 0;
    for (char *c = o->ruta; *c; c++)
        if (*c == ' ') *c = '+';  // un espacio cortaría la línea de pedido
    return true;
mala:
    snprintf(m, mn, M("la URL '%.*s' está mal formada"), (int)(n > 200 ? 200 : n), u);
    return false;
}

static double http_plazo(void) {
    const char *e = getenv("DUNA_HTTP_TIMEOUT");
    double s = e ? atof(e) : 0;
    return s > 0 ? s : 30.0;
}

static int http_resta(double limite) {
    double d = (limite - now()) * 1000.0;
    return d <= 0 ? 0 : d > 1e9 ? 1000000000 : (int)ceil(d);
}

// Una conexión del cliente: TCP o TLS, sin bloqueo, con un plazo.
typedef struct {
    sock_t fd;
    void *ssl;
    double limite;
} HttpCon;

static pthread_mutex_t http_tls_mu = PTHREAD_MUTEX_INITIALIZER;

static bool http_conectar(HttpCon *c, const HttpUrl *u, char *m, size_t mn) {
#ifdef _WIN32
    net_init();
#endif
    c->fd = BAD_SOCK;
    c->ssl = NULL;
    char serv[16];
    snprintf(serv, sizeof serv, "%d", u->port);
    struct addrinfo hints = {0}, *res = NULL;
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    int g = getaddrinfo(u->host, serv, &hints, &res);
    if (g != 0) {
        snprintf(m, mn, M("no encontré '%s': %s"), u->host, gai_strerror(g));
        return false;
    }
    int err = ECONNREFUSED;
    bool vencido = false;
    for (struct addrinfo *a = res; a && c->fd == BAD_SOCK; a = a->ai_next) {
        sock_t fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (fd == BAD_SOCK) continue;
        http_modo(fd, false);
        int r = connect(fd, a->ai_addr, (int)a->ai_addrlen);
        if (r != 0) {
#ifdef _WIN32
            bool espera = WSAGetLastError() == WSAEWOULDBLOCK;
#else
            bool espera = errno == EINPROGRESS;
            err = errno;
#endif
            if (espera) {
                pollfd_t f = {fd, POLLOUT, 0};
                int pr = http_poll(&f, 1, http_resta(c->limite));
                int e = 0;
                socklen_t el = sizeof e;
                if (pr <= 0) {
                    vencido = pr == 0;
                    e = ETIMEDOUT;
                } else if (getsockopt(fd, SOL_SOCKET, SO_ERROR, (char *)&e, &el) != 0)
                    e = errno;
                if (e == 0) r = 0;
                else err = e;
            }
        }
        if (r == 0) c->fd = fd;
        else sock_close(fd);
    }
    freeaddrinfo(res);
    if (c->fd == BAD_SOCK) {
        snprintf(m, mn, M("no pude conectarme a %s:%lld: %s"), u->host, (long long)u->port,
                 vencido ? M("se acabó el plazo") : strerror(err));
        return false;
    }
#if !defined(MSG_NOSIGNAL) && defined(SO_NOSIGPIPE)
    int nosig = 1;
    setsockopt(c->fd, SOL_SOCKET, SO_NOSIGPIPE, &nosig, sizeof nosig);
#endif
#if !defined(_WIN32) && !defined(MSG_NOSIGNAL) && !defined(SO_NOSIGPIPE)
    signal(SIGPIPE, SIG_IGN);
#endif
    if (u->tls) {
        // El saludo es con bloqueo: con un plazo en el socket para que no espere siempre.
        http_modo(c->fd, true);
#ifdef _WIN32
        DWORD ms = (DWORD)http_resta(c->limite);
        setsockopt(c->fd, SOL_SOCKET, SO_RCVTIMEO, (const char *)&ms, sizeof ms);
        setsockopt(c->fd, SOL_SOCKET, SO_SNDTIMEO, (const char *)&ms, sizeof ms);
#else
        int ms = http_resta(c->limite);
        struct timeval tv = {ms / 1000, (ms % 1000) * 1000};
        setsockopt(c->fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        setsockopt(c->fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
#endif
        pthread_mutex_lock(&http_tls_mu);  // cargar OpenSSL una sola vez, aunque sea desde otro hilo
        bool ok = tls_cargar(m, mn);
        pthread_mutex_unlock(&http_tls_mu);
        if (ok) c->ssl = tls_saludar(c->fd, u->host, m, mn);  // lo deja sin bloqueo
        if (!c->ssl) {
            sock_close(c->fd);
            c->fd = BAD_SOCK;
            return false;
        }
    }
    return true;
}

static void http_cerrar_con(HttpCon *c) {
    if (c->ssl) tls_cerrar(c->ssl);
    if (c->fd != BAD_SOCK) sock_close(c->fd);
    c->ssl = NULL;
    c->fd = BAD_SOCK;
}

static bool http_mandar(HttpCon *c, const char *p, size_t n) {
    if (c->ssl) {
        tls_escribir(c->ssl, c->fd, p, (int64_t)n);
        return true;  // si se cortó, la lectura lo nota
    }
    while (n > 0) {
        int r = (int)send(c->fd, p, n > (1 << 30) ? (1 << 30) : (int)n, DUNA_NOSIGNAL);
        if (r > 0) {
            p += r;
            n -= (size_t)r;
            continue;
        }
        if (r < 0 && http_bloquearia()) {
            pollfd_t f = {c->fd, POLLOUT, 0};
            if (http_poll(&f, 1, http_resta(c->limite)) <= 0) return false;
            continue;
        }
        return false;
    }
    return true;
}

// Lee lo que haya: > 0 bytes, 0 si la conexión terminó, -1 si falló o venció el plazo.
static int http_recibir(HttpCon *c, char *buf, int n) {
    for (;;) {
        int r = c->ssl ? tls_leer(c->ssl, buf, n) : (int)recv(c->fd, buf, n, 0);
        if (r > 0) return r;
        if (c->ssl ? r == 0 : (r == 0 || !http_bloquearia())) return r == 0 ? 0 : -1;
        pollfd_t f = {c->fd, POLLIN, 0};
        int pr = http_poll(&f, 1, http_resta(c->limite));
        if (pr <= 0) return -1;
    }
}

// Arma un [string: string] en la memoria temporal.
static DunaSlice http_dicc(const CabUnida *us, int nu) {
    HttpPar *ps = (HttpPar *)scratch_bytes((int64_t)(nu ? nu : 1) * (int64_t)sizeof(HttpPar));
    for (int i = 0; i < nu; i++) {
        char *k = scratch_bytes((int64_t)us[i].kn), *v = scratch_bytes((int64_t)us[i].v.len);
        memcpy(k, us[i].k, us[i].kn);
        if (us[i].v.len) memcpy(v, us[i].v.p, us[i].v.len);
        ps[i] = (HttpPar){{k, (int64_t)us[i].kn}, {v, (int64_t)us[i].v.len}};
    }
    return (DunaSlice){ps, nu};
}

// Quita los segmentos . y .. de una ruta (lo que va antes de '?'), como dice el RFC 3986.
static void http_sin_puntos(Buf *r) {
    size_t fin = 0;
    while (fin < r->len && r->p[fin] != '?' && r->p[fin] != '#') fin++;
    Buf o = {0};
    size_t i = 0;
    while (i < fin) {
        size_t a = i + 1;  // cada segmento empieza con '/'
        size_t e = a;
        while (e < fin && r->p[e] != '/') e++;
        size_t n = e - a;
        bool ultimo = e == fin;
        if (n == 1 && r->p[a] == '.') {
            if (ultimo) buf_add(&o, "/", 1);
        } else if (n == 2 && r->p[a] == '.' && r->p[a + 1] == '.') {
            while (o.len > 0 && o.p[o.len - 1] != '/') o.len--;
            if (o.len > 0) o.len--;
            if (ultimo) buf_add(&o, "/", 1);
        } else
            buf_add(&o, r->p + i, e - i);
        i = e;
    }
    if (!o.len) buf_add(&o, "/", 1);
    buf_add(&o, r->p + fin, r->len - fin);
    free(r->p);
    *r = o;
}

// La URL de una redirección: absoluta, desde la raíz o relativa a la ruta actual.
static char *http_destino(const HttpUrl *u, const char *loc, size_t ln) {
    Buf b = {0};
    if ((ln >= 7 && http_igual(loc, 7, "http://")) || (ln >= 8 && http_igual(loc, 8, "https://"))) {
        buf_add(&b, loc, ln);
    } else {
        char t[300];
        bool v6 = strchr(u->host, ':') != NULL;
        snprintf(t, sizeof t, "%s://%s%s%s:%d", u->tls ? "https" : "http", v6 ? "[" : "", u->host, v6 ? "]" : "", u->port);
        http_agregar(&b, t);
        if (ln >= 2 && loc[0] == '/' && loc[1] == '/') {  // //otro.host/ruta: el mismo esquema
            b.len = 0;
            http_agregar(&b, u->tls ? "https:" : "http:");
            buf_add(&b, loc, ln);
        } else {
            Buf r = {0};  // la ruta nueva, sin . ni ..
            if (!ln || loc[0] != '/') {
                const char *a = u->ruta, *q = strchr(a, '?');
                size_t an = q ? (size_t)(q - a) : strlen(a);
                while (an > 0 && a[an - 1] != '/') an--;
                buf_add(&r, a, an);
            }
            buf_add(&r, loc, ln);
            http_sin_puntos(&r);
            buf_add(&b, r.p, r.len);
            free(r.p);
        }
    }
    buf_add(&b, "", 1);
    return b.p;
}

static void *http_cliente(const char *met, size_t mn, const char *up, size_t un, const HttpPar *h, int64_t nh, const char *tipo,
                          size_t tn, const char *bp, size_t bn, int64_t line, HttpRespuesta *o) {
    char m[600];
    memset(o, 0, sizeof *o);
    char metodo[32];
    if (mn == 0 || mn >= sizeof metodo) {
        snprintf(m, sizeof m, M("método HTTP inválido: '%.*s'"), (int)(mn > 40 ? 40 : mn), met);
        return net_error(line, m);
    }
    for (size_t i = 0; i < mn; i++) {
        if (!isalpha((unsigned char)met[i]) && met[i] != '-') {
            snprintf(m, sizeof m, M("método HTTP inválido: '%.*s'"), (int)mn, met);
            return net_error(line, m);
        }
        metodo[i] = (char)toupper((unsigned char)met[i]);
    }
    metodo[mn] = 0;
    char *url = malloc(un + 1);
    if (!url) fatal(M("sin memoria"));
    memcpy(url, up, un);
    url[un] = 0;
    double limite = now() + http_plazo();
    void *error = NULL;
    for (int saltos = 0;; saltos++) {
        HttpUrl u;
        if (!http_url(url, strlen(url), &u, m, sizeof m)) {
            error = net_error(line, m);
            break;
        }
        HttpCon c = {BAD_SOCK, NULL, limite};
        if (!http_conectar(&c, &u, m, sizeof m)) {
            free(u.ruta);
            error = net_error(line, m);
            break;
        }
        // El pedido.
        Buf q = {0};
        char t[400];
        bool v6 = strchr(u.host, ':') != NULL;
        snprintf(t, sizeof t, "%s %s HTTP/1.1\r\n", metodo, u.ruta);
        http_agregar(&q, t);
        bool host = false, agente = false, acepta = false, ctipo = false;
        for (int64_t k = 0; k < nh; k++) {
            const DunaStr *kk = &h[k].k;
            if (!kk->len || http_igual(kk->p, (size_t)kk->len, "content-length") ||
                http_igual(kk->p, (size_t)kk->len, "transfer-encoding") || http_igual(kk->p, (size_t)kk->len, "connection"))
                continue;
            host = host || http_igual(kk->p, (size_t)kk->len, "host");
            agente = agente || http_igual(kk->p, (size_t)kk->len, "user-agent");
            acepta = acepta || http_igual(kk->p, (size_t)kk->len, "accept");
            ctipo = ctipo || http_igual(kk->p, (size_t)kk->len, "content-type");
            http_agregar_limpio(&q, kk->p, (size_t)kk->len);
            http_agregar(&q, ": ");
            http_agregar_limpio(&q, h[k].v.p, (size_t)h[k].v.len);
            http_agregar(&q, "\r\n");
        }
        if (!host) {
            bool def = u.port == (u.tls ? 443 : 80);
            snprintf(t, sizeof t, def ? "host: %s%s%s\r\n" : "host: %s%s%s:%d\r\n", v6 ? "[" : "", u.host, v6 ? "]" : "", u.port);
            http_agregar(&q, t);
        }
        if (!agente) http_agregar(&q, "user-agent: duna\r\n");
        if (!acepta) http_agregar(&q, "accept: */*\r\n");
        if (tipo && !ctipo) {
            http_agregar(&q, "content-type: ");
            http_agregar_limpio(&q, tipo, tn);
            http_agregar(&q, "\r\n");
        }
        bool con_cuerpo = bn > 0 || !strcmp(metodo, "POST") || !strcmp(metodo, "PUT") || !strcmp(metodo, "PATCH");
        if (con_cuerpo) {
            snprintf(t, sizeof t, "content-length: %zu\r\n", bn);
            http_agregar(&q, t);
        }
        http_agregar(&q, "connection: close\r\n\r\n");
        if (con_cuerpo) buf_add(&q, bp, bn);
        bool ok = http_mandar(&c, q.p, q.len);
        free(q.p);
        // La respuesta: cabecera, y el cuerpo según content-length, chunked o el cierre.
        Buf r = {0};
        char buf[16384];
        size_t fc = 0;
        int64_t estado = 0;
        Cab cs[HTTP_MAX_CABECERAS];
        int nc = 0;
        bool fin = false;
        const char *motivo = NULL;
        while (ok) {
            if (!fc) {
                fc = http_fin_cabecera(r.p ? r.p : "", r.len);
                if (fc) {
                    // HTTP/1.x 200 Algo
                    if (fc < 12 || memcmp(r.p, "HTTP/1.", 7) != 0 || r.p[8] != ' ' || !isdigit((unsigned char)r.p[9]) ||
                        !isdigit((unsigned char)r.p[10]) || !isdigit((unsigned char)r.p[11])) {
                        motivo = M("la respuesta no es HTTP");
                        break;
                    }
                    estado = (r.p[9] - '0') * 100 + (r.p[10] - '0') * 10 + (r.p[11] - '0');
                    if (estado >= 100 && estado < 200) {  // 100 Continue y compañía: se descartan
                        memmove(r.p, r.p + fc, r.len - fc);
                        r.len -= fc;
                        fc = 0;
                        continue;
                    }
                    char *ln = memchr(r.p, '\n', fc);
                    nc = http_cabeceras(ln + 1, fc - (size_t)(ln + 1 - r.p), cs);
                    if (nc < 0) {
                        motivo = M("la respuesta tiene cabeceras mal formadas");
                        break;
                    }
                } else if (r.len > HTTP_MAX_CABECERA) {
                    motivo = M("la cabecera de la respuesta es demasiado larga");
                    break;
                }
            }
            if (fc) {
                bool vacio = !strcmp(metodo, "HEAD") || estado == 204 || estado == 304;
                const Cab *te = http_buscar(cs, nc, "transfer-encoding"), *cl = http_buscar(cs, nc, "content-length");
                if (vacio) {
                    r.len = fc;
                    break;
                }
                if (te && http_tiene(te->v, te->vn, "chunked")) {
                    size_t usados;
                    int t2 = http_trozos(r.p + fc, r.len - fc, NULL, &usados);
                    if (t2 < 0) {
                        motivo = M("el cuerpo de la respuesta está mal formado");
                        break;
                    }
                    if (t2) {
                        Buf d = {0};
                        http_trozos(r.p + fc, r.len - fc, &d, &usados);
                        r.len = fc;
                        if (d.len) buf_add(&r, d.p, d.len);
                        free(d.p);
                        break;
                    }
                } else if (cl) {
                    uint64_t v = 0;
                    for (size_t k = 0; k < cl->vn && v < ((uint64_t)1 << 50); k++) v = v * 10 + (uint64_t)(cl->v[k] - '0');
                    if (r.len - fc >= v) {
                        r.len = fc + (size_t)v;
                        break;
                    }
                } else if (fin)
                    break;  // hasta el cierre
            }
            if (fin) {
                motivo = M("la conexión se cerró antes de terminar la respuesta");
                break;
            }
            int k = http_recibir(&c, buf, sizeof buf);
            if (k > 0) buf_add(&r, buf, (size_t)k);
            else if (k == 0) fin = true;
            else {
                motivo = now() >= limite ? M("se acabó el plazo") : M("la conexión se cortó");
                break;
            }
        }
        http_cerrar_con(&c);
        if (!ok || motivo) {
            snprintf(m, sizeof m, "%s %s: %s", metodo, url, motivo ? motivo : M("no pude mandar el pedido"));
            free(r.p);
            free(u.ruta);
            error = net_error(line, m);
            break;
        }
        // ¿Redirección? Solo GET y HEAD (y 303, que pasa a GET).
        const Cab *loc = http_buscar(cs, nc, "location");
        bool redir = loc && (estado == 301 || estado == 302 || estado == 303 || estado == 307 || estado == 308);
        bool seguir = redir && (!strcmp(metodo, "GET") || !strcmp(metodo, "HEAD") || estado == 303);
        if (seguir && saltos < 5) {
            char *nueva = http_destino(&u, loc->v, loc->vn);
            free(url);
            url = nueva;
            if (estado == 303 && strcmp(metodo, "HEAD")) {
                strcpy(metodo, "GET");
                bn = 0;
                tipo = NULL;
            }
            free(r.p);
            free(u.ruta);
            continue;
        }
        if (seguir) {
            snprintf(m, sizeof m, "%s %s: %s", metodo, url, M("demasiadas redirecciones"));
            free(r.p);
            free(u.ruta);
            error = net_error(line, m);
            break;
        }
        CabUnida us[HTTP_MAX_CABECERAS];
        int nu = http_unir(cs, nc, us);
        o->status = estado;
        o->headers = http_dicc(us, nu);
        for (int k = 0; k < nu; k++) free(us[k].v.p);
        size_t cn = r.len - fc;
        char *cuerpo = scratch_bytes((int64_t)cn);
        if (cn) memcpy(cuerpo, r.p + fc, cn);
        o->body = (DunaStr){cuerpo, (int64_t)cn};
        free(r.p);
        free(u.ruta);
        break;
    }
    free(url);
    return error;
}

void *duna_http_get(const char *up, int64_t un, int64_t line, HttpRespuesta *o) {
    return http_cliente("GET", 3, up, (size_t)un, NULL, 0, NULL, 0, "", 0, line, o);
}

void *duna_http_post(const char *up, int64_t un, const char *tp, int64_t tn, const char *bp, int64_t bn, int64_t line,
                     HttpRespuesta *o) {
    return http_cliente("POST", 4, up, (size_t)un, NULL, 0, tp, (size_t)tn, bp, (size_t)bn, line, o);
}

void *duna_http_request(const char *mp, int64_t mn, const char *up, int64_t un, const HttpPar *h, int64_t nh, const char *bp,
                        int64_t bn, int64_t line, HttpRespuesta *o) {
    return http_cliente(mp, (size_t)mn, up, (size_t)un, h, nh, NULL, 0, bp, (size_t)bn, line, o);
}
