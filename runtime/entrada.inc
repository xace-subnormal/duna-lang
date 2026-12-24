// Parte del runtime de Duna (se incluye en duna_rt.c, una sola unidad de compilación).
// La entrada estándar (Line, Key, End) y la terminal, y la pila alterna para
// informar una pila desbordada.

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
#if !defined(__ANDROID__) && !defined(__wasm__) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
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

// En Windows, la pila desbordada llega como la excepción EXCEPTION_STACK_OVERFLOW.
// Cada hilo se reserva 64 KiB al final de su pila para que el manejador pueda correr.
#if defined(_WIN32) && !defined(__SANITIZE_ADDRESS__)
#define PILA_ALTERNA 1
static char msg_pila[256];
static int msg_pila_n;

static LONG WINAPI on_excepcion(EXCEPTION_POINTERS *e) {
    if (e->ExceptionRecord->ExceptionCode != EXCEPTION_STACK_OVERFLOW) return EXCEPTION_CONTINUE_SEARCH;
    DWORD w;
    WriteFile(GetStdHandle(STD_ERROR_HANDLE), msg_pila, (DWORD)msg_pila_n, &w, NULL);
    // Sin _exit: con la pila agotada, la limpieza de la biblioteca de C puede fallar.
    TerminateProcess(GetCurrentProcess(), 101);
    return EXCEPTION_CONTINUE_SEARCH;
}

static void pila_alterna(void) {
    ULONG g = 65536;
    SetThreadStackGuarantee(&g);
}

static void instalar_pila_alterna(void) {
    msg_pila_n = snprintf(msg_pila, sizeof msg_pila, "%s: %s\n", M("\nerror en tiempo de ejecución"),
                          M("se desbordó la pila: ¿una recursión sin fin o demasiado profunda?"));
    if (msg_pila_n < 0) msg_pila_n = 0;
    if (msg_pila_n >= (int)sizeof msg_pila) msg_pila_n = (int)sizeof msg_pila - 1;
    pila_alterna();
    AddVectoredExceptionHandler(1, on_excepcion);
}
#endif
