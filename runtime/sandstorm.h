// sandstorm: la GPU del runtime de Duna (OpenGL 3.3).
//
// El programa no llama a funciones de dibujo: escribe datos. Gpu tiene las mallas,
// las texturas y los sombreadores; Dibujo, lo que se dibuja en este cuadro (una
// lista de trazos que se refieren a esos recursos por su posición); Passes, lo que
// se dibuja antes en texturas (render a textura: sombras, posprocesado, espejos). sandstorm sube
// a la GPU lo que cambió de Gpu y dibuja Dibujo; encima pone Pantalla, si el
// programa la escribe, como una capa con transparencia (para el HUD).
//
// Solo sabe de OpenGL: la ventana y el contexto los pone ventana.c.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Los tipos de Duna, con la misma forma en memoria (ver addSystem en src/sema.cpp).
typedef struct {
    const void *p;
    int64_t len;
} SsSlice;
typedef struct {
    const char *p;
    int64_t len;
} SsStr;
typedef struct {
    SsSlice datos;      // []f32: los vértices, uno tras otro
    SsSlice atributos;  // []int: cuántos f32 tiene cada atributo (location 0, 1, ...)
    SsSlice indices;    // []i32: triángulos; vacío = los vértices en orden
} SsMalla;
typedef struct {
    int64_t ancho, alto;
    SsSlice px;  // []i32 0xTTRRGGBB, fila por fila; TT = transparencia (0 = opaco)
    bool suave;  // filtrado lineal con mipmaps; si no, píxeles nítidos
} SsTextura;
typedef struct {
    SsStr vertices, pixeles;  // GLSL
    SsSlice uniformes;        // []string: en qué orden vienen los valores de cada trazo
} SsSombreador;
typedef struct {
    SsSlice mallas, texturas, sombreadores;
} SsRecursos;
typedef struct {
    int64_t sombreador, malla;
    SsSlice texturas;   // []int: unidad 0, 1... (uniform sampler2D textura0, textura1...)
    SsSlice valores;    // []f32: los uniformes, en el orden de Sombreador.uniformes
    int64_t mezcla;     // 0 opaco, 1 transparencia (alfa), 2 suma (luces, fuego)
    SsSlice copias;     // []f32: los datos de cada copia, una tras otra
    SsSlice por_copia;  // []int: cuántos f32 tiene cada atributo de una copia
                        // (location 8, 9...); vacío = una sola copia
    bool una_cara;      // dibuja solo las caras de frente (las que giran como el reloj)
} SsTrazo;
typedef struct {
    int32_t fondo;
    SsSlice trazos;
} SsLienzo;
// Una pasada dibuja en una textura (un destino: una Texture con px vacío) antes del
// cuadro; después los trazos la usan como cualquier otra textura.
typedef struct {
    int64_t destino;  // la textura en la que dibuja
    int32_t fondo;    // con su transparencia: el destino puede quedar transparente
    SsSlice trazos;
} SsPasada;

// Carga OpenGL. Después de abrir la ventana en modo gpu; ancho × alto es el
// tamaño de Pantalla.
bool ss_iniciar(int ancho, int alto, char *error, size_t n);
// Cambia el tamaño de Pantalla.
void ss_cambiar(int ancho, int alto);

// Sube a la GPU lo que cambió de los recursos. Un sombreador que no compila se
// informa por stderr y no dibuja nada; los errores de datos devuelven false.
bool ss_recursos(const SsRecursos *r, char *error, size_t n);

// Dibuja las pasadas (un []SsPasada; puede ser NULL), después el lienzo y, si capa
// no es NULL, Pantalla encima; y lo muestra.
bool ss_cuadro(const SsLienzo *l, const SsSlice *pasadas, const int32_t *capa, char *error, size_t n);
