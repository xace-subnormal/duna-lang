// Ventana del runtime de Duna con SDL3 (ver ventana.h).
//
// SDL3 se carga al abrir la ventana (dlopen / LoadLibrary), así que ni compilar
// el runtime ni enlazar un programa necesita SDL: solo lo necesita, al ejecutarse,
// un programa que abre una ventana. Se declaran a mano las pocas funciones y
// estructuras que se usan; SDL3 mantiene estable su ABI dentro de la versión 3.
#define _GNU_SOURCE
#include "idioma.h"
#include "ventana.h"

#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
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

// Primero la SDL3 que viene junto al ejecutable (dunac dist la pone ahí); en Windows,
// LoadLibrary ya busca primero en la carpeta del programa.
static char error_junto[320];  // la copia junto al ejecutable está, pero no se pudo cargar: por qué
#ifdef __linux__
#include <unistd.h>
static void *abrir_junto(void) {
    char ruta[4096];
    ssize_t n = readlink("/proc/self/exe", ruta, sizeof ruta - 32);
    if (n <= 0) return NULL;
    ruta[n] = 0;
    char *b = strrchr(ruta, '/');
    if (!b) return NULL;
    strcpy(b + 1, LIBS[0]);
    void *l = abrir_lib(ruta);
    const char *por = l || access(ruta, F_OK) != 0 ? NULL : dlerror();
    if (por) snprintf(error_junto, sizeof error_junto, "%s", por);
    return l;
}
#else
static void *abrir_junto(void) { return NULL; }
#endif

// ---------------------------------------------------------------- lo que se usa de SDL3

enum {
    SDL_INIT_VIDEO = 0x20,
    SDL_INIT_AUDIO = 0x10,
    SDL_INIT_GAMEPAD = 0x2000,
    SDL_AUDIO_F32 = 0x8120,  // reales de 32 bits (little endian, como todas las plataformas de Duna)
    SDL_WINDOW_FULLSCREEN = 0x1,
    SDL_WINDOW_MINIMIZED = 0x40,
    SDL_WINDOW_INPUT_FOCUS = 0x200,
    SDL_WINDOW_RESIZABLE = 0x20,
    SDL_PIXELFORMAT_XRGB8888 = 0x16161804,
    SDL_TEXTUREACCESS_STREAMING = 1,
    SDL_SCALEMODE_NEAREST = 0,
    SDL_LOGICAL_PRESENTATION_LETTERBOX = 2,
    SDL_EVENT_QUIT = 0x100,
    SDL_EVENT_WINDOW_EXPOSED = 0x204,
    SDL_EVENT_WINDOW_RESIZED = 0x206,
    SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED = 0x207,
    SDL_EVENT_WINDOW_RESTORED = 0x20C,
    SDL_EVENT_KEY_DOWN = 0x300,
    SDL_EVENT_KEYMAP_CHANGED = 0x304,
    SDL_KMOD_NUM = 0x1000,
    SDL_EVENT_MOUSE_WHEEL = 0x403,
    SDL_EVENT_FINGER_DOWN = 0x700,
    SDL_EVENT_FINGER_UP = 0x701,
    SDL_EVENT_FINGER_MOTION = 0x702,
    SDL_EVENT_FINGER_CANCELED = 0x703,
    SDL_EVENT_GAMEPAD_ADDED = 0x653,
    SDL_EVENT_GAMEPAD_REMOVED = 0x654,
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

// SDL_VirtualJoystickDesc (para el mando virtual de las pruebas). version es su tamaño.
typedef struct {
    uint32_t version;
    uint16_t tipo, relleno, vendedor, producto, ejes, botones, bolas, sombreros, tactiles, sensores, relleno2[2];
    uint32_t mascara_botones, mascara_ejes;
    const char *nombre;
    const void *desc_tactiles, *desc_sensores;
    void *datos;
    void *funciones[8];  // Update, SetPlayerIndex, Rumble, RumbleTriggers, SetLED, SendEffect, SetSensorsEnabled, Cleanup
} DescVirtual;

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
    F(void, SDL_DestroyTexture, (void *))                                                  \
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
    F(bool, SDL_SetWindowFullscreen, (void *, bool))                                       \
    F(uint64_t, SDL_GetWindowFlags, (void *))                                              \
    F(float, SDL_GetWindowDisplayScale, (void *))                                          \
    F(uint32_t, SDL_GetDisplayForWindow, (void *))                                         \
    F(uint32_t, SDL_GetKeyFromScancode, (int, uint16_t, bool))                             \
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
    F(int, SDL_GetAudioStreamData, (void *, void *, int))                                  \
    F(uint64_t, SDL_GetTicksNS, (void))                                                    \
    F(int, SDL_GetAudioStreamQueued, (void *))                                             \
    F(bool, SDL_ClearAudioStream, (void *))                                                \
    F(bool, SDL_LoadWAV, (const char *, EspecAudio *, uint8_t **, uint32_t *))             \
    F(bool, SDL_ConvertAudioSamples,                                                       \
      (const EspecAudio *, const uint8_t *, int, const EspecAudio *, uint8_t **, int *))   \
    F(bool, SDL_SetAudioStreamGetCallback, (void *, void (*)(void *, void *, int, int), void *)) \
    F(bool, SDL_LockAudioStream, (void *))                                                 \
    F(bool, SDL_UnlockAudioStream, (void *))                                               \
    F(uint32_t *, SDL_GetGamepads, (int *))                                                \
    F(void *, SDL_OpenGamepad, (uint32_t))                                                 \
    F(void, SDL_CloseGamepad, (void *))                                                    \
    F(bool, SDL_GamepadConnected, (void *))                                                \
    F(const char *, SDL_GetGamepadName, (void *))                                          \
    F(int16_t, SDL_GetGamepadAxis, (void *, int))                                          \
    F(bool, SDL_GetGamepadButton, (void *, int))                                           \
    F(bool, SDL_RumbleGamepad, (void *, uint16_t, uint16_t, uint32_t))                     \
    F(uint32_t, SDL_AttachVirtualJoystick, (const DescVirtual *))                          \
    F(void *, SDL_OpenJoystick, (uint32_t))                                                \
    F(bool, SDL_SetJoystickVirtualAxis, (void *, int, int16_t))                            \
    F(bool, SDL_SetJoystickVirtualButton, (void *, int, bool))                             \
    F(void, SDL_UpdateGamepads, (void))                                                    \
    F(void, SDL_free, (void *))

#define DECLARAR(r, n, a) static r(*n) a;
FUNCIONES(DECLARAR)

static void *lib, *ventana, *render, *textura, *contexto_gl;
static uint32_t dispositivo;  // el de sonido (0: cerrado)
// Sin dispositivo (no hay tarjeta de sonido, o SDL no tiene un driver que sirva) el
// programa sigue sin sonido: se avisa una vez y el mezclador avanza con el reloj.
static bool mudo;
static uint64_t mudo_desde;  // el reloj (ns) hasta donde ya avanzó el mezclador mudo

#ifdef __ANDROID__
// El ejecutor de Android oculta su consola mientras hay una ventana (ver
// android/runner/main.cpp); en dunac por adb no existe.
__attribute__((weak)) void duna_android_ventana(int abierta);
static void avisar_ventana(int abierta) {
    if (duna_android_ventana) duna_android_ventana(abierta);
}
#else
static void avisar_ventana(int abierta) { (void)abierta; }
#endif
static int ancho, alto;
static double hz = 60.0;
static bool repintar;  // la ventana cambió de tamaño o se descubrió: hay que volver a dibujar
static bool teclado_nuevo;  // cambió la distribución del teclado (o se abrió la ventana)
// Lo que pidió fullscreen(): se aplica en el hilo principal (SDL lo exige), al abrir la
// ventana o al atender los eventos.
static atomic_bool completa, completa_pedida;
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
bool vt_repintar(void) {
    bool r = repintar;
    repintar = false;
    return r;
}

static void olvidar_mandos(void);
static bool buscar_mandos = true;  // se conectó o desconectó un mando
static void *mezclador;  // el SDL_AudioStream del mezclador (NULL: no se abrió)

static bool cargar(void) {
    lib = abrir_junto();
    for (int i = 0; LIBS[i] && !lib; i++) lib = abrir_lib(LIBS[i]);
    if (!lib && error_junto[0]) {
        snprintf(error, sizeof error,
                 M("no se pudo cargar la %s que está junto al programa: %s. Instala lo que falta, o el paquete SDL3 de tu distribución"),
                 LIBS[0], error_junto);
        return false;
    }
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
    uint64_t extra = completa ? SDL_WINDOW_FULLSCREEN : 0;
    completa_pedida = false;
    teclado_nuevo = true;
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
                                   extra | SDL_WINDOW_RESIZABLE | SDL_WINDOW_OPENGL | SDL_WINDOW_HIGH_PIXEL_DENSITY);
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
    ventana = SDL_CreateWindow(titulo, w * escala, h * escala, extra | SDL_WINDOW_RESIZABLE);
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
    mudo = false;
    olvidar_mandos();
    mezclador = NULL;
    if (habia) avisar_ventana(0);
}

// ---------------------------------------------------------------- teclas

static const char *const MODIFICADORES[] = {"shift", "ctrl", "alt"};

// El teclado numérico (scancodes 84 a 99): el nombre en Keys, y lo que llega a Key con
// Bloq Num y sin él.
static const struct {
    const char *nombre, *con_num, *sin_num;
} KP[16] = {
    {"kp_divide", "/", "/"},   {"kp_times", "*", "*"},    {"kp_minus", "-", "-"},  {"kp_plus", "+", "+"},
    {"kp_enter", "enter", "enter"}, {"kp_1", "1", "end"}, {"kp_2", "2", "down"},   {"kp_3", "3", "pagedown"},
    {"kp_4", "4", "left"},     {"kp_5", "5", NULL},       {"kp_6", "6", "right"},  {"kp_7", "7", "home"},
    {"kp_8", "8", "up"},       {"kp_9", "9", "pageup"},   {"kp_0", "0", "insert"}, {"kp_period", ".", "delete"}};

// Nombre de una tecla por su posición (SDL_Scancode), como los de Tecla en la terminal.
// shift, ctrl y alt llevan su lado: ver sin_lado.
static const char *nombre_scancode(uint32_t sc) {
    static const char *const letras[] = {"a", "b", "c", "d", "e", "f", "g", "h", "i", "j", "k", "l", "m",
                                         "n", "o", "p", "q", "r", "s", "t", "u", "v", "w", "x", "y", "z"};
    static const char *const digitos[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0"};
    static const char *const fs[] = {"f1", "f2", "f3", "f4", "f5", "f6", "f7", "f8", "f9", "f10", "f11", "f12"};
    if (sc >= 4 && sc <= 29) return letras[sc - 4];
    if (sc >= 30 && sc <= 39) return digitos[sc - 30];
    if (sc >= 58 && sc <= 69) return fs[sc - 58];
    if (sc >= 84 && sc <= 99) return KP[sc - 84].nombre;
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
        case 57: return "capslock";
        case 73: return "insert";
        case 74: return "home";
        case 75: return "pageup";
        case 76: return "delete";
        case 77: return "end";
        case 78: return "pagedown";
        case 79: return "right";
        case 80: return "left";
        case 81: return "down";
        case 82: return "up";
        case 83: return "numlock";
        case 100: return "<";  // la que los teclados ISO tienen al lado del shift izquierdo
        case 224: return "left_ctrl";
        case 225: return "left_shift";
        case 226: return "left_alt";
        case 228: return "right_ctrl";
        case 229: return "right_shift";
        case 230: return "right_alt";
        default: return NULL;
    }
}

// "shift" para "left_shift" y "right_shift" (y lo mismo con ctrl y alt), o NULL.
static const char *sin_lado(const char *n) {
    const char *r = strncmp(n, "left_", 5) == 0 ? n + 5 : strncmp(n, "right_", 6) == 0 ? n + 6 : NULL;
    if (!r) return NULL;
    // Siempre los mismos punteros: así se sabe si la lista de teclas cambió.
    for (int i = 0; i < 3; i++)
        if (strcmp(r, MODIFICADORES[i]) == 0) return MODIFICADORES[i];
    return NULL;
}

const char *vt_generica(const char *nombre) { return sin_lado(nombre); }

const char *vt_pulsacion(const char *nombre) {
    for (int i = 0; i < 16; i++)
        if (strcmp(KP[i].nombre, nombre) == 0) return KP[i].con_num;
    const char *g = sin_lado(nombre);
    return g ? g : nombre;
}

// Nombre de una pulsación: el carácter que escribe según la distribución del
// teclado (así "ñ" es "ñ"), o el nombre de la tecla especial.
static const char *nombre_pulsacion(uint32_t sc, uint32_t key, char *buf) {
    bool especial = (sc >= 40 && sc <= 44) || (sc >= 58 && sc != 100 && sc != 135 && sc != 137);  // <, y las de Brasil y Japón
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
    if (completa_pedida) SDL_SetWindowFullscreen(ventana, completa);
    completa_pedida = false;
    Evento e;
    bool sigue = true;
    while (SDL_PollEvent(&e)) {
        if (e.type == SDL_EVENT_QUIT) sigue = false;
        else if (e.type == SDL_EVENT_WINDOW_EXPOSED || e.type == SDL_EVENT_WINDOW_RESIZED ||
                 e.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED || e.type == SDL_EVENT_WINDOW_RESTORED)
            repintar = true;
        else if (e.type == SDL_EVENT_KEY_DOWN && al_pulsar) {
            // SDL_KeyboardEvent: ..., scancode (24), key (28), mod, raw, down, repeat
            uint32_t sc, key;
            memcpy(&sc, e.bytes + 24, 4);
            memcpy(&key, e.bytes + 28, 4);
            char buf[8];
            uint16_t mod;
            memcpy(&mod, e.bytes + 32, 2);
            // El teclado numérico escribe números o mueve, según Bloq Num.
            const char *n = sc >= 84 && sc <= 99 ? (mod & SDL_KMOD_NUM ? KP[sc - 84].con_num : KP[sc - 84].sin_num)
                                                 : nombre_pulsacion(sc, key, buf);
            if (n) al_pulsar(vt_pulsacion(n));
        } else if (e.type == SDL_EVENT_KEYMAP_CHANGED) {
            teclado_nuevo = true;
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
        } else if (e.type == SDL_EVENT_GAMEPAD_ADDED || e.type == SDL_EVENT_GAMEPAD_REMOVED) {
            buscar_mandos = true;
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
        const char *g = sin_lado(s);  // "shift" va siempre, y además el lado
        for (int i = 0; i < n && g; i++)
            if (nombres[i] == g) g = NULL;
        if (g) nombres[n++] = g;
        if (n < max) nombres[n++] = s;
    }
    return n;
}

bool vt_teclado_cambio(void) {
    bool r = teclado_nuevo;
    teclado_nuevo = false;
    return r;
}

int vt_nombres_teclas(VtNombreTecla *ns, int max) {
    if (!ventana) return 0;
    int n = 0;
    for (int i = 0; i < 3 && n < max; i++, n++) {
        ns[n].tecla = MODIFICADORES[i];
        snprintf(ns[n].nombre, sizeof ns[n].nombre, "%s", MODIFICADORES[i]);
    }
    for (int sc = 0; sc < 256 && n < max; sc++) {
        const char *s = nombre_scancode((uint32_t)sc);
        if (!s) continue;
        char buf[8];
        ns[n].tecla = s;
        // Como en Key: la que escribe algo, con lo que escribe sin shift.
        snprintf(ns[n].nombre, sizeof ns[n].nombre, "%s", nombre_pulsacion((uint32_t)sc, SDL_GetKeyFromScancode(sc, 0, true), buf));
        n++;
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

void vt_completa(bool si) {
    completa = si;
    completa_pedida = true;
}

void vt_estado(VtVentana *v) {
    memset(v, 0, sizeof *v);  // también el relleno: se compara con memcmp
    if (!ventana) return;
    int zx, zy, zw, zh, w, h;
    vt_gl_zona(&zx, &zy, &zw, &zh, &w, &h);
    uint64_t f = SDL_GetWindowFlags(ventana);
    v->ancho = w;
    v->alto = h;
    v->completa = f & SDL_WINDOW_FULLSCREEN;
    v->foco = f & SDL_WINDOW_INPUT_FOCUS;
    v->minimizada = f & SDL_WINDOW_MINIMIZED;
    float e = SDL_GetWindowDisplayScale(ventana);
    v->escala = e > 0 ? e : 1;
    v->cuadro_ancho = ancho;
    v->cuadro_alto = alto;
    v->zona_x = zx;
    v->zona_y = zy;
    v->zona_ancho = zw;
    v->zona_alto = zh;
    v->hz = hz;
    const ModoPantalla *m = SDL_GetDesktopDisplayMode(SDL_GetDisplayForWindow(ventana));
    if (!m) return;
    double d = m->densidad > 0 ? m->densidad : 1;
    v->pantalla_ancho = (int64_t)(m->w * d + 0.5);
    v->pantalla_alto = (int64_t)(m->h * d + 0.5);
    if (m->hz > 1.0f) v->hz = m->hz;
}

// ---------------------------------------------------------------- mandos
// SDL ubica los botones por posición: "a" es el de abajo (como en los mandos de
// Xbox), "b" el de la derecha, "x" el de la izquierda e "y" el de arriba. Las
// palancas dan de -32768 a 32767, con y positiva hacia abajo.

static const char *const BOTONES[VT_BOTONES] = {
    "a",          "b",          "x",           "y",    "back", "guide", "start", "left_stick",
    "right_stick", "left_shoulder", "right_shoulder", "up", "down", "left",  "right"};

typedef struct {
    uint32_t id;
    void *m;
} Mando;
static Mando mandos[VT_MANDOS];
static int nmandos;
static void *virtual;  // el SDL_Joystick del mando inventado (DUNA_VIRTUAL_PAD), o NULL
static int estado_mandos;  // 0 sin iniciar, 1 listos, 2 SDL no los puede usar

static void olvidar_mandos(void) {
    nmandos = 0;
    estado_mandos = 0;
    buscar_mandos = true;
    virtual = NULL;
}

static void revisar_mandos(void) {
    buscar_mandos = false;
    int k = 0;
    for (int i = 0; i < nmandos; i++)
        if (SDL_GamepadConnected(mandos[i].m)) mandos[k++] = mandos[i];
        else SDL_CloseGamepad(mandos[i].m);
    nmandos = k;
    int n = 0;
    uint32_t *ids = SDL_GetGamepads(&n);
    for (int i = 0; ids && i < n && nmandos < VT_MANDOS; i++) {
        bool ya = false;
        for (int j = 0; j < nmandos && !ya; j++) ya = mandos[j].id == ids[i];
        if (ya) continue;
        void *m = SDL_OpenGamepad(ids[i]);
        if (m) mandos[nmandos++] = (Mando){ids[i], m};
    }
    if (ids) SDL_free(ids);
}

static double eje(void *m, int k) {
    int v = SDL_GetGamepadAxis(m, k);
    return v < 0 ? v / 32768.0 : v / 32767.0;
}

// Para las pruebas: DUNA_VIRTUAL_PAD conecta un mando virtual de SDL. Son partes
// separadas por ';', cada una con hasta seis números (ix iy dx dy gi gd: las palancas,
// con y hacia arriba, y los gatillos) y nombres de botones. "20-60:0 1;80-82:a" mueve
// la palanca del cuadro 20 al 60 y aprieta a del 80 al 82; sin rango, vale siempre.
typedef struct {
    int64_t desde, hasta;
    double ejes[6];
    uint32_t botones;
} ParteVirtual;
static ParteVirtual *partes;
static int npartes;
static ParteVirtual virtual_antes;

static void leer_mando_virtual(const char *v) {
    char *todo = strdup(v);
    for (char *r = todo, *sig; r; r = sig) {
        sig = strchr(r, ';');
        if (sig) *sig++ = 0;
        long long a = 0, b = INT64_MAX;
        int usado = 0;
        if (sscanf(r, " %lld-%lld:%n", &a, &b, &usado) < 2 || usado == 0) a = 0, b = INT64_MAX, usado = 0;
        ParteVirtual p = {a, b, {0}, 0};
        int ne = 0;
        for (char *t = r + usado; *(t += strspn(t, " +"));) {
            size_t l = strcspn(t, " +");
            char c = t[l], *fin;
            t[l] = 0;
            double x = strtod(t, &fin);
            int k = 0;
            if (*fin == 0 && ne < 6) p.ejes[ne++] = x;
            else {
                while (k < VT_BOTONES && strcmp(BOTONES[k], t) != 0) k++;
                if (k < VT_BOTONES) p.botones |= 1u << k;
                else fprintf(stderr, M("DUNA_VIRTUAL_PAD: no entiendo '%s' (es desde-hasta:ix iy dx dy gi gd botón botón;...)\n"), t);
            }
            t[l] = c;
            t += l;
        }
        ParteVirtual *q = realloc(partes, (size_t)(npartes + 1) * sizeof *q);
        if (!q) break;
        partes = q;
        partes[npartes++] = p;
    }
    free(todo);
}

static void mando_virtual(void) {
    const char *v = getenv("DUNA_VIRTUAL_PAD");
    if (!v) return;
    DescVirtual d = {0};
    d.version = sizeof d;
    d.tipo = 1;  // SDL_JOYSTICK_TYPE_GAMEPAD
    d.ejes = 6;
    d.botones = VT_BOTONES;
    d.nombre = "Duna virtual";
    uint32_t id = SDL_AttachVirtualJoystick(&d);
    virtual = id ? SDL_OpenJoystick(id) : NULL;
    if (!virtual) {
        fprintf(stderr, "DUNA_VIRTUAL_PAD: %s\n", SDL_GetError());
        return;
    }
    leer_mando_virtual(v);
    virtual_antes.botones = ~0u;  // la primera vez, se escribe todo
}

// Deja el mando virtual como dicen las partes de este cuadro (lo que coincide se suma).
static void mover_virtual(int64_t cuadro) {
    if (!virtual) return;
    ParteVirtual p = {0};
    for (int i = 0; i < npartes; i++) {
        if (cuadro < partes[i].desde || cuadro > partes[i].hasta) continue;
        for (int k = 0; k < 6; k++) p.ejes[k] += partes[i].ejes[k];
        p.botones |= partes[i].botones;
    }
    if (memcmp(&p, &virtual_antes, sizeof p) == 0) return;
    virtual_antes = p;
    for (int k = 0; k < 6; k++) {
        double x = (k == 1 || k == 3) ? -p.ejes[k] : p.ejes[k];  // y de SDL: positiva hacia abajo
        if (k >= 4) x = x * 2 - 1;  // un gatillo virtual va de -32768 (suelto) a 32767
        x = x < -1 ? -1 : x > 1 ? 1 : x;
        SDL_SetJoystickVirtualAxis(virtual, k, (int16_t)(x < 0 ? x * 32768 : x * 32767));
    }
    for (int k = 0; k < VT_BOTONES; k++) SDL_SetJoystickVirtualButton(virtual, k, p.botones >> k & 1);
    SDL_UpdateGamepads();  // para que se lea en este mismo cuadro
}

int vt_mandos(VtMando *ms, int max, int64_t cuadro) {
    if (!ventana) return 0;
    if (estado_mandos == 0) {
        // El mando inventado vale aunque la ventana de la prueba no tenga el foco.
        if (getenv("DUNA_VIRTUAL_PAD")) SDL_SetHint("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS", "1");
        estado_mandos = SDL_InitSubSystem(SDL_INIT_GAMEPAD) ? 1 : 2;
        if (estado_mandos == 1) mando_virtual();
    }
    if (estado_mandos != 1) return 0;  // sin mandos no es un error
    if (buscar_mandos) revisar_mandos();
    mover_virtual(cuadro);
    int n = 0;
    for (int i = 0; i < nmandos && n < max; i++) {
        void *m = mandos[i].m;
        VtMando *o = &ms[n++];
        o->id = mandos[i].id;
        o->nombre = SDL_GetGamepadName(m);
        if (!o->nombre) o->nombre = "";
        o->ix = eje(m, 0);
        o->iy = 0.0 - eje(m, 1);  // 0.0 - x: sin -0
        o->dx = eje(m, 2);
        o->dy = 0.0 - eje(m, 3);
        o->gi = eje(m, 4);
        o->gd = eje(m, 5);
        o->nbotones = 0;
        for (int b = 0; b < VT_BOTONES; b++)
            if (SDL_GetGamepadButton(m, b)) o->botones[o->nbotones++] = BOTONES[b];
    }
    return n;
}

void vt_vibrar(int64_t id, double grave, double agudo, int64_t ms) {
    for (int i = 0; i < nmandos; i++) {
        if (mandos[i].id != id) continue;
        grave = grave < 0 ? 0 : grave > 1 ? 1 : grave;
        agudo = agudo < 0 ? 0 : agudo > 1 ? 1 : agudo;
        if (ms < 0) ms = 0;
        if (ms > 60000) ms = 60000;
        SDL_RumbleGamepad(mandos[i].m, (uint16_t)(grave * 65535), (uint16_t)(agudo * 65535), (uint32_t)ms);
    }
}

bool vt_cuadro(int w, int h) {
    if (!ventana) return true;
    if (render) {
        void *t = SDL_CreateTexture(render, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
        if (!t) {
            snprintf(error, sizeof error, "%s: %s", M("no se pudo crear la textura"), SDL_GetError());
            return false;
        }
        SDL_SetTextureScaleMode(t, SDL_SCALEMODE_NEAREST);
        SDL_DestroyTexture(textura);
        textura = t;
        SDL_SetRenderLogicalPresentation(render, w, h, SDL_LOGICAL_PRESENTATION_LETTERBOX);
    }
    ancho = w;
    alto = h;
    repintar = true;
    return true;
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
static bool mezclador_suena(void);

static bool abrir_audio(void) {
    if (dispositivo || mudo) return true;
    if (!lib && !cargar()) return false;
    SDL_SetHint("SDL_NO_SIGNAL_HANDLERS", "1");
    static const EspecAudio DOS = {SDL_AUDIO_F32, 2, VT_HZ_SONIDO};
    // El de salida por omisión, en estéreo (los canales mono se copian a los dos lados).
    if (SDL_InitSubSystem(SDL_INIT_AUDIO)) dispositivo = SDL_OpenAudioDevice(0xFFFFFFFFu, &DOS);
    if (!dispositivo) {
        fprintf(stderr, M("aviso: no hay dispositivo de sonido (%s); el programa sigue sin sonido\n"), SDL_GetError());
        mudo = true;
        mudo_desde = SDL_GetTicksNS();
        return true;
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
    if (n <= 0 || mudo) return true;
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
    if (mudo) return mezclador_suena() ? 0.05 : 0;
    if (!dispositivo) return 0;
    int mas = 0;
    for (int i = 0; i < CANALES; i++) {
        int q = SDL_GetAudioStreamQueued(canales[i]);
        if (q > mas) mas = q;
    }
    double t = mas / 4.0 / VT_HZ_SONIDO;
    return t > 0 ? t : mezclador_suena() ? 0.05 : 0;
}

// ---------------------------------------------------------------- mezclador
// Un SDL_AudioStream estéreo más, que SDL llena llamando a mezclar() desde su hilo
// de sonido con el lock del stream tomado; quien cambia las voces toma el mismo lock.
// Los cambios de volumen y balance se reparten a lo largo de cada pedazo, para que
// no hagan clic.

static const EspecAudio ESTEREO = {SDL_AUDIO_F32, 2, VT_HZ_SONIDO};

typedef struct {
    float *m;
    int64_t cuadros;
    int canales;
    double paso;  // hz / VT_HZ_SONIDO
    uint64_t hash;
} Son;
typedef struct {
    int64_t id, sonido;
    double pos;                 // en cuadros del sonido
    double volumen, balance, tono;
    float izq, der;             // la ganancia de cada lado con que terminó el pedazo anterior
    bool repetir, termino, viva;
} Voz;
typedef struct {
    float *m;
    int64_t cuadros;
    int canales;
    double paso;
} Parte;
typedef struct {
    int64_t id, ultima;
    double volumen, balance;
    float izq, der;
    Parte *cola;
    int ncola, capcola;
    double pos;  // en cuadros de la primera parte de la cola
    double sonados;  // segundos
    bool viva;
} Flujo;

static Son *sons;
static int64_t nsons;
static Voz *voces;
static int64_t nvoces, capvoces;
static Flujo *flujos;
static int64_t nflujos, capflujos;

static void ganancias(double volumen, double balance, float *izq, float *der) {
    if (balance < -1) balance = -1;
    if (balance > 1) balance = 1;
    *izq = (float)(volumen * (balance > 0 ? 1 - balance : 1));
    *der = (float)(volumen * (balance < 0 ? 1 + balance : 1));
}

// Suma el sonido de una voz a out (n cuadros estéreo).
static void mezclar_voz(Voz *v, float *out, int n) {
    if (v->termino || v->sonido < 0 || v->sonido >= nsons) return;
    const Son *s = &sons[v->sonido];
    float i1, d1;
    ganancias(v->volumen, v->balance, &i1, &d1);
    float i0 = v->izq, d0 = v->der;
    v->izq = i1;
    v->der = d1;
    double tono = (v->tono > 0 ? v->tono : 0) * s->paso;
    if (s->cuadros == 0) {
        v->termino = !v->repetir;
        return;
    }
    for (int k = 0; k < n; k++) {
        if (v->pos >= (double)s->cuadros) {
            if (!v->repetir) {
                v->termino = true;
                return;
            }
            v->pos = fmod(v->pos, (double)s->cuadros);
        }
        int64_t a = (int64_t)v->pos, b = a + 1;
        if (b >= s->cuadros) b = v->repetir ? 0 : a;
        float f = (float)(v->pos - (double)a), t = (float)k / (float)n;
        float gi = i0 + (i1 - i0) * t, gd = d0 + (d1 - d0) * t, l, r;
        if (s->canales == 1) l = r = s->m[a] + (s->m[b] - s->m[a]) * f;
        else {
            l = s->m[2 * a] + (s->m[2 * b] - s->m[2 * a]) * f;
            r = s->m[2 * a + 1] + (s->m[2 * b + 1] - s->m[2 * a + 1]) * f;
        }
        out[2 * k] += l * gi;
        out[2 * k + 1] += r * gd;
        v->pos += tono;
    }
}

// La muestra del canal c (0 izquierda, 1 derecha) en el cuadro k de una parte.
static float muestra(const Parte *p, int64_t k, int c) { return p->canales == 1 ? p->m[k] : p->m[2 * k + c]; }

static void mezclar_flujo(Flujo *fl, float *out, int n) {
    float i1, d1;
    ganancias(fl->volumen, fl->balance, &i1, &d1);
    float i0 = fl->izq, d0 = fl->der;
    fl->izq = i1;
    fl->der = d1;
    for (int k = 0; k < n && fl->ncola > 0; k++) {
        Parte *p = &fl->cola[0];
        int64_t a = (int64_t)fl->pos;
        float f = (float)(fl->pos - (double)a), t = (float)k / (float)n, l, r;
        // La muestra siguiente puede estar en la parte que sigue.
        const Parte *q = p;
        int64_t b = a + 1;
        if (b >= p->cuadros) {
            if (fl->ncola > 1) q = &fl->cola[1], b = 0;
            else b = a;
        }
        l = muestra(p, a, 0) + (muestra(q, b, 0) - muestra(p, a, 0)) * f;
        r = muestra(p, a, 1) + (muestra(q, b, 1) - muestra(p, a, 1)) * f;
        out[2 * k] += l * (i0 + (i1 - i0) * t);
        out[2 * k + 1] += r * (d0 + (d1 - d0) * t);
        fl->pos += p->paso;
        fl->sonados += 1.0 / VT_HZ_SONIDO;
        if (fl->pos >= (double)p->cuadros) {
            fl->pos -= (double)p->cuadros;
            free(p->m);
            memmove(fl->cola, fl->cola + 1, (size_t)(fl->ncola - 1) * sizeof *fl->cola);
            fl->ncola--;
            if (fl->ncola > 0 && fl->pos >= (double)fl->cola[0].cuadros) fl->pos = 0;
        }
    }
}

static void mezclar(void *u, void *stream, int adicional, int total) {
    (void)u;
    (void)total;
    float buf[2 * 512];
    for (int falta = adicional / 8; falta > 0;) {
        int n = falta < 512 ? falta : 512;
        memset(buf, 0, (size_t)n * 8);
        for (int64_t i = 0; i < nvoces; i++) mezclar_voz(&voces[i], buf, n);
        for (int64_t i = 0; i < nflujos; i++) mezclar_flujo(&flujos[i], buf, n);
        SDL_PutAudioStreamData(stream, buf, n * 8);
        falta -= n;
    }
}

static bool abrir_mezclador(void) {
    if (mezclador) return true;
    if (!abrir_audio()) return false;
    mezclador = SDL_CreateAudioStream(&ESTEREO, &ESTEREO);
    if (!mezclador || !SDL_SetAudioStreamGetCallback(mezclador, mezclar, NULL) ||
        (!mudo && !SDL_BindAudioStream(dispositivo, mezclador))) {
        snprintf(error, sizeof error, M("no se pudo preparar el sonido: %s"), SDL_GetError());
        mezclador = NULL;
        return false;
    }
    return true;
}

// Sin dispositivo, pide al mezclador lo que habría sonado desde la última vez y lo
// descarta: así las voces terminan y los flujos se consumen a su ritmo.
static void avanzar_mudo(void) {
    if (!mudo || !mezclador) return;
    static float basura[2 * 4096];
    SDL_LockAudioStream(mezclador);  // el lock de SDL admite tomarlo de nuevo (lo toma mezclar)
    uint64_t ahora = SDL_GetTicksNS();
    int64_t cuadros = (int64_t)((double)(ahora - mudo_desde) * VT_HZ_SONIDO / 1e9);
    if (cuadros > 0) {
        mudo_desde += (uint64_t)((double)cuadros * 1e9 / VT_HZ_SONIDO);
        if (cuadros > VT_HZ_SONIDO) cuadros = VT_HZ_SONIDO;  // tras una pausa larga no se pone al día
        while (cuadros > 0) {
            int n = cuadros < 4096 ? (int)cuadros : 4096;
            SDL_GetAudioStreamData(mezclador, basura, n * 8);
            cuadros -= n;
        }
    }
    SDL_UnlockAudioStream(mezclador);
}

static uint64_t hash_muestras(const float *m, int64_t n, int canales) {
    uint64_t h = 1469598103934665603ull ^ (uint64_t)canales;
    const unsigned char *b = (const unsigned char *)m;
    for (int64_t i = 0; i < n * 4; i++) h = (h ^ b[i]) * 1099511628211ull;
    return h ^ (uint64_t)n << 1;
}

static bool canales_ok(int64_t canales, int64_t n, int64_t hz, const char *que, int64_t i) {
    if (hz < 1000 || hz > 384000) {
        snprintf(error, sizeof error, M("%s %lld: rate es %lld, pero debe estar entre 1000 y 384000"), que,
                 (long long)i, (long long)hz);
        return false;
    }
    if (canales == 1 || canales == 2) {
        if (n % canales == 0) return true;
        snprintf(error, sizeof error, M("%s %lld: %lld muestras no es un número par, y tiene 2 canales"), que,
                 (long long)i, (long long)n);
        return false;
    }
    snprintf(error, sizeof error, M("%s %lld: channels es %lld, pero debe ser 1 o 2"), que, (long long)i,
             (long long)canales);
    return false;
}

bool vt_mezcla_sonidos(const VtSonido *ss, int64_t n) {
    for (int64_t i = 0; i < n; i++)
        if (!canales_ok(ss[i].canales, ss[i].n, ss[i].hz, M("el sonido"), i)) return false;
    if (n == 0 && nsons == 0) return true;
    if (!abrir_mezclador()) return false;
    // Los que no cambiaron se conservan; los demás se copian.
    Son *nuevos = calloc((size_t)(n ? n : 1), sizeof *nuevos);
    bool *usado = calloc((size_t)(nsons ? nsons : 1), 1);
    if (!nuevos || !usado) {
        snprintf(error, sizeof error, "%s", M("no hay memoria para los sonidos"));
        free(nuevos);
        free(usado);
        return false;
    }
    for (int64_t i = 0; i < n; i++) {
        uint64_t h = hash_muestras(ss[i].muestras, ss[i].n, ss[i].canales) ^ (uint64_t)ss[i].hz * 0x9E3779B97F4A7C15ull;
        int64_t j = -1;
        if (i < nsons && !usado[i] && sons[i].hash == h) j = i;
        for (int64_t k = 0; k < nsons && j < 0; k++)
            if (!usado[k] && sons[k].hash == h) j = k;
        if (j >= 0) {
            usado[j] = true;
            nuevos[i] = sons[j];
            continue;
        }
        float *m = malloc((size_t)(ss[i].n ? ss[i].n : 1) * 4);
        if (!m) {
            snprintf(error, sizeof error, "%s", M("no hay memoria para los sonidos"));
            for (int64_t k = 0; k < i; k++) {
                bool propio = true;
                for (int64_t q = 0; q < nsons && propio; q++) propio = nuevos[k].m != sons[q].m;
                if (propio) free(nuevos[k].m);
            }
            free(nuevos);
            free(usado);
            return false;
        }
        if (ss[i].n) memcpy(m, ss[i].muestras, (size_t)ss[i].n * 4);
        nuevos[i] = (Son){m, ss[i].n / ss[i].canales, ss[i].canales, (double)ss[i].hz / VT_HZ_SONIDO, h};
    }
    SDL_LockAudioStream(mezclador);
    Son *viejos = sons;
    int64_t nviejos = nsons;
    sons = nuevos;
    nsons = n;
    SDL_UnlockAudioStream(mezclador);
    for (int64_t k = 0; k < nviejos; k++)
        if (!usado[k]) free(viejos[k].m);
    free(viejos);
    free(usado);
    return true;
}

static bool crecer(void **p, int64_t *cap, int64_t n, size_t tam) {
    if (n <= *cap) return true;
    int64_t c = *cap ? *cap : 8;
    while (c < n) c *= 2;
    void *q = realloc(*p, (size_t)c * tam);
    if (!q) return false;
    *p = q;
    *cap = c;
    return true;
}

bool vt_mezcla(const VtVoz *vs, int64_t nv, const VtFlujo *fs, int64_t nf) {
    for (int64_t i = 0; i < nf; i++)
        if (fs[i].n && !canales_ok(fs[i].canales, fs[i].n, fs[i].hz, M("el flujo"), i)) return false;
    if (nv == 0 && nf == 0 && nvoces == 0 && nflujos == 0) return true;
    if (!abrir_mezclador()) return false;
    avanzar_mudo();
    // Las partes nuevas se copian antes de tomar el lock.
    float **copias = calloc((size_t)(nf ? nf : 1), sizeof *copias);
    if (!copias) goto sin_memoria;
    SDL_LockAudioStream(mezclador);
    for (int64_t i = 0; i < nf; i++) {
        int64_t ultima = INT64_MIN;
        for (int64_t k = 0; k < nflujos; k++)
            if (flujos[k].id == fs[i].id) ultima = flujos[k].ultima;
        if (fs[i].parte > ultima && fs[i].n > 0) copias[i] = (float *)1;  // marca: hay que copiarla
    }
    SDL_UnlockAudioStream(mezclador);
    for (int64_t i = 0; i < nf; i++) {
        if (!copias[i]) continue;
        copias[i] = malloc((size_t)fs[i].n * 4);
        if (!copias[i]) {
            for (int64_t k = 0; k < i; k++)
                if (copias[k]) free(copias[k]);
            free(copias);
            goto sin_memoria;
        }
        memcpy(copias[i], fs[i].muestras, (size_t)fs[i].n * 4);
    }
    SDL_LockAudioStream(mezclador);
    bool ok = crecer((void **)&voces, &capvoces, nvoces + nv, sizeof *voces) &&
              crecer((void **)&flujos, &capflujos, nflujos + nf, sizeof *flujos);
    for (int64_t k = 0; k < nvoces; k++) voces[k].viva = false;
    for (int64_t k = 0; k < nflujos; k++) flujos[k].viva = false;
    for (int64_t i = 0; ok && i < nv; i++) {
        const VtVoz *v = &vs[i];
        int64_t k = 0;
        while (k < nvoces && (voces[k].id != v->id || voces[k].viva)) k++;
        float izq, der;
        ganancias(v->volumen, v->balance, &izq, &der);
        if (k == nvoces) voces[nvoces++] = (Voz){.id = v->id, .izq = izq, .der = der};
        Voz *o = &voces[k];
        o->sonido = v->sonido;
        o->volumen = v->volumen;
        o->balance = v->balance;
        o->tono = v->tono;
        o->repetir = v->repetir;
        o->viva = true;
    }
    for (int64_t i = 0; ok && i < nf; i++) {
        const VtFlujo *f = &fs[i];
        int64_t k = 0;
        while (k < nflujos && (flujos[k].id != f->id || flujos[k].viva)) k++;
        float izq, der;
        ganancias(f->volumen, f->balance, &izq, &der);
        if (k == nflujos) flujos[nflujos++] = (Flujo){.id = f->id, .ultima = INT64_MIN, .izq = izq, .der = der};
        Flujo *o = &flujos[k];
        o->volumen = f->volumen;
        o->balance = f->balance;
        o->viva = true;
        if (copias[i] && f->parte > o->ultima) {
            int64_t cap = o->capcola;
            if (!crecer((void **)&o->cola, &cap, o->ncola + 1, sizeof *o->cola)) {
                ok = false;
                break;
            }
            o->capcola = (int)cap;
            o->cola[o->ncola++] = (Parte){copias[i], f->n / f->canales, f->canales, (double)f->hz / VT_HZ_SONIDO};
            o->ultima = f->parte;
            copias[i] = NULL;
        }
    }
    // Las que el programa ya no nombra se callan.
    int64_t k = 0;
    for (int64_t i = 0; i < nvoces; i++)
        if (voces[i].viva || !ok) voces[k++] = voces[i];
    nvoces = k;
    k = 0;
    for (int64_t i = 0; i < nflujos; i++) {
        if (flujos[i].viva || !ok) flujos[k++] = flujos[i];
        else {
            for (int q = 0; q < flujos[i].ncola; q++) free(flujos[i].cola[q].m);
            free(flujos[i].cola);
        }
    }
    nflujos = k;
    SDL_UnlockAudioStream(mezclador);
    for (int64_t i = 0; i < nf; i++)
        if (copias[i]) free(copias[i]);
    free(copias);
    if (ok) return true;
sin_memoria:
    snprintf(error, sizeof error, "%s", M("no hay memoria para los sonidos"));
    return false;
}

int64_t vt_mezcla_estado(VtSonando *out, int64_t max) {
    if (!mezclador) return 0;
    avanzar_mudo();
    int64_t n = 0;
    SDL_LockAudioStream(mezclador);
    for (int64_t i = 0; i < nvoces && n < max; i++) {
        const Voz *v = &voces[i];
        double resta = 0;
        double hz = v->sonido >= 0 && v->sonido < nsons ? sons[v->sonido].paso * VT_HZ_SONIDO : VT_HZ_SONIDO;
        if (!v->termino && v->sonido >= 0 && v->sonido < nsons && v->tono > 0)
            resta = ((double)sons[v->sonido].cuadros - v->pos) / v->tono / hz;
        out[n++] = (VtSonando){v->id, v->pos / hz, resta > 0 ? resta : 0, v->termino};
    }
    for (int64_t i = 0; i < nflujos && n < max; i++) {
        const Flujo *f = &flujos[i];
        double q = 0;
        for (int k = 0; k < f->ncola; k++)
            q += ((double)f->cola[k].cuadros - (k == 0 ? f->pos : 0)) / (f->cola[k].paso * VT_HZ_SONIDO);
        out[n++] = (VtSonando){f->id, f->sonados, q, f->ncola == 0};
    }
    SDL_UnlockAudioStream(mezclador);
    return n;
}

// Si el mezclador tiene algo que suena (para que el programa no termine).
static bool mezclador_suena(void) {
    if (!mezclador) return false;
    avanzar_mudo();
    bool si = false;
    SDL_LockAudioStream(mezclador);
    for (int64_t i = 0; i < nvoces && !si; i++)
        si = !voces[i].termino && voces[i].sonido >= 0 && voces[i].sonido < nsons;
    for (int64_t i = 0; i < nflujos && !si; i++) si = flujos[i].ncola > 0;
    SDL_UnlockAudioStream(mezclador);
    return si;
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
