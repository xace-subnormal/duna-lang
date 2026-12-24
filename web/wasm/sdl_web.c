// La parte de SDL3 que usa runtime/ventana.c, para una página. ventana.c pide cada
// función por su nombre con dlsym: aquí dlsym busca en esta tabla, así que la ventana, el
// teclado y el mezclador de sonido son los mismos que en el escritorio.
//
// El programa corre en un Web Worker. Los cuadros salen por web.cuadro (2D) o por WebGL 2
// y web.gl_mostrar; el teclado y el ratón entran por duna_web_evento, que el Worker llama
// entre un paso y otro del programa; el sonido se mezcla en duna_web_sonido.
#define _GNU_SOURCE
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define IMPORTA(n) __attribute__((import_module("web"), import_name(#n)))
#define EXPORTA(n) __attribute__((export_name(#n)))

// Pide el lienzo; escribe en tam el tamaño en píxeles reales con que se ve.
IMPORTA(abrir) int web_abrir(const char *titulo, int n, int w, int h, int gpu, int *tam);
IMPORTA(cuadro) void web_cuadro(const void *px, int w, int h);
IMPORTA(gl_mostrar) void web_gl_mostrar(void);
IMPORTA(cerrar) void web_cerrar(void);
IMPORTA(capturar) void web_capturar(int si);
IMPORTA(completa) void web_completa(int si);
IMPORTA(sonido) void web_sonido(const float *estereo, int cuadros);

typedef union {
    uint32_t type;
    uint8_t bytes[128];
} Evento;
typedef struct {
    uint32_t display, formato;
    int w, h;
    float densidad, hz;
} ModoPantalla;
typedef struct {
    int formato, canales, frecuencia;
} Espec;

static char error_sdl[128] = "";
static int ventana_w = 1, ventana_h = 1, cuadro_w = 1, cuadro_h = 1;
static float escala = 1;
static bool abierta, gpu, llena, foco = true;

// ---------------------------------------------------------------- eventos

static Evento cola[256];
static unsigned cola_ini, cola_fin;
static bool teclas[512];
static uint32_t botones;
static float raton_x, raton_y, raton_dx, raton_dy;

static void encolar(const Evento *e) {
    if (cola_fin - cola_ini < 256) cola[cola_fin++ % 256] = *e;
}

enum { E_TECLA, E_SOLTAR, E_RATON, E_BOTON, E_RUEDA, E_DEDO, E_TAMANO, E_CERRAR, E_FOCO, E_COMPLETA };

EXPORTA(duna_web_evento) void duna_web_evento(int tipo, int a, int b, double x, double y) {
    Evento e = {0};
    float f;
    switch (tipo) {
        case E_TECLA:  // a: scancode, b: el carácter que escribe, x: si es repetición
            if (a > 0 && a < 512) teclas[a] = true;
            e.type = 0x300;
            memcpy(e.bytes + 24, &a, 4);
            memcpy(e.bytes + 28, &b, 4);
            e.bytes[33] = 0x10;  // Bloq Num puesto
            encolar(&e);
            break;
        case E_SOLTAR:
            if (a > 0 && a < 512) teclas[a] = false;
            break;
        case E_RATON:  // x, y: de 0 a 1 sobre el lienzo; a, b: cuánto se movió, en centésimas de píxel
            raton_x = (float)x * (float)ventana_w;
            raton_y = (float)y * (float)ventana_h;
            raton_dx += (float)a / 100;
            raton_dy += (float)b / 100;
            break;
        case E_BOTON:  // a: 0 izquierdo, 1 medio, 2 derecho; b: apretado
            if (b) botones |= 1u << a;
            else botones &= ~(1u << a);
            break;
        case E_RUEDA:
            e.type = 0x403;
            f = (float)y;
            memcpy(e.bytes + 28, &f, 4);
            encolar(&e);
            break;
        case E_DEDO: {  // a: qué dedo, b: 0 apoya, 1 levanta, 2 mueve
            uint64_t id = (uint64_t)a;
            e.type = 0x700 + (uint32_t)b;
            memcpy(e.bytes + 24, &id, 8);
            f = (float)x;
            memcpy(e.bytes + 32, &f, 4);
            f = (float)y;
            memcpy(e.bytes + 36, &f, 4);
            encolar(&e);
            break;
        }
        case E_TAMANO:
            ventana_w = a > 0 ? a : 1;
            ventana_h = b > 0 ? b : 1;
            if (x > 0) escala = (float)x;
            e.type = 0x206;
            encolar(&e);
            break;
        case E_CERRAR:
            e.type = 0x100;
            encolar(&e);
            break;
        case E_FOCO:
            foco = a;
            if (!a) memset(teclas, 0, sizeof teclas), botones = 0;
            break;
        case E_COMPLETA: llena = a; break;
    }
}

// ---------------------------------------------------------------- ventana

static bool SDL_SetHint(const char *a, const char *b) { (void)a; (void)b; return true; }
static bool SDL_Init(uint32_t f) { (void)f; return true; }
static bool SDL_InitSubSystem(uint32_t f) { (void)f; return true; }
static const char *SDL_GetError(void) { return error_sdl; }
static uint32_t SDL_GetPrimaryDisplay(void) { return 1; }
static const ModoPantalla *SDL_GetDesktopDisplayMode(uint32_t d) {
    static ModoPantalla m;
    m = (ModoPantalla){d, 0, ventana_w, ventana_h, 1, 60};
    return &m;
}
static void *SDL_CreateWindow(const char *t, int w, int h, uint64_t f) {
    int tam[2] = {w, h};
    gpu = f & 2;
    cola_ini = cola_fin = 0;
    memset(teclas, 0, sizeof teclas);
    if (!web_abrir(t, (int)strlen(t), w, h, gpu, tam)) {
        snprintf(error_sdl, sizeof error_sdl, "WebGL 2");
        return NULL;
    }
    ventana_w = tam[0];
    ventana_h = tam[1];
    abierta = true;
    return &abierta;
}
static void SDL_DestroyWindow(void *v) { (void)v; }
static void *SDL_CreateRenderer(void *v, const char *n) { (void)n; return v; }
static bool SDL_SetRenderVSync(void *r, int i) { (void)r; (void)i; return false; }
static bool SDL_SetRenderLogicalPresentation(void *r, int w, int h, int m) {
    (void)r; (void)m;
    cuadro_w = w;
    cuadro_h = h;
    return true;
}
static bool SDL_RenderCoordinatesFromWindow(void *r, float x, float y, float *ox, float *oy) {
    (void)r;
    *ox = x * (float)cuadro_w / (float)ventana_w;
    *oy = y * (float)cuadro_h / (float)ventana_h;
    return true;
}
typedef struct {
    int w, h;
    const void *px;
} Textura;
static void *SDL_CreateTexture(void *r, uint32_t f, int a, int w, int h) {
    (void)r; (void)f; (void)a;
    Textura *t = calloc(1, sizeof *t);
    if (t) t->w = w, t->h = h;
    return t;
}
static void SDL_DestroyTexture(void *t) { free(t); }
static bool SDL_SetTextureScaleMode(void *t, int m) { (void)t; (void)m; return true; }
// ventana.c muestra la textura apenas la actualiza: basta con recordar los píxeles.
static bool SDL_UpdateTexture(void *t, const void *r, const void *px, int paso) {
    (void)r; (void)paso;
    ((Textura *)t)->px = px;
    return true;
}
static bool SDL_SetRenderDrawColor(void *r, uint8_t a, uint8_t b, uint8_t c, uint8_t d) {
    (void)r; (void)a; (void)b; (void)c; (void)d;
    return true;
}
static bool SDL_RenderClear(void *r) { (void)r; return true; }
static bool SDL_RenderTexture(void *r, void *t, const void *a, const void *b) {
    (void)r; (void)a; (void)b;
    Textura *x = t;
    web_cuadro(x->px, x->w, x->h);
    return true;
}
static bool SDL_RenderPresent(void *r) { (void)r; return true; }
static bool SDL_PollEvent(Evento *e) {
    if (cola_ini == cola_fin) return false;
    *e = cola[cola_ini++ % 256];
    return true;
}
static const bool *SDL_GetKeyboardState(int *n) {
    *n = 512;
    return teclas;
}
static uint32_t SDL_GetMouseState(float *x, float *y) {
    *x = raton_x;
    *y = raton_y;
    return botones;
}
static uint32_t SDL_GetRelativeMouseState(float *x, float *y) {
    *x = raton_dx;
    *y = raton_dy;
    raton_dx = raton_dy = 0;
    return botones;
}
static bool SDL_SetWindowRelativeMouseMode(void *v, bool si) { (void)v; web_capturar(si); return true; }
static bool SDL_SetWindowFullscreen(void *v, bool si) { (void)v; web_completa(si); return true; }
static uint64_t SDL_GetWindowFlags(void *v) { (void)v; return (foco ? 0x200u : 0u) | (llena ? 1u : 0u); }
static float SDL_GetWindowDisplayScale(void *v) { (void)v; return escala; }
static uint32_t SDL_GetDisplayForWindow(void *v) { (void)v; return 1; }
static uint32_t SDL_GetKeyFromScancode(int sc, uint16_t m, bool k) {
    (void)m; (void)k;
    static const char resto[] = "\r\x1b\b\t -=[]\\\\;'`,./";  // desde el 40
    if (sc >= 4 && sc <= 29) return (uint32_t)('a' + sc - 4);
    if (sc >= 30 && sc <= 38) return (uint32_t)('1' + sc - 30);
    if (sc == 39) return '0';
    if (sc >= 40 && sc <= 56) return (uint32_t)resto[sc - 40];
    return sc == 100 ? '<' : 0;
}
static bool SDL_GetWindowSize(void *v, int *w, int *h) {
    (void)v;
    *w = ventana_w;
    *h = ventana_h;
    return true;
}
static uint64_t SDL_GetTicksNS(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}

// ---------------------------------------------------------------- WebGL 2
// sandstorm.c pide OpenGL ES 3.0, que es WebGL 2; las funciones están en web/sitio/gl.js.

typedef unsigned U;
typedef float F;
#define GL(F_)                                                                                         \
    F_(void, glViewport, (int, int, int, int)) F_(void, glScissor, (int, int, int, int))               \
    F_(void, glClearColor, (F, F, F, F)) F_(void, glClear, (U)) F_(void, glEnable, (U))                \
    F_(void, glDisable, (U)) F_(void, glDepthFunc, (U)) F_(void, glBlendFunc, (U, U))                  \
    F_(void, glBlendFuncSeparate, (U, U, U, U)) F_(void, glPixelStorei, (U, int))                      \
    F_(void, glReadPixels, (int, int, int, int, U, U, void *)) F_(U, glCreateShader, (U))              \
    F_(void, glShaderSource, (U, int, const char *const *, const int *)) F_(void, glCompileShader, (U)) \
    F_(void, glGetShaderiv, (U, U, int *)) F_(void, glGetShaderInfoLog, (U, int, int *, char *))       \
    F_(void, glDeleteShader, (U)) F_(U, glCreateProgram, (void)) F_(void, glAttachShader, (U, U))      \
    F_(void, glLinkProgram, (U)) F_(void, glGetProgramiv, (U, U, int *))                               \
    F_(void, glGetProgramInfoLog, (U, int, int *, char *)) F_(void, glDeleteProgram, (U))              \
    F_(void, glUseProgram, (U)) F_(void, glGetActiveUniform, (U, U, int, int *, int *, U *, char *))   \
    F_(int, glGetUniformLocation, (U, const char *)) F_(void, glUniform1i, (int, int))                 \
    F_(void, glUniform1iv, (int, int, const int *)) F_(void, glUniform1fv, (int, int, const F *))      \
    F_(void, glUniform2fv, (int, int, const F *)) F_(void, glUniform3fv, (int, int, const F *))        \
    F_(void, glUniform4fv, (int, int, const F *))                                                      \
    F_(void, glUniformMatrix2fv, (int, int, unsigned char, const F *))                                 \
    F_(void, glUniformMatrix3fv, (int, int, unsigned char, const F *))                                 \
    F_(void, glUniformMatrix4fv, (int, int, unsigned char, const F *))                                 \
    F_(void, glGenBuffers, (int, U *)) F_(void, glDeleteBuffers, (int, const U *))                     \
    F_(void, glBindBuffer, (U, U)) F_(void, glBufferData, (U, long, const void *, U))                  \
    F_(void, glBufferSubData, (U, long, long, const void *)) F_(U, glGetUniformBlockIndex, (U, const char *)) \
    F_(void, glGetActiveUniformBlockiv, (U, U, U, int *)) F_(void, glUniformBlockBinding, (U, U, U))   \
    F_(void, glBindBufferBase, (U, U, U)) F_(void, glGenVertexArrays, (int, U *))                      \
    F_(void, glDeleteVertexArrays, (int, const U *)) F_(void, glBindVertexArray, (U))                  \
    F_(void, glVertexAttribPointer, (U, int, U, unsigned char, int, const void *))                     \
    F_(void, glEnableVertexAttribArray, (U)) F_(void, glDisableVertexAttribArray, (U))                 \
    F_(void, glVertexAttribDivisor, (U, U)) F_(void, glDrawArraysInstanced, (U, int, int, int))        \
    F_(void, glDrawElementsInstanced, (U, int, U, const void *, int)) F_(void, glDepthMask, (unsigned char)) \
    F_(void, glCullFace, (U)) F_(void, glFrontFace, (U)) F_(void, glDrawArrays, (U, int, int))         \
    F_(void, glDrawElements, (U, int, U, const void *)) F_(void, glGenTextures, (int, U *))            \
    F_(void, glDeleteTextures, (int, const U *)) F_(void, glBindTexture, (U, U))                       \
    F_(void, glActiveTexture, (U)) F_(void, glTexImage2D, (U, int, int, int, int, int, U, U, const void *)) \
    F_(void, glTexSubImage2D, (U, int, int, int, int, int, U, U, const void *))                        \
    F_(void, glTexParameteri, (U, U, int)) F_(void, glGenerateMipmap, (U))                             \
    F_(void, glGenFramebuffers, (int, U *)) F_(void, glDeleteFramebuffers, (int, const U *))           \
    F_(void, glBindFramebuffer, (U, U)) F_(void, glFramebufferTexture2D, (U, U, U, U, int))            \
    F_(U, glCheckFramebufferStatus, (U)) F_(void, glGenRenderbuffers, (int, U *))                      \
    F_(void, glDeleteRenderbuffers, (int, const U *)) F_(void, glBindRenderbuffer, (U, U))             \
    F_(void, glRenderbufferStorage, (U, U, int, int)) F_(void, glFramebufferRenderbuffer, (U, U, U, U))

#define DECLARA_GL(r, n, a) __attribute__((import_module("gl"), import_name(#n))) r n a;
GL(DECLARA_GL)

static bool SDL_GL_SetAttribute(int a, int b) { (void)a; (void)b; return true; }
static void *SDL_GL_CreateContext(void *v) { return v; }
static bool SDL_GL_MakeCurrent(void *v, void *c) { (void)v; (void)c; return true; }
static bool SDL_GL_SetSwapInterval(int i) { (void)i; return false; }
static bool SDL_GL_SwapWindow(void *v) { (void)v; web_gl_mostrar(); return true; }
static bool SDL_GL_DestroyContext(void *c) { (void)c; return true; }
static void *SDL_GL_GetProcAddress(const char *n) {
#define BUSCA_GL(r, f, a) if (strcmp(n, #f) == 0) return (void *)f;
    GL(BUSCA_GL)
    return NULL;
}

// ---------------------------------------------------------------- sonido
// Cada SDL_AudioStream es una cola de muestras a 44 100 Hz (los formatos de ventana.c),
// mono o estéreo; el del mezclador se llena con su función.

typedef struct {
    float *m;
    int ini, fin, cap, canales;  // en muestras
    void (*pedir)(void *, void *, int, int);
    void *dato;
    bool conectado;
} Flujo;
static Flujo *flujos[32];
static int nflujos;

static uint32_t SDL_OpenAudioDevice(uint32_t d, const Espec *e) { (void)d; (void)e; return 1; }
static bool SDL_ResumeAudioDevice(uint32_t d) { (void)d; return true; }
static void *SDL_CreateAudioStream(const Espec *a, const Espec *b) {
    (void)b;
    if (nflujos == 32) return NULL;
    Flujo *f = calloc(1, sizeof *f);
    if (!f) return NULL;
    f->canales = a->canales;
    return flujos[nflujos++] = f;
}
static bool SDL_BindAudioStream(uint32_t d, void *s) { (void)d; ((Flujo *)s)->conectado = true; return true; }
static bool SDL_PutAudioStreamData(void *s, const void *p, int n) {
    Flujo *f = s;
    n /= 4;
    if (f->ini) {
        memmove(f->m, f->m + f->ini, (size_t)(f->fin - f->ini) * 4);
        f->fin -= f->ini;
        f->ini = 0;
    }
    if (f->fin + n > f->cap) {
        int c = (f->fin + n) * 2;
        float *m = realloc(f->m, (size_t)c * 4);
        if (!m) return false;
        f->m = m;
        f->cap = c;
    }
    memcpy(f->m + f->fin, p, (size_t)n * 4);
    f->fin += n;
    return true;
}
static int SDL_GetAudioStreamData(void *s, void *p, int n) {
    Flujo *f = s;
    int hay = (f->fin - f->ini) * 4;
    if (f->pedir && hay < n) f->pedir(f->dato, f, n - hay, n);
    hay = (f->fin - f->ini) * 4;
    if (n > hay) n = hay;
    memcpy(p, f->m + f->ini, (size_t)n);
    f->ini += n / 4;
    return n;
}
static int SDL_GetAudioStreamQueued(void *s) { return (((Flujo *)s)->fin - ((Flujo *)s)->ini) * 4; }
static bool SDL_ClearAudioStream(void *s) { ((Flujo *)s)->ini = ((Flujo *)s)->fin = 0; return true; }
static bool SDL_SetAudioStreamGetCallback(void *s, void (*f)(void *, void *, int, int), void *u) {
    ((Flujo *)s)->pedir = f;
    ((Flujo *)s)->dato = u;
    return true;
}
static bool SDL_LockAudioStream(void *s) { (void)s; return true; }
static bool SDL_UnlockAudioStream(void *s) { (void)s; return true; }

// Mezcla n cuadros estéreo y los manda a la página y devuelve cuántas fuentes
// de sonido hay (sin ninguna, no hace nada).
EXPORTA(duna_web_sonido) int duna_web_sonido(int n) {
    static float suma[2 * 1024], parte[2 * 1024];
    if (!nflujos) return 0;
    while (n > 0) {
        int k = n < 1024 ? n : 1024;
        memset(suma, 0, sizeof suma);
        for (int i = 0; i < nflujos; i++) {
            Flujo *f = flujos[i];
            if (!f->conectado) continue;
            int c = f->canales, r = SDL_GetAudioStreamData(f, parte, k * 4 * c) / 4 / c;
            for (int j = 0; j < r; j++) {
                suma[2 * j] += parte[c * j];
                suma[2 * j + 1] += parte[c * j + c - 1];
            }
        }
        web_sonido(suma, k);
        n -= k;
    }
    return nflujos;
}

// WAV de 8, 16, 24 o 32 bits (enteros o reales).
static bool SDL_LoadWAV(const char *ruta, Espec *e, uint8_t **datos, uint32_t *largo) {
    FILE *f = fopen(ruta, "rb");
    uint8_t cab[12], t[8], fmt[16] = {0};
    if (!f || fread(cab, 1, 12, f) != 12 || memcmp(cab, "RIFF", 4) != 0 || memcmp(cab + 8, "WAVE", 4) != 0) {
        snprintf(error_sdl, sizeof error_sdl, f ? "no es un WAV / not a WAV" : "no existe / not found");
        if (f) fclose(f);
        return false;
    }
    while (fread(t, 1, 8, f) == 8) {
        uint32_t n;
        memcpy(&n, t + 4, 4);
        if (memcmp(t, "fmt ", 4) == 0 && n >= 16) {
            if (fread(fmt, 1, 16, f) != 16) break;
            fseek(f, (long)((n + 1) & ~1u) - 16, SEEK_CUR);
        } else if (memcmp(t, "data", 4) == 0) {
            int bits = fmt[14] | fmt[15] << 8, hz;
            memcpy(&hz, fmt + 4, 4);
            long aqui = ftell(f);
            fseek(f, 0, SEEK_END);
            long resta = ftell(f) - aqui;
            fseek(f, aqui, SEEK_SET);
            if ((long)n > resta) n = (uint32_t)resta;
            *datos = malloc(n ? n : 1);
            if (!*datos) break;
            *largo = (uint32_t)fread(*datos, 1, n, f);
            fclose(f);
            // formato: bits, y 0x100 si son reales (solo lo lee SDL_ConvertAudioSamples)
            *e = (Espec){bits | ((fmt[0] | fmt[1] << 8) == 3 ? 0x100 : 0), fmt[2], hz};
            return e->canales > 0 && hz > 0 && bits >= 8;
        } else {
            fseek(f, (long)((n + 1) & ~1u), SEEK_CUR);
        }
    }
    fclose(f);
    snprintf(error_sdl, sizeof error_sdl, "WAV");
    return false;
}
static float muestra(const uint8_t *p, int formato) {
    int16_t c;
    int32_t i;
    float f;
    switch (formato) {
        case 8: return ((float)*p - 128) / 128;
        case 16: memcpy(&c, p, 2); return (float)c / 32768;
        case 24: return (float)((int32_t)((uint32_t)p[0] << 8 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 24) >> 8) / 8388608;
        case 32: memcpy(&i, p, 4); return (float)i / 2147483648.0f;
        case 32 | 0x100: memcpy(&f, p, 4); return f;
        default: return 0;
    }
}
// A mono y a la frecuencia de destino, con interpolación lineal.
static bool SDL_ConvertAudioSamples(const Espec *e, const uint8_t *d, int n, const Espec *a, uint8_t **o, int *on) {
    int b = (e->formato & 0xff) / 8, cuadros = n / (b * e->canales);
    int sal = (int)((double)cuadros * a->frecuencia / e->frecuencia);
    float *m = malloc((size_t)(sal > 0 ? sal : 1) * 4);
    if (!m) return false;
    for (int i = 0; i < sal; i++) {
        double pos = (double)i * e->frecuencia / a->frecuencia;
        int k = (int)pos;
        float v[2] = {0, 0};
        for (int j = 0; j < 2; j++)
            for (int c = 0; c < e->canales && k + j < cuadros; c++)
                v[j] += muestra(d + ((k + j) * e->canales + c) * b, e->formato) / (float)e->canales;
        m[i] = v[0] + (v[1] - v[0]) * (float)(pos - k);
    }
    *o = (uint8_t *)m;
    *on = sal * 4;
    return true;
}

// ---------------------------------------------------------------- mandos (todavía no)

static uint32_t *SDL_GetGamepads(int *n) { *n = 0; return NULL; }
static void *SDL_OpenGamepad(uint32_t i) { (void)i; return NULL; }
static void SDL_CloseGamepad(void *m) { (void)m; }
static bool SDL_GamepadConnected(void *m) { (void)m; return false; }
static const char *SDL_GetGamepadName(void *m) { (void)m; return ""; }
static int16_t SDL_GetGamepadAxis(void *m, int k) { (void)m; (void)k; return 0; }
static bool SDL_GetGamepadButton(void *m, int k) { (void)m; (void)k; return false; }
static bool SDL_RumbleGamepad(void *m, uint16_t a, uint16_t b, uint32_t c) { (void)m; (void)a; (void)b; (void)c; return false; }
static uint32_t SDL_AttachVirtualJoystick(const void *d) { (void)d; return 0; }
static void *SDL_OpenJoystick(uint32_t i) { (void)i; return NULL; }
static bool SDL_SetJoystickVirtualAxis(void *m, int k, int16_t v) { (void)m; (void)k; (void)v; return false; }
static bool SDL_SetJoystickVirtualButton(void *m, int k, bool v) { (void)m; (void)k; (void)v; return false; }
static void SDL_UpdateGamepads(void) {}

static void SDL_free(void *p) { free(p); }
static void SDL_Quit(void) {
    if (abierta) web_cerrar();
    abierta = false;
}

// ---------------------------------------------------------------- dlopen y dlsym

void *duna_web_dlopen(const char *n, int f) {
    (void)f;
    static int lib;
    return strstr(n, "SDL3") ? &lib : NULL;
}
void *duna_web_dlsym(void *l, const char *n) {
    (void)l;
#define F_(f) if (strcmp(n, #f) == 0) return (void *)f;
    F_(SDL_SetHint) F_(SDL_Init) F_(SDL_Quit) F_(SDL_GetError) F_(SDL_GetPrimaryDisplay) F_(SDL_GetDesktopDisplayMode)
    F_(SDL_CreateWindow) F_(SDL_DestroyWindow) F_(SDL_CreateRenderer) F_(SDL_SetRenderVSync)
    F_(SDL_SetRenderLogicalPresentation) F_(SDL_RenderCoordinatesFromWindow) F_(SDL_CreateTexture)
    F_(SDL_DestroyTexture) F_(SDL_SetTextureScaleMode) F_(SDL_UpdateTexture) F_(SDL_SetRenderDrawColor)
    F_(SDL_RenderClear) F_(SDL_RenderTexture) F_(SDL_RenderPresent) F_(SDL_PollEvent) F_(SDL_GetKeyboardState)
    F_(SDL_GetMouseState) F_(SDL_GetRelativeMouseState) F_(SDL_SetWindowRelativeMouseMode) F_(SDL_SetWindowFullscreen)
    F_(SDL_GetWindowFlags) F_(SDL_GetWindowDisplayScale) F_(SDL_GetDisplayForWindow) F_(SDL_GetKeyFromScancode)
    F_(SDL_GL_SetAttribute) F_(SDL_GL_CreateContext) F_(SDL_GL_MakeCurrent) F_(SDL_GL_SetSwapInterval)
    F_(SDL_GL_SwapWindow) F_(SDL_GL_GetProcAddress) F_(SDL_GL_DestroyContext) F_(SDL_GetWindowSize)
    if (strcmp(n, "SDL_GetWindowSizeInPixels") == 0) return (void *)SDL_GetWindowSize;
    F_(SDL_InitSubSystem) F_(SDL_OpenAudioDevice) F_(SDL_ResumeAudioDevice) F_(SDL_CreateAudioStream)
    F_(SDL_BindAudioStream) F_(SDL_PutAudioStreamData) F_(SDL_GetAudioStreamData) F_(SDL_GetTicksNS)
    F_(SDL_GetAudioStreamQueued) F_(SDL_ClearAudioStream) F_(SDL_LoadWAV) F_(SDL_ConvertAudioSamples)
    F_(SDL_SetAudioStreamGetCallback) F_(SDL_LockAudioStream) F_(SDL_UnlockAudioStream) F_(SDL_GetGamepads)
    F_(SDL_OpenGamepad) F_(SDL_CloseGamepad) F_(SDL_GamepadConnected) F_(SDL_GetGamepadName) F_(SDL_GetGamepadAxis)
    F_(SDL_GetGamepadButton) F_(SDL_RumbleGamepad) F_(SDL_AttachVirtualJoystick) F_(SDL_OpenJoystick)
    F_(SDL_SetJoystickVirtualAxis) F_(SDL_SetJoystickVirtualButton) F_(SDL_UpdateGamepads) F_(SDL_free)
    return NULL;
}

// ---------------------------------------------------------------- arranque

const char *duna_jit_enlazar(void *(*buscar)(const char *nombre));
int duna_rt_main(int argc, char **argv);
// La dirección de un símbolo del programa (la da ir2wasm.js).
IMPORTA(simbolo) void *web_simbolo(const char *n);

// Corre init y lo que quede pendiente. Devuelve -1 si el programa sigue: hay que llamar a
// duna_web_paso dentro de duna_web_espera() milisegundos.
EXPORTA(duna_web_iniciar) int duna_web_iniciar(void) {
    static char *argv[] = {"programa", NULL};
    const char *falta = duna_jit_enlazar(web_simbolo);
    if (falta) {
        fprintf(stderr, "duna: falta %s\n", falta);
        return 3;
    }
    return duna_rt_main(1, argv);
}
