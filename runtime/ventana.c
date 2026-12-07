// Ventana del runtime de Duna con SDL3 (ver ventana.h).
//
// SDL3 se carga al abrir la ventana (dlopen / LoadLibrary), así que ni compilar
// el runtime ni enlazar un programa necesita SDL: solo lo necesita, al ejecutarse,
// un programa que abre una ventana. Se declaran a mano las pocas funciones y
// estructuras que se usan; SDL3 mantiene estable su ABI dentro de la versión 3.
#define _GNU_SOURCE
#include "idioma.h"
#include "ventana.h"

#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static void *abrir_lib(const char *n) { return (void *)LoadLibraryA(n); }
static void *simbolo(void *lib, const char *n) { return (void *)GetProcAddress((HMODULE)lib, n); }
static const char *const LIBS[] = {"SDL3.dll", NULL};
#else
#include <dlfcn.h>
static void *abrir_lib(const char *n) { return dlopen(n, RTLD_NOW | RTLD_LOCAL); }
static void *simbolo(void *lib, const char *n) { return dlsym(lib, n); }
#ifdef __APPLE__
static const char *const LIBS[] = {"libSDL3.0.dylib", "libSDL3.dylib", "/opt/homebrew/lib/libSDL3.0.dylib",
                                   "/usr/local/lib/libSDL3.0.dylib", NULL};
#else
static const char *const LIBS[] = {"libSDL3.so.0", "libSDL3.so", NULL};
#endif
#endif

// ---------------------------------------------------------------- lo que se usa de SDL3

enum {
    SDL_INIT_VIDEO = 0x20,
    SDL_INIT_AUDIO = 0x10,
    SDL_AUDIO_F32 = 0x8120,  // reales de 32 bits (little endian, como todas las plataformas de Duna)
    SDL_WINDOW_RESIZABLE = 0x20,
    SDL_PIXELFORMAT_XRGB8888 = 0x16161804,
    SDL_TEXTUREACCESS_STREAMING = 1,
    SDL_SCALEMODE_NEAREST = 0,
    SDL_LOGICAL_PRESENTATION_LETTERBOX = 2,
    SDL_EVENT_QUIT = 0x100,
    SDL_EVENT_KEY_DOWN = 0x300,
    SDL_EVENT_MOUSE_WHEEL = 0x403,
    SDL_EVENT_FINGER_DOWN = 0x700,
    SDL_EVENT_FINGER_UP = 0x701,
    SDL_EVENT_FINGER_MOTION = 0x702,
    SDL_EVENT_FINGER_CANCELED = 0x703,
    SDL_WINDOW_OPENGL = 0x2,
    SDL_WINDOW_HIGH_PIXEL_DENSITY = 0x2000,
    SDL_GL_DOUBLEBUFFER = 5,
    SDL_GL_DEPTH_SIZE = 6,
    SDL_GL_CONTEXT_MAJOR_VERSION = 17,
    SDL_GL_CONTEXT_MINOR_VERSION = 18,
    SDL_GL_CONTEXT_FLAGS = 19,
    SDL_GL_CONTEXT_PROFILE_MASK = 20,
    SDL_GL_CONTEXT_PROFILE_CORE = 1,
    SDL_GL_CONTEXT_PROFILE_ES = 4,
    SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG = 2,
};

// SDL_Event es una unión de 128 bytes; se leen los campos por su posición.
typedef union {
    uint32_t type;
    uint8_t bytes[128];
} Evento;

// SDL_DisplayMode: displayID, format, w, h, pixel_density, refresh_rate...
typedef struct {
    uint32_t display, formato;
    int w, h;
    float densidad, hz;
} ModoPantalla;

// SDL_AudioSpec: formato, canales y frecuencia.
typedef struct {
    int formato, canales, frecuencia;
} EspecAudio;

#define FUNCIONES(F)                                                                       \
    F(bool, SDL_SetHint, (const char *, const char *))                                    \
    F(bool, SDL_Init, (uint32_t))                                                          \
    F(void, SDL_Quit, (void))                                                              \
    F(const char *, SDL_GetError, (void))                                                  \
    F(uint32_t, SDL_GetPrimaryDisplay, (void))                                             \
    F(const ModoPantalla *, SDL_GetDesktopDisplayMode, (uint32_t))                         \
    F(void *, SDL_CreateWindow, (const char *, int, int, uint64_t))                        \
    F(void, SDL_DestroyWindow, (void *))                                                   \
    F(void *, SDL_CreateRenderer, (void *, const char *))                                  \
    F(bool, SDL_SetRenderVSync, (void *, int))                                             \
    F(bool, SDL_SetRenderLogicalPresentation, (void *, int, int, int))                     \
    F(bool, SDL_RenderCoordinatesFromWindow, (void *, float, float, float *, float *))     \
    F(void *, SDL_CreateTexture, (void *, uint32_t, int, int, int))                        \
    F(bool, SDL_SetTextureScaleMode, (void *, int))                                        \
    F(bool, SDL_UpdateTexture, (void *, const void *, const void *, int))                  \
    F(bool, SDL_SetRenderDrawColor, (void *, uint8_t, uint8_t, uint8_t, uint8_t))          \
    F(bool, SDL_RenderClear, (void *))                                                     \
    F(bool, SDL_RenderTexture, (void *, void *, const void *, const void *))               \
    F(bool, SDL_RenderPresent, (void *))                                                   \
    F(bool, SDL_PollEvent, (Evento *))                                                     \
    F(const bool *, SDL_GetKeyboardState, (int *))                                         \
    F(uint32_t, SDL_GetMouseState, (float *, float *))                                     \
    F(uint32_t, SDL_GetRelativeMouseState, (float *, float *))                             \
    F(bool, SDL_SetWindowRelativeMouseMode, (void *, bool))                                \
    F(bool, SDL_GL_SetAttribute, (int, int))                                               \
    F(void *, SDL_GL_CreateContext, (void *))                                              \
    F(bool, SDL_GL_MakeCurrent, (void *, void *))                                          \
    F(bool, SDL_GL_SetSwapInterval, (int))                                                 \
    F(bool, SDL_GL_SwapWindow, (void *))                                                   \
    F(void *, SDL_GL_GetProcAddress, (const char *))                                       \
    F(bool, SDL_GL_DestroyContext, (void *))                                               \
    F(bool, SDL_GetWindowSize, (void *, int *, int *))                                     \
    F(bool, SDL_GetWindowSizeInPixels, (void *, int *, int *))                             \
    F(bool, SDL_InitSubSystem, (uint32_t))                                                 \
    F(uint32_t, SDL_OpenAudioDevice, (uint32_t, const EspecAudio *))                       \
    F(bool, SDL_ResumeAudioDevice, (uint32_t))                                             \
    F(void *, SDL_CreateAudioStream, (const EspecAudio *, const EspecAudio *))             \
    F(bool, SDL_BindAudioStream, (uint32_t, void *))                                       \
    F(bool, SDL_PutAudioStreamData, (void *, const void *, int))                           \
    F(int, SDL_GetAudioStreamQueued, (void *))                                             \
    F(bool, SDL_ClearAudioStream, (void *))                                                \
    F(bool, SDL_LoadWAV, (const char *, EspecAudio *, uint8_t **, uint32_t *))             \
    F(bool, SDL_ConvertAudioSamples,                                                       \
      (const EspecAudio *, const uint8_t *, int, const EspecAudio *, uint8_t **, int *))   \
    F(void, SDL_free, (void *))

#define DECLARAR(r, n, a) static r(*n) a;
FUNCIONES(DECLARAR)

static void *lib, *ventana, *render, *textura, *contexto_gl;
static uint32_t dispositivo;  // el de sonido (0: cerrado)

#ifdef __ANDROID__
// El ejecutor de Android oculta su consola mientras hay una ventana (ver
// android/ejecutor/main.cpp); en dunac por adb no existe.
__attribute__((weak)) void duna_android_ventana(int abierta);
static void avisar_ventana(int abierta) {
    if (duna_android_ventana) duna_android_ventana(abierta);
}
#else
static void avisar_ventana(int abierta) { (void)abierta; }
#endif
static int ancho, alto;
static double hz = 60.0;
static float rueda;  // fracciones de paso acumuladas (los touchpads dan menos de 1)

// Los dedos apoyados: su número de SDL y su posición en la ventana (de 0 a 1).
typedef struct {
    uint64_t dedo;
    float x, y;
} Dedo;
static Dedo dedos[16];
static int ndedos;
static char error[300];

const char *vt_error(void) { return error; }
bool vt_abierta(void) { return ventana != NULL; }
double vt_hz(void) { return hz; }

static bool cargar(void) {
    for (int i = 0; LIBS[i] && !lib; i++) lib = abrir_lib(LIBS[i]);
    if (!lib) {
        snprintf(error, sizeof error,
                 M("falta la biblioteca SDL3 (%s). En Linux, instala el paquete SDL3 de tu distribución; en Windows, SDL3.dll debe estar junto al programa o en el PATH"),
                 LIBS[0]);
        return false;
    }
#define CARGAR(r, n, a)                                                                            \
    if (!(*(void **)&n = simbolo(lib, #n))) {                                                      \
        snprintf(error, sizeof error, M("la biblioteca SDL3 no tiene %s (¿versión muy vieja?)"), #n); \
        return false;                                                                              \
    }
    FUNCIONES(CARGAR)
    return true;
}

static bool fallo(const char *que) {
    snprintf(error, sizeof error, "%s: %s", que, SDL_GetError());
    vt_cerrar();
    return false;
}

bool vt_abrir(const char *titulo, int w, int h, bool gpu) {
    if (ventana) {
        snprintf(error, sizeof error, M("ya hay una ventana abierta"));
        return false;
    }
    if (w <= 0 || h <= 0 || w > 16384 || h > 16384) {
        snprintf(error, sizeof error, M("tamaño inválido: %d × %d"), w, h);
        return false;
    }
    if (!lib && !cargar()) return false;
    // El runtime maneja Ctrl-C a su manera: SDL no debe convertirlo en un evento.
    SDL_SetHint("SDL_NO_SIGNAL_HANDLERS", "1");
#ifdef __ANDROID__
    // En un teléfono, el cuadro ocupa la pantalla: apaisada si es más ancho que alto.
    SDL_SetHint("SDL_ORIENTATIONS", w > h ? "LandscapeLeft LandscapeRight" : "Portrait PortraitUpsideDown");
#endif
    if (!SDL_Init(SDL_INIT_VIDEO)) return fallo(M("no se pudo iniciar el video"));
    // La ventana empieza con la mayor escala entera que entra en el 85 % de la pantalla.
    int escala = 1;
    const ModoPantalla *m = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
    if (m) {
        while (w * (escala + 1) <= m->w * 85 / 100 && h * (escala + 1) <= m->h * 85 / 100) escala++;
        if (m->hz > 1.0f) hz = m->hz;
    }
    if (gpu) {
#ifdef __ANDROID__
        // Android: OpenGL ES 3.0 (sandstorm adapta los sombreadores y los píxeles).
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
#else
        // OpenGL 3.3 núcleo: lo tienen Linux (Mesa), Windows y macOS (que pide
        // "forward compatible").
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
#endif
        SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
        SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
        ventana = SDL_CreateWindow(titulo, w * escala, h * escala,
                                   SDL_WINDOW_RESIZABLE | SDL_WINDOW_OPENGL | SDL_WINDOW_HIGH_PIXEL_DENSITY);
        if (!ventana) return fallo(M("no se pudo crear la ventana con OpenGL"));
        contexto_gl = SDL_GL_CreateContext(ventana);
#ifdef __ANDROID__
        if (!contexto_gl) return fallo(M("no se pudo usar OpenGL ES 3.0"));
#else
        if (!contexto_gl) return fallo(M("no se pudo usar OpenGL 3.3"));
#endif
        SDL_GL_MakeCurrent(ventana, contexto_gl);
        SDL_GL_SetSwapInterval(1);  // si no se puede, el runtime marca el ritmo con su reloj
        ancho = w;
        alto = h;
        float x, y;
        SDL_GetRelativeMouseState(&x, &y);
        avisar_ventana(1);
        return true;
    }
    ventana = SDL_CreateWindow(titulo, w * escala, h * escala, SDL_WINDOW_RESIZABLE);
    if (!ventana) return fallo(M("no se pudo crear la ventana"));
    render = SDL_CreateRenderer(ventana, NULL);
    if (!render) return fallo(M("no se pudo crear el renderizador"));
    SDL_SetRenderVSync(render, 1);  // si no se puede, el runtime marca el ritmo con su reloj
    SDL_SetRenderLogicalPresentation(render, w, h, SDL_LOGICAL_PRESENTATION_LETTERBOX);
    textura = SDL_CreateTexture(render, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
    if (!textura) return fallo(M("no se pudo crear la textura"));
    SDL_SetTextureScaleMode(textura, SDL_SCALEMODE_NEAREST);
    ancho = w;
    alto = h;
    float x, y;
    SDL_GetRelativeMouseState(&x, &y);  // empieza sin movimiento acumulado
    avisar_ventana(1);
    return true;
}

void vt_cerrar(void) {
    if (!lib || !SDL_Quit) return;
    if (ventana) SDL_SetWindowRelativeMouseMode(ventana, false);
    if (contexto_gl) SDL_GL_DestroyContext(contexto_gl);
    bool habia = ventana != NULL;
    SDL_Quit();  // destruye la ventana, el renderizador y la textura (y el sonido)
    ventana = render = textura = contexto_gl = NULL;
    dispositivo = 0;
    if (habia) avisar_ventana(0);
}

// ---------------------------------------------------------------- teclas

// Nombre de una tecla por su posición (SDL_Scancode), como los de Tecla en la terminal.
static const char *nombre_scancode(uint32_t sc) {
    static const char *const letras[] = {"a", "b", "c", "d", "e", "f", "g", "h", "i", "j", "k", "l", "m",
                                         "n", "o", "p", "q", "r", "s", "t", "u", "v", "w", "x", "y", "z"};
    static const char *const digitos[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0"};
    static const char *const fs[] = {"f1", "f2", "f3", "f4", "f5", "f6", "f7", "f8", "f9", "f10", "f11", "f12"};
    if (sc >= 4 && sc <= 29) return letras[sc - 4];
    if (sc >= 30 && sc <= 39) return digitos[sc - 30];
    if (sc >= 58 && sc <= 69) return fs[sc - 58];
    switch (sc) {
        case 40: return "enter";
        case 41: return "esc";
        case 42: return "backspace";
        case 43: return "tab";
        case 44: return "space";
        case 45: return "-";
        case 46: return "=";
        case 47: return "[";
        case 48: return "]";
        case 49: return "\\";
        case 51: return ";";
        case 52: return "'";
        case 53: return "`";
        case 54: return ",";
        case 55: return ".";
        case 56: return "/";
        case 74: return "home";
        case 75: return "pageup";
        case 76: return "delete";
        case 77: return "end";
        case 78: return "pagedown";
        case 79: return "right";
        case 80: return "left";
        case 81: return "down";
        case 82: return "up";
        case 224: case 228: return "ctrl";
        case 225: case 229: return "shift";
        case 226: case 230: return "alt";
        default: return NULL;
    }
}

// Nombre de una pulsación: el carácter que escribe según la distribución del
// teclado (así "ñ" es "ñ"), o el nombre de la tecla especial.
static const char *nombre_pulsacion(uint32_t sc, uint32_t key, char *buf) {
    bool especial = (sc >= 40 && sc <= 44) || sc >= 58;
    if (!especial && key > 32 && key < 0x110000 && !(key >= 0x7F && key < 0xA0)) {
        int n = 0;
        if (key < 0x80) buf[n++] = (char)key;
        else if (key < 0x800) {
            buf[n++] = (char)(0xC0 | key >> 6);
            buf[n++] = (char)(0x80 | (key & 0x3F));
        } else if (key < 0x10000) {
            buf[n++] = (char)(0xE0 | key >> 12);
            buf[n++] = (char)(0x80 | (key >> 6 & 0x3F));
            buf[n++] = (char)(0x80 | (key & 0x3F));
        } else {
            buf[n++] = (char)(0xF0 | key >> 18);
            buf[n++] = (char)(0x80 | (key >> 12 & 0x3F));
            buf[n++] = (char)(0x80 | (key >> 6 & 0x3F));
            buf[n++] = (char)(0x80 | (key & 0x3F));
        }
        buf[n] = 0;
        return buf;
    }
    return nombre_scancode(sc);
}

bool vt_eventos(void (*al_pulsar)(const char *)) {
    if (!ventana) return true;
    Evento e;
    bool sigue = true;
    while (SDL_PollEvent(&e)) {
        if (e.type == SDL_EVENT_QUIT) sigue = false;
        else if (e.type == SDL_EVENT_KEY_DOWN && al_pulsar) {
            // SDL_KeyboardEvent: ..., scancode (24), key (28), mod, raw, down, repeat
            uint32_t sc, key;
            memcpy(&sc, e.bytes + 24, 4);
            memcpy(&key, e.bytes + 28, 4);
            char buf[8];
            const char *n = nombre_pulsacion(sc, key, buf);
            if (n) al_pulsar(n);
        } else if (e.type >= SDL_EVENT_FINGER_DOWN && e.type <= SDL_EVENT_FINGER_CANCELED) {
            // SDL_TouchFingerEvent: ..., touchID (16), fingerID (24), x (32), y (36)
            uint64_t id;
            float x, y;
            memcpy(&id, e.bytes + 24, 8);
            memcpy(&x, e.bytes + 32, 4);
            memcpy(&y, e.bytes + 36, 4);
            int i = 0;
            while (i < ndedos && dedos[i].dedo != id) i++;
            if (e.type == SDL_EVENT_FINGER_UP || e.type == SDL_EVENT_FINGER_CANCELED) {
                if (i < ndedos) dedos[i] = dedos[--ndedos];
            } else if (i < ndedos || ndedos < 16) {
                if (i == ndedos) ndedos++;
                dedos[i] = (Dedo){id, x, y};
            }
        } else if (e.type == SDL_EVENT_MOUSE_WHEEL) {
            float y;  // SDL_MouseWheelEvent: ..., x (24), y (28)
            memcpy(&y, e.bytes + 28, 4);
            rueda += y;
        }
    }
    return sigue;
}

int vt_teclas(const char **nombres, int max) {
    if (!ventana) return 0;
    int nk = 0, n = 0;
    const bool *k = SDL_GetKeyboardState(&nk);
    for (int sc = 0; sc < nk && n < max; sc++) {
        if (!k[sc]) continue;
        const char *s = nombre_scancode((uint32_t)sc);
        if (!s) continue;
        bool repetida = false;  // ctrl izquierdo y derecho son "ctrl"
        for (int i = 0; i < n && !repetida; i++) repetida = strcmp(nombres[i], s) == 0;
        if (!repetida) nombres[n++] = s;
    }
    return n;
}

// De un punto de la ventana (en sus coordenadas) a píxeles del cuadro.
static void a_cuadro(float wx, float wy, float *x, float *y) {
    if (render) {
        SDL_RenderCoordinatesFromWindow(render, wx, wy, x, y);
        return;
    }
    // modo gpu: de la ventana a la zona del cuadro, a mano
    int zx, zy, zw, zh, tw, th, vw = 1, vh = 1;
    vt_gl_zona(&zx, &zy, &zw, &zh, &tw, &th);
    SDL_GetWindowSize(ventana, &vw, &vh);
    float kx = (float)tw / (float)(vw > 0 ? vw : 1), ky = (float)th / (float)(vh > 0 ? vh : 1);
    *x = (wx * kx - (float)zx) * (float)ancho / (float)(zw > 0 ? zw : 1);
    *y = (wy * ky - (float)zy) * (float)alto / (float)(zh > 0 ? zh : 1);
}

int vt_toques(VtToque *ts, int max) {
    if (!ventana) return 0;
    int vw = 1, vh = 1, n = 0;
    SDL_GetWindowSize(ventana, &vw, &vh);
    for (int i = 0; i < ndedos && n < max; i++) {
        float x, y;
        a_cuadro(dedos[i].x * (float)vw, dedos[i].y * (float)vh, &x, &y);
        ts[n++] = (VtToque){(int64_t)dedos[i].dedo, x, y};
    }
    return n;
}

void vt_raton(VtRaton *r) {
    memset(r, 0, sizeof *r);
    if (!ventana) return;
    float wx, wy, x, y, dx, dy;
    uint32_t b = SDL_GetMouseState(&wx, &wy);
    SDL_GetRelativeMouseState(&dx, &dy);
    a_cuadro(wx, wy, &x, &y);
    r->x = x;
    r->y = y;
    r->dx = dx;
    r->dy = dy;
    r->izquierdo = b & 1;
    r->medio = b & 2;
    r->derecho = b & 4;
    r->rueda = (int64_t)rueda;
    rueda -= (float)r->rueda;
}

void vt_capturar(bool si) {
    if (ventana) SDL_SetWindowRelativeMouseMode(ventana, si);
}

void vt_presentar(const int32_t *px) {
    if (!ventana) return;
    SDL_UpdateTexture(textura, NULL, px, ancho * 4);
    SDL_SetRenderDrawColor(render, 0, 0, 0, 255);
    SDL_RenderClear(render);  // las franjas del costado, si la ventana no tiene la misma forma
    SDL_RenderTexture(render, textura, NULL, NULL);
    SDL_RenderPresent(render);
}

// ---------------------------------------------------------------- modo gpu

void *vt_gl_funcion(const char *nombre) { return contexto_gl ? SDL_GL_GetProcAddress(nombre) : NULL; }

void vt_gl_zona(int *x, int *y, int *w, int *h, int *total_w, int *total_h) {
    int tw = ancho, th = alto;
    if (ventana) SDL_GetWindowSizeInPixels(ventana, &tw, &th);
    if (tw < 1) tw = 1;
    if (th < 1) th = 1;
    // El mayor rectángulo con la forma del cuadro que entra en la ventana, centrado.
    int zw = tw, zh = (int)((long long)tw * alto / ancho);
    if (zh > th) {
        zh = th;
        zw = (int)((long long)th * ancho / alto);
    }
    *x = (tw - zw) / 2;
    *y = (th - zh) / 2;
    *w = zw;
    *h = zh;
    *total_w = tw;
    *total_h = th;
}

void vt_gl_mostrar(void) {
    if (contexto_gl) SDL_GL_SwapWindow(ventana);
}

// ---------------------------------------------------------------- sonido
// Mono, reales de 32 bits a 44 100 Hz. Cada sonido va a uno de varios canales (un
// SDL_AudioStream conectado al dispositivo) y SDL los mezcla. Si todos suenan, se
// reemplaza el que tiene menos por sonar.

#define CANALES 16
static void *canales[CANALES];
static const EspecAudio ESPEC = {SDL_AUDIO_F32, 1, VT_HZ_SONIDO};

static bool abrir_audio(void) {
    if (dispositivo) return true;
    if (!lib && !cargar()) return false;
    SDL_SetHint("SDL_NO_SIGNAL_HANDLERS", "1");
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        snprintf(error, sizeof error, M("no se pudo iniciar el sonido: %s"), SDL_GetError());
        return false;
    }
    dispositivo = SDL_OpenAudioDevice(0xFFFFFFFFu, &ESPEC);  // el de salida por omisión
    if (!dispositivo) {
        snprintf(error, sizeof error, M("no se pudo abrir el dispositivo de sonido: %s"), SDL_GetError());
        return false;
    }
    for (int i = 0; i < CANALES; i++) {
        canales[i] = SDL_CreateAudioStream(&ESPEC, &ESPEC);
        if (!canales[i] || !SDL_BindAudioStream(dispositivo, canales[i])) {
            snprintf(error, sizeof error, M("no se pudo preparar el sonido: %s"), SDL_GetError());
            dispositivo = 0;
            return false;
        }
    }
    SDL_ResumeAudioDevice(dispositivo);
    return true;
}

bool vt_sonar(const float *muestras, int64_t n) {
    if (!abrir_audio()) return false;
    if (n <= 0) return true;
    if (n > (int64_t)1 << 28) {
        snprintf(error, sizeof error, "%s", M("el sonido es demasiado largo"));
        return false;
    }
    int mejor = 0, menos = -1;
    for (int i = 0; i < CANALES; i++) {
        int q = SDL_GetAudioStreamQueued(canales[i]);
        if (menos < 0 || q < menos) {
            menos = q;
            mejor = i;
        }
    }
    if (menos > 0) SDL_ClearAudioStream(canales[mejor]);
    if (!SDL_PutAudioStreamData(canales[mejor], muestras, (int)(n * 4))) {
        snprintf(error, sizeof error, M("no se pudo reproducir el sonido: %s"), SDL_GetError());
        return false;
    }
    return true;
}

void vt_callar(void) {
    if (!dispositivo) return;
    for (int i = 0; i < CANALES; i++) SDL_ClearAudioStream(canales[i]);
}

double vt_sonando(void) {
    if (!dispositivo) return 0;
    int mas = 0;
    for (int i = 0; i < CANALES; i++) {
        int q = SDL_GetAudioStreamQueued(canales[i]);
        if (q > mas) mas = q;
    }
    return mas / 4.0 / VT_HZ_SONIDO;
}

bool vt_cargar_wav(const char *ruta, float **muestras, int64_t *n) {
    *muestras = NULL;
    *n = 0;
    if (!lib && !cargar()) return false;
    EspecAudio esp;
    uint8_t *datos, *conv;
    uint32_t largo;
    int clargo;
    if (!SDL_LoadWAV(ruta, &esp, &datos, &largo)) {
        snprintf(error, sizeof error, M("no pude leer el sonido '%s': %s"), ruta, SDL_GetError());
        return false;
    }
    bool ok = SDL_ConvertAudioSamples(&esp, datos, (int)largo, &ESPEC, &conv, &clargo);
    SDL_free(datos);
    if (!ok) {
        snprintf(error, sizeof error, M("no pude convertir el sonido '%s': %s"), ruta, SDL_GetError());
        return false;
    }
    *muestras = (float *)conv;  // se libera con vt_liberar
    *n = clargo / 4;
    return true;
}

void vt_liberar(void *p) {
    if (p && SDL_free) SDL_free(p);
}
