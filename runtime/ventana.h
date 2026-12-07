// Ventana del runtime de Duna: lo único que el runtime necesita de la plataforma
// gráfica. duna_rt.c no sabe qué biblioteca hay detrás; ventana.c la implementa
// con SDL3, que carga al abrir la primera ventana (los programas sin ventana no
// dependen de ella).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Abre la ventana con un cuadro de ancho × alto píxeles (la ventana se puede
// agrandar; el cuadro se escala sin deformarse). Si falla, vt_error() dice por qué.
// Con gpu, la ventana tiene un contexto OpenGL 3.3 para sandstorm.c en vez del
// renderizador de SDL, y vt_presentar no se usa.
bool vt_abrir(const char *titulo, int ancho, int alto, bool gpu);
const char *vt_error(void);
bool vt_abierta(void);

// Atiende los eventos pendientes. Por cada tecla pulsada (también las repeticiones)
// llama a al_pulsar con su nombre. Devuelve false si el usuario cerró la ventana.
bool vt_eventos(void (*al_pulsar)(const char *nombre));

// Nombres de las teclas apretadas ahora, por posición (distribución de EE. UU.),
// sin repetir; devuelve cuántas escribió en nombres.
int vt_teclas(const char **nombres, int max);

typedef struct {
    double x, y;    // posición en píxeles del cuadro
    double dx, dy;  // movimiento desde la última llamada (en modo capturado, sin límite)
    bool izquierdo, derecho, medio;
    int64_t rueda;  // pasos de la rueda desde la última llamada (positivo: hacia arriba)
} VtRaton;
void vt_raton(VtRaton *r);

// Los dedos sobre una pantalla táctil: un número que no cambia mientras el dedo
// sigue apoyado y su posición en píxeles del cuadro. Devuelve cuántos escribió.
typedef struct {
    int64_t id;
    double x, y;
} VtToque;
int vt_toques(VtToque *ts, int max);

// Captura el ratón: se oculta y su movimiento no tiene límites (para mirar en 3D).
void vt_capturar(bool si);

// Muestra un cuadro de ancho × alto píxeles 0xRRGGBB. Espera la sincronía vertical
// del monitor si el sistema la ofrece.
void vt_presentar(const int32_t *px);

// Frecuencia del monitor en Hz (60 si no se sabe).
double vt_hz(void);

void vt_cerrar(void);

// ---- modo gpu: lo que sandstorm.c necesita de la ventana
void *vt_gl_funcion(const char *nombre);  // una función de OpenGL, o NULL
// La zona donde va el cuadro, en píxeles reales de la ventana (con franjas negras a
// los costados si la ventana no tiene la misma forma), y el tamaño total.
void vt_gl_zona(int *x, int *y, int *w, int *h, int *total_w, int *total_h);
void vt_gl_mostrar(void);  // muestra lo dibujado (espera la sincronía vertical)

// ---- sonido (también sin ventana): mono, reales de 32 bits a VT_HZ_SONIDO Hz
#define VT_HZ_SONIDO 44100
bool vt_sonar(const float *muestras, int64_t n);  // lo mezcla con lo que ya suena
void vt_callar(void);                             // corta todo lo que suena
double vt_sonando(void);                          // segundos que faltan del sonido más largo
// Lee un .wav y lo convierte a mono 44 100 Hz; *muestras se libera con vt_liberar.
bool vt_cargar_wav(const char *ruta, float **muestras, int64_t *n);
void vt_liberar(void *p);
