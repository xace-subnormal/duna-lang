// ---- red binaria: listen_binary(puerto), listen_binary_public(puerto),
// connect_binary(host, puerto), send_bytes(id, datos) y broadcast_bytes(datos). Se
// incluye desde duna_rt.c, después de la sección de red.
//
// Las conexiones binarias van en la misma lista que las de líneas (tienen número,
// cuentan en Connections y se cierran con disconnect), pero sus mensajes van con el
// largo delante: 4 bytes big-endian y los datos. Cada mensaje completo llega por el
// dato del sistema Packet (un NetPacket { client, bytes }). Uno de más de 16 MB
// cierra la conexión.
//
// Las de flujo (listen_stream, listen_stream_public, connect_stream) son binarias
// sin el largo: lo que llega se publica en Packet tal cual, en los trozos en que lo
// entrega la red, y send_bytes escribe los bytes sin agregar nada. Sirven para
// protocolos que tienen su propio formato (RESP de Redis, WebSocket). Al cerrarse,
// publican un Packet vacío: el fin del flujo.

#define BIN_MAX (16 * 1024 * 1024)

static sock_t listen_bin_fd = BAD_SOCK;

static void escuchar_binario(int64_t port, int64_t line, bool publico) {
    if (listen_bin_fd == BAD_SOCK) listen_bin_fd = abrir_puerto(port, line, publico);
}

void duna_escuchar_binario(int64_t port, int64_t line) { escuchar_binario(port, line, false); }
void duna_escuchar_binario_publico(int64_t port, int64_t line) { escuchar_binario(port, line, true); }

static void aceptar_conexion(sock_t lfd, bool flujo) {
    for (;;) {
        sock_t fd = accept(lfd, NULL, NULL);
        if (fd == BAD_SOCK) return;
        if (nclients == MAX_CLIENTS) {
            sock_close(fd);
            continue;
        }
#if !defined(MSG_NOSIGNAL) && defined(SO_NOSIGPIPE)
        int nosig = 1;
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &nosig, sizeof nosig);
#endif
        http_modo(fd, true);  // el puerto es sin bloqueo; la conexión, con bloqueo, como las de líneas
        clients[nclients].fd = fd;
        clients[nclients].id = next_client++;
        clients[nclients].in = (Buf){0};
        clients[nclients].saliente = false;
        clients[nclients].cerrar = false;
        clients[nclients].tls = NULL;
        clients[nclients].binario = true;
        clients[nclients].flujo = flujo;
        nclients++;
        publicar_conexiones();
    }
}

static void aceptar_binario(void) { aceptar_conexion(listen_bin_fd, false); }
static void aceptar_flujo(void) { aceptar_conexion(listen_flujo_fd, true); }

static void escuchar_flujo(int64_t port, int64_t line, bool publico) {
    if (listen_flujo_fd == BAD_SOCK) listen_flujo_fd = abrir_puerto(port, line, publico);
}

void duna_escuchar_flujo(int64_t port, int64_t line) { escuchar_flujo(port, line, false); }
void duna_escuchar_flujo_publico(int64_t port, int64_t line) { escuchar_flujo(port, line, true); }

void *duna_conectar_flujo(const char *hp, int64_t hn, int64_t port, int64_t line, int64_t *id) {
    void *e = conectar(hp, hn, port, line, id, false);
    if (!e) {
        int i = find_client(*id);
        clients[i].binario = true;
        clients[i].flujo = true;
    }
    return e;
}

void *duna_conectar_binario(const char *hp, int64_t hn, int64_t port, int64_t line, int64_t *id) {
    void *e = conectar(hp, hn, port, line, id, false);
    if (!e) clients[find_client(*id)].binario = true;
    return e;
}

// Packet es un NetPacket { client: int, data: []u8 }: el valor (con un puntero de
// verdad) y, para each, un registro con la posición relativa de los datos.
static void publicar_paquete(int64_t client, const char *p, size_t n) {
    typedef struct {
        int64_t client;
        DunaSlice bytes;
    } Paquete;
    size_t total = sizeof(Paquete) + n;
    char *rec = malloc(total);
    if (!rec) fatal(M("sin memoria"));
    Paquete h = {client, {(void *)(uintptr_t)sizeof(Paquete), (int64_t)n}};
    memcpy(rec, &h, sizeof h);
    if (n) memcpy(rec + sizeof h, p, n);
    char *c = (char *)keep_text(SYS_PAQUETE, rec, total);
    Paquete *a = (Paquete *)c;
    a->bytes.p = c + sizeof(Paquete);
    memcpy(duna_sys_ptr[SYS_PAQUETE], a, sizeof *a);
    int64_t slot = duna_sys_slot[SYS_PAQUETE];
    duna_changed(slot);
    duna_publish(slot, rec, (int64_t)total);
    free(rec);
    char detalle[48];
    int dn = snprintf(detalle, sizeof detalle, "%lld: %zu bytes", (long long)client, n);
    wave_from(SYS_PAQUETE, detalle, dn < 0 ? 0 : dn);
}

static uint32_t largo_be(const unsigned char *b) {
    return (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | (uint32_t)b[3];
}

// Lee de una conexión binaria y publica cada mensaje completo.
static void leer_binario(int i) {
    char buf[65536];
    int r = (int)recv(clients[i].fd, buf, sizeof buf, 0);
    if (r < 0 && http_bloquearia()) return;
    int64_t id = clients[i].id;
    bool cerrar = r <= 0;
    if (clients[i].flujo) {
        // Tal cual, en el trozo en que llegó; al cerrarse, un Packet vacío
        if (!clients[i].cerrar) publicar_paquete(id, buf, cerrar ? 0 : (size_t)r);
        if (cerrar) {
            quitar_cliente(find_client(id));
            publicar_conexiones();
        }
        return;
    }
    if (!cerrar) {
        buf_add(&clients[i].in, buf, (size_t)r);
        size_t pos = 0;
        for (;;) {
            Buf *b = &clients[find_client(id)].in;  // las oleadas no quitan conexiones, pero pueden agregar
            if (b->len - pos < 4) break;
            uint32_t n = largo_be((const unsigned char *)b->p + pos);
            if (n > BIN_MAX) {  // demasiado grande: se corta la conexión
                cerrar = true;
                break;
            }
            if (b->len - pos - 4 < n) break;
            // Se copia: la oleada puede escribir en la lista de conexiones (connect agrega).
            char *d = malloc(n ? n : 1);
            if (!d) fatal(M("sin memoria"));
            memcpy(d, b->p + pos + 4, n);
            pos += 4 + (size_t)n;
            if (!clients[find_client(id)].cerrar) publicar_paquete(id, d, n);
            free(d);
        }
        Buf *b = &clients[find_client(id)].in;
        memmove(b->p, b->p + pos, b->len - pos);
        b->len -= pos;
    }
    if (cerrar) {
        quitar_cliente(find_client(id));
        publicar_conexiones();
    }
}

// Con flujo, sin el largo delante
static void enviar_binario(sock_t fd, const char *p, int64_t n, bool flujo) {
    unsigned char h[4] = {(unsigned char)(n >> 24), (unsigned char)(n >> 16), (unsigned char)(n >> 8), (unsigned char)n};
#ifdef _WIN32
    WSABUF v[2] = {{4, (char *)h}, {(ULONG)n, (char *)p}};
    DWORD sent;
    (void)WSASend(fd, flujo ? v + 1 : v, flujo ? 1 : 2, &sent, 0, NULL, NULL);
#else
    struct iovec v[2] = {{h, 4}, {(void *)p, (size_t)n}};
    struct msghdr mh = {0};
    mh.msg_iov = flujo ? v + 1 : v;
    mh.msg_iovlen = flujo ? 1 : 2;
    // Un socket con bloqueo puede mandar menos de lo pedido si llega una señal: se sigue.
    size_t total = (flujo ? 0 : 4) + (size_t)n, hecho = 0;
    while (hecho < total) {
        ssize_t k = sendmsg(fd, &mh, DUNA_NOSIGNAL);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) return;  // la conexión se cortó: la lectura lo va a notar
        hecho += (size_t)k;
        while (k > 0 && mh.msg_iovlen > 0) {
            if ((size_t)k >= mh.msg_iov[0].iov_len) {
                k -= (ssize_t)mh.msg_iov[0].iov_len;
                mh.msg_iov++;
                mh.msg_iovlen--;
            } else {
                mh.msg_iov[0].iov_base = (char *)mh.msg_iov[0].iov_base + k;
                mh.msg_iov[0].iov_len -= (size_t)k;
                k = 0;
            }
        }
    }
#endif
}

void duna_enviar_bytes(int64_t id, const char *p, int64_t n, int64_t line) {
    char m[200];
    if (n > BIN_MAX) {
        snprintf(m, sizeof m, M("línea %lld: el mensaje es demasiado grande (%lld bytes; el máximo es 16 MB)"), (long long)line,
                 (long long)n);
        failure(m);
    }
    int i = find_client(id);
    if (i < 0 || clients[i].cerrar) return;
    if (!clients[i].binario) {
        snprintf(m, sizeof m, M("línea %lld: la conexión %lld es de líneas: usa send"), (long long)line, (long long)id);
        failure(m);
    }
    enviar_binario(clients[i].fd, p, n, clients[i].flujo);
}

void duna_difundir_bytes(const char *p, int64_t n, int64_t line) {
    char m[200];
    if (n > BIN_MAX) {
        snprintf(m, sizeof m, M("línea %lld: el mensaje es demasiado grande (%lld bytes; el máximo es 16 MB)"), (long long)line,
                 (long long)n);
        failure(m);
    }
    for (int i = 0; i < nclients; i++)
        if (clients[i].binario && !clients[i].saliente && !clients[i].cerrar) enviar_binario(clients[i].fd, p, n, clients[i].flujo);
}
