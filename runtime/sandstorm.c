// sandstorm: la GPU del runtime de Duna, con OpenGL 3.3 (ver sandstorm.h).
//
// Las funciones de OpenGL se piden por nombre a la ventana (SDL_GL_GetProcAddress),
// así que no hay que enlazar nada: igual que SDL3, OpenGL solo hace falta al abrir
// una ventana en modo gpu.
#include "sandstorm.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "idioma.h"
#include "salida_jit.h"
#include "ventana.h"

#if defined(_WIN32) && !defined(_WIN64)
#define APIENTRY __stdcall
#else
#define APIENTRY
#endif

typedef unsigned int GLuint;
typedef unsigned int GLenum;
typedef int GLint;
typedef int GLsizei;
typedef float GLfloat;
typedef unsigned char GLboolean;
typedef ptrdiff_t GLsizeiptr;
typedef ptrdiff_t GLintptr;
typedef char GLchar;

enum {
    GL_DEPTH_BUFFER_BIT = 0x0100,
    GL_COLOR_BUFFER_BIT = 0x4000,
    GL_TRIANGLES = 0x0004,
    GL_LESS = 0x0201,
    GL_SRC_ALPHA = 0x0302,
    GL_ONE_MINUS_SRC_ALPHA = 0x0303,
    GL_DEPTH_TEST = 0x0B71,
    GL_CULL_FACE = 0x0B44,
    GL_BACK = 0x0405,
    GL_CW = 0x0900,
    GL_CCW = 0x0901,
    GL_BLEND = 0x0BE2,
    GL_SCISSOR_TEST = 0x0C11,
    GL_UNPACK_ALIGNMENT = 0x0CF5,
    GL_PACK_ALIGNMENT = 0x0D05,
    GL_TEXTURE_2D = 0x0DE1,
    GL_UNSIGNED_BYTE = 0x1401,
    GL_INT = 0x1404,
    GL_UNSIGNED_INT = 0x1405,
    GL_FLOAT = 0x1406,
    GL_RGBA = 0x1908,
    GL_NEAREST = 0x2600,
    GL_LINEAR = 0x2601,
    GL_LINEAR_MIPMAP_LINEAR = 0x2703,
    GL_TEXTURE_MAG_FILTER = 0x2800,
    GL_TEXTURE_MIN_FILTER = 0x2801,
    GL_TEXTURE_WRAP_S = 0x2802,
    GL_TEXTURE_WRAP_T = 0x2803,
    GL_REPEAT = 0x2901,
    GL_RGBA8 = 0x8058,
    GL_BGRA = 0x80E1,
    GL_CLAMP_TO_EDGE = 0x812F,
    GL_UNSIGNED_INT_8_8_8_8_REV = 0x8367,
    GL_TEXTURE0 = 0x84C0,
    GL_ARRAY_BUFFER = 0x8892,
    GL_ELEMENT_ARRAY_BUFFER = 0x8893,
    GL_STATIC_DRAW = 0x88E4,
    GL_STREAM_DRAW = 0x88E0,
    GL_ONE = 1,
    GL_ZERO = 0,
    GL_FRAGMENT_SHADER = 0x8B30,
    GL_VERTEX_SHADER = 0x8B31,
    GL_FLOAT_VEC2 = 0x8B50,
    GL_FLOAT_VEC3 = 0x8B51,
    GL_FLOAT_VEC4 = 0x8B52,
    GL_FLOAT_MAT2 = 0x8B5A,
    GL_FLOAT_MAT3 = 0x8B5B,
    GL_FLOAT_MAT4 = 0x8B5C,
    GL_SAMPLER_2D = 0x8B5E,
    GL_COMPILE_STATUS = 0x8B81,
    GL_LINK_STATUS = 0x8B82,
    GL_INFO_LOG_LENGTH = 0x8B84,
    GL_ACTIVE_UNIFORMS = 0x8B86,
    GL_UNIFORM_BUFFER = 0x8A11,
    GL_UNIFORM_BLOCK_DATA_SIZE = 0x8A40,
    GL_DEPTH_COMPONENT24 = 0x81A6,
    GL_FRAMEBUFFER_COMPLETE = 0x8CD5,
    GL_COLOR_ATTACHMENT0 = 0x8CE0,
    GL_DEPTH_ATTACHMENT = 0x8D00,
    GL_FRAMEBUFFER = 0x8D40,
    GL_RENDERBUFFER = 0x8D41,
};
#define GL_INVALID_INDEX 0xFFFFFFFFu

#define FUNCIONES_GL(F)                                                                           \
    F(void, glViewport, (GLint, GLint, GLsizei, GLsizei))                                         \
    F(void, glScissor, (GLint, GLint, GLsizei, GLsizei))                                          \
    F(void, glClearColor, (GLfloat, GLfloat, GLfloat, GLfloat))                                   \
    F(void, glClear, (GLenum))                                                                    \
    F(void, glEnable, (GLenum))                                                                   \
    F(void, glDisable, (GLenum))                                                                  \
    F(void, glDepthFunc, (GLenum))                                                                \
    F(void, glBlendFunc, (GLenum, GLenum))                                                        \
    F(void, glBlendFuncSeparate, (GLenum, GLenum, GLenum, GLenum))                                \
    F(void, glPixelStorei, (GLenum, GLint))                                                       \
    F(void, glReadPixels, (GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *))               \
    F(GLuint, glCreateShader, (GLenum))                                                           \
    F(void, glShaderSource, (GLuint, GLsizei, const GLchar *const *, const GLint *))              \
    F(void, glCompileShader, (GLuint))                                                            \
    F(void, glGetShaderiv, (GLuint, GLenum, GLint *))                                             \
    F(void, glGetShaderInfoLog, (GLuint, GLsizei, GLsizei *, GLchar *))                           \
    F(void, glDeleteShader, (GLuint))                                                             \
    F(GLuint, glCreateProgram, (void))                                                            \
    F(void, glAttachShader, (GLuint, GLuint))                                                     \
    F(void, glLinkProgram, (GLuint))                                                              \
    F(void, glGetProgramiv, (GLuint, GLenum, GLint *))                                            \
    F(void, glGetProgramInfoLog, (GLuint, GLsizei, GLsizei *, GLchar *))                          \
    F(void, glDeleteProgram, (GLuint))                                                            \
    F(void, glUseProgram, (GLuint))                                                               \
    F(void, glGetActiveUniform, (GLuint, GLuint, GLsizei, GLsizei *, GLint *, GLenum *, GLchar *)) \
    F(GLint, glGetUniformLocation, (GLuint, const GLchar *))                                      \
    F(void, glUniform1i, (GLint, GLint))                                                          \
    F(void, glUniform1iv, (GLint, GLsizei, const GLint *))                                        \
    F(void, glUniform1fv, (GLint, GLsizei, const GLfloat *))                                      \
    F(void, glUniform2fv, (GLint, GLsizei, const GLfloat *))                                      \
    F(void, glUniform3fv, (GLint, GLsizei, const GLfloat *))                                      \
    F(void, glUniform4fv, (GLint, GLsizei, const GLfloat *))                                      \
    F(void, glUniformMatrix2fv, (GLint, GLsizei, GLboolean, const GLfloat *))                     \
    F(void, glUniformMatrix3fv, (GLint, GLsizei, GLboolean, const GLfloat *))                     \
    F(void, glUniformMatrix4fv, (GLint, GLsizei, GLboolean, const GLfloat *))                     \
    F(void, glGenBuffers, (GLsizei, GLuint *))                                                    \
    F(void, glDeleteBuffers, (GLsizei, const GLuint *))                                           \
    F(void, glBindBuffer, (GLenum, GLuint))                                                       \
    F(void, glBufferData, (GLenum, GLsizeiptr, const void *, GLenum))                             \
    F(void, glBufferSubData, (GLenum, GLintptr, GLsizeiptr, const void *))                        \
    F(GLuint, glGetUniformBlockIndex, (GLuint, const GLchar *))                                   \
    F(void, glGetActiveUniformBlockiv, (GLuint, GLuint, GLenum, GLint *))                         \
    F(void, glUniformBlockBinding, (GLuint, GLuint, GLuint))                                      \
    F(void, glBindBufferBase, (GLenum, GLuint, GLuint))                                           \
    F(void, glGenVertexArrays, (GLsizei, GLuint *))                                               \
    F(void, glDeleteVertexArrays, (GLsizei, const GLuint *))                                      \
    F(void, glBindVertexArray, (GLuint))                                                          \
    F(void, glVertexAttribPointer, (GLuint, GLint, GLenum, GLboolean, GLsizei, const void *))     \
    F(void, glEnableVertexAttribArray, (GLuint))                                                  \
    F(void, glDisableVertexAttribArray, (GLuint))                                                 \
    F(void, glVertexAttribDivisor, (GLuint, GLuint))                                              \
    F(void, glDrawArraysInstanced, (GLenum, GLint, GLsizei, GLsizei))                             \
    F(void, glDrawElementsInstanced, (GLenum, GLsizei, GLenum, const void *, GLsizei))            \
    F(void, glDepthMask, (GLboolean))                                                             \
    F(void, glCullFace, (GLenum))                                                                 \
    F(void, glFrontFace, (GLenum))                                                                \
    F(void, glDrawArrays, (GLenum, GLint, GLsizei))                                               \
    F(void, glDrawElements, (GLenum, GLsizei, GLenum, const void *))                              \
    F(void, glGenTextures, (GLsizei, GLuint *))                                                   \
    F(void, glDeleteTextures, (GLsizei, const GLuint *))                                          \
    F(void, glBindTexture, (GLenum, GLuint))                                                      \
    F(void, glActiveTexture, (GLenum))                                                            \
    F(void, glTexImage2D, (GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *)) \
    F(void, glTexSubImage2D, (GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void *)) \
    F(void, glTexParameteri, (GLenum, GLenum, GLint))                                             \
    F(void, glGenerateMipmap, (GLenum))                                                           \
    F(void, glGenFramebuffers, (GLsizei, GLuint *))                                               \
    F(void, glDeleteFramebuffers, (GLsizei, const GLuint *))                                      \
    F(void, glBindFramebuffer, (GLenum, GLuint))                                                  \
    F(void, glFramebufferTexture2D, (GLenum, GLenum, GLenum, GLuint, GLint))                      \
    F(GLenum, glCheckFramebufferStatus, (GLenum))                                                 \
    F(void, glGenRenderbuffers, (GLsizei, GLuint *))                                              \
    F(void, glDeleteRenderbuffers, (GLsizei, const GLuint *))                                     \
    F(void, glBindRenderbuffer, (GLenum, GLuint))                                                 \
    F(void, glRenderbufferStorage, (GLenum, GLenum, GLsizei, GLsizei))                            \
    F(void, glFramebufferRenderbuffer, (GLenum, GLenum, GLenum, GLuint))

#define DECLARAR_GL(r, n, a) static r(APIENTRY *n) a;
FUNCIONES_GL(DECLARAR_GL)

static int ancho, alto;  // de Pantalla
static bool listo;

// ---------------------------------------------------------------- utilidades

static uint64_t hash_bytes(uint64_t h, const void *p, size_t n) {
    const unsigned char *b = p;
    for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 1099511628211ull;
    return h;
}
static uint64_t hash_slice(uint64_t h, SsSlice s, size_t elem) {
    h = hash_bytes(h, &s.len, sizeof s.len);
    return hash_bytes(h, s.p, (size_t)s.len * elem);
}
#define HASH0 14695981039346656037ull

static void *buffer_temporal(size_t n) {
    static void *p;
    static size_t cap;
    if (n > cap) {
        free(p);
        cap = n * 2;
        p = malloc(cap);
        if (!p) {
            fprintf(stderr, M("sandstorm: sin memoria\n"));
            exit(1);
        }
    }
    return p;
}

// Los colores de Duna son 0xTTRRGGBB con TT = transparencia; OpenGL quiere
// opacidad. Se invierte el byte alto en una copia.
// En OpenGL ES (Android y WebGL 2) no hay GL_BGRA: los píxeles se suben como RGBA, con el
// rojo y el azul intercambiados en la misma pasada que invierte la opacidad.
#if defined(__ANDROID__) || defined(__wasm__)
#define SS_GLES 1
#define FORMATO_PX GL_RGBA
#define TIPO_PX GL_UNSIGNED_BYTE
#define VERSION_GLSL "#version 300 es\nprecision highp float;\nprecision highp int;\n"
#else
#define SS_GLES 0
#define FORMATO_PX GL_BGRA
#define TIPO_PX GL_UNSIGNED_INT_8_8_8_8_REV
#define VERSION_GLSL "#version 330 core\n"
#endif

static const uint32_t *a_opacidad(const int32_t *px, int64_t n) {
    uint32_t *o = buffer_temporal((size_t)n * 4);
    for (int64_t i = 0; i < n; i++) {
        uint32_t v = (uint32_t)px[i] ^ 0xFF000000u;
        if (SS_GLES) v = (v & 0xFF00FF00u) | (v >> 16 & 0xFFu) | (v & 0xFFu) << 16;
        o[i] = v;
    }
    return o;
}

// ---------------------------------------------------------------- sombreadores

typedef struct {
    GLint lugar;
    GLenum tipo;
    GLint cuantos;  // elementos del arreglo (1 si no es arreglo)
    int floats;     // cuántos valores consume del trazo
    GLuint buf;     // un bloque de uniformes (tipo GL_UNIFORM_BUFFER): su buffer; lugar es su punto de enlace
} Uniforme;

typedef struct {
    uint64_t hash;
    GLuint prog;  // 0 si no compiló
    Uniforme *us;
    int nus, floats;
    GLint volteo;  // el uniforme duna_flip_y (ver compilar)
} Prog;

static Prog *progs;
static int64_t nprogs;

static int floats_de(GLenum t) {
    switch (t) {
        case GL_FLOAT: case GL_INT: return 1;
        case GL_FLOAT_VEC2: return 2;
        case GL_FLOAT_VEC3: return 3;
        case GL_FLOAT_VEC4: case GL_FLOAT_MAT2: return 4;
        case GL_FLOAT_MAT3: return 9;
        case GL_FLOAT_MAT4: return 16;
        default: return 0;
    }
}

// Al dibujar en un destino (una textura), OpenGL pone la primera fila abajo; las
// texturas de Duna la tienen arriba. Para que un destino se vea como cualquier otra
// textura, el sombreador de vértices del programa se envuelve: su main pasa a
// llamarse duna_main_, y el main nuevo da vuelta la y cuando duna_flip_y es -1.
static const char *ENVOLTURA_ANTES = "#define main duna_main_\n";
static const char *ENVOLTURA_DESPUES =
    "\n#undef main\n"
    "uniform float duna_flip_y;\n"
    "void main() { duna_main_(); gl_Position.y *= duna_flip_y; }\n";

static GLuint compilar(GLenum tipo, SsStr src, int64_t cual, const char *que, bool envolver) {
    // Si el texto no dice su versión, es GLSL 3.30. En OpenGL ES, un "#version 330"
    // se cambia por "#version 300 es" con precisión alta: el lenguaje es casi el mismo.
    bool con_version = src.len >= 8 && memcmp(src.p, "#version", 8) == 0;
    const char *version = VERSION_GLSL;
    GLint largo_version = (GLint)strlen(VERSION_GLSL);
    const char *cuerpo = src.p;
    GLint largo = (GLint)src.len;
    if (con_version) {  // la línea #version va primero; el resto, después de la envoltura
        const char *fin = memchr(src.p, '\n', (size_t)src.len);
        largo = fin ? (GLint)(src.p + src.len - (fin + 1)) : 0;
        cuerpo = fin ? fin + 1 : src.p + src.len;
        if (!(SS_GLES && src.len >= 12 && memcmp(src.p, "#version 330", 12) == 0)) {
            version = src.p;
            largo_version = (GLint)(cuerpo - src.p);
        }
    }
    const char *partes[4] = {version, envolver ? ENVOLTURA_ANTES : "", cuerpo, envolver ? ENVOLTURA_DESPUES : ""};
    GLint largos[4] = {largo_version, (GLint)strlen(partes[1]), largo, (GLint)strlen(partes[3])};
    GLuint s = glCreateShader(tipo);
    glShaderSource(s, 4, partes, largos);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2000] = "";
        glGetShaderInfoLog(s, sizeof log, NULL, log);
        fprintf(stderr, M("error en tiempo de ejecución: el sombreador %lld no compila (%s):\n%s\n"), (long long)cual, que,
                log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

static void borrar_bufs(Prog *p) {
    for (int i = 0; p->us && i < p->nus; i++)
        if (p->us[i].buf) glDeleteBuffers(1, &p->us[i].buf);
}

static void borrar_prog(Prog *p) {
    if (p->prog) glDeleteProgram(p->prog);
    borrar_bufs(p);
    free(p->us);
    memset(p, 0, sizeof *p);
}

static void armar_prog(Prog *p, const SsSombreador *s, int64_t cual) {
    // cual < 0: la capa de Pantalla, que se dibuja solo en la ventana.
    GLuint v = compilar(GL_VERTEX_SHADER, s->vertices, cual, "vertices", cual >= 0);
    GLuint f = v ? compilar(GL_FRAGMENT_SHADER, s->pixeles, cual, "pixeles", false) : 0;
    if (!f) {
        if (v) glDeleteShader(v);
        return;
    }
    GLuint pr = glCreateProgram();
    glAttachShader(pr, v);
    glAttachShader(pr, f);
    glLinkProgram(pr);
    glDeleteShader(v);
    glDeleteShader(f);
    GLint ok = 0;
    glGetProgramiv(pr, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2000] = "";
        glGetProgramInfoLog(pr, sizeof log, NULL, log);
        fprintf(stderr, M("error en tiempo de ejecución: el sombreador %lld no enlaza:\n%s\n"), (long long)cual, log);
        glDeleteProgram(pr);
        return;
    }
    // Los uniformes, en el orden que pide el programa. Su tipo sale del sombreador.
    const SsStr *nombres = s->uniformes.p;
    p->nus = (int)s->uniformes.len;
    p->us = calloc((size_t)p->nus + 1, sizeof *p->us);
    GLint nactivos = 0, nbloques = 0;
    glGetProgramiv(pr, GL_ACTIVE_UNIFORMS, &nactivos);
    for (int i = 0; i < p->nus; i++) {
        char nombre[128];
        snprintf(nombre, sizeof nombre, "%.*s", (int)(nombres[i].len < 120 ? nombres[i].len : 120), nombres[i].p);
        Uniforme *u = &p->us[i];
        u->lugar = -1;
        for (GLint k = 0; k < nactivos && u->lugar < 0; k++) {
            char n[128];
            GLsizei largo = 0;
            GLint tam = 0;
            GLenum tipo = 0;
            glGetActiveUniform(pr, (GLuint)k, sizeof n, &largo, &tam, &tipo, n);
            char *corchete = strchr(n, '[');  // "luces[0]" es el arreglo "luces"
            if (corchete) *corchete = 0;
            if (strcmp(n, nombre) == 0) {
                u->lugar = glGetUniformLocation(pr, nombre);
                u->tipo = tipo;
                u->cuantos = tam;
                u->floats = floats_de(tipo) * tam;
            }
        }
        // Un bloque de uniformes (uniform Nombre { ... }): un buffer propio, con los
        // valores en el orden de std140.
        GLuint bloque = u->lugar < 0 ? glGetUniformBlockIndex(pr, nombre) : GL_INVALID_INDEX;
        if (bloque != GL_INVALID_INDEX) {
            GLint tam = 0;
            glGetActiveUniformBlockiv(pr, bloque, GL_UNIFORM_BLOCK_DATA_SIZE, &tam);
            u->lugar = nbloques++;
            glUniformBlockBinding(pr, bloque, (GLuint)u->lugar);
            glGenBuffers(1, &u->buf);
            glBindBuffer(GL_UNIFORM_BUFFER, u->buf);
            glBufferData(GL_UNIFORM_BUFFER, tam, NULL, GL_STREAM_DRAW);
            u->tipo = GL_UNIFORM_BUFFER;
            u->cuantos = 1;
            u->floats = tam / 4;
        }
        if (u->lugar < 0 || u->floats == 0) {
            fprintf(stderr,
                    M("error en tiempo de ejecución: el sombreador %lld no tiene el uniforme '%s' (o no lo usa, y OpenGL lo quitó; o no es float, int, vec o mat)\n"),
                    (long long)cual, nombre);
            glDeleteProgram(pr);
            borrar_bufs(p);
            free(p->us);
            p->us = NULL;
            p->nus = 0;
            return;
        }
        p->floats += u->floats;
    }
    // Las texturas: textura0 en la unidad 0, textura1 en la 1...
    glUseProgram(pr);
    for (int k = 0; k < 8; k++) {
        char n[16];
        snprintf(n, sizeof n, "texture%d", k);
        GLint l = glGetUniformLocation(pr, n);
        if (l >= 0) glUniform1i(l, k);
    }
    p->volteo = glGetUniformLocation(pr, "duna_flip_y");
    p->prog = pr;
}

// n: cuántos valores trae el trazo (en un bloque puede ser menos que u->floats).
static void poner_uniforme(const Uniforme *u, const float *v, int n) {
    switch (u->tipo) {
        case GL_UNIFORM_BUFFER:
            glBindBuffer(GL_UNIFORM_BUFFER, u->buf);
            glBufferData(GL_UNIFORM_BUFFER, (GLsizeiptr)u->floats * 4, NULL, GL_STREAM_DRAW);  // el anterior queda para la GPU
            if (n > 0) glBufferSubData(GL_UNIFORM_BUFFER, 0, (GLsizeiptr)n * 4, v);
            glBindBufferBase(GL_UNIFORM_BUFFER, (GLuint)u->lugar, u->buf);
            break;
        case GL_FLOAT: glUniform1fv(u->lugar, u->cuantos, v); break;
        case GL_FLOAT_VEC2: glUniform2fv(u->lugar, u->cuantos, v); break;
        case GL_FLOAT_VEC3: glUniform3fv(u->lugar, u->cuantos, v); break;
        case GL_FLOAT_VEC4: glUniform4fv(u->lugar, u->cuantos, v); break;
        case GL_FLOAT_MAT2: glUniformMatrix2fv(u->lugar, u->cuantos, 0, v); break;
        case GL_FLOAT_MAT3: glUniformMatrix3fv(u->lugar, u->cuantos, 0, v); break;
        case GL_FLOAT_MAT4: glUniformMatrix4fv(u->lugar, u->cuantos, 0, v); break;
        case GL_INT: {
            GLint is[64];
            int n = u->cuantos < 64 ? u->cuantos : 64;
            for (int i = 0; i < n; i++) is[i] = (GLint)v[i];
            glUniform1iv(u->lugar, n, is);
            break;
        }
    }
}

// ---------------------------------------------------------------- mallas y texturas

typedef struct {
    uint64_t hash;
    GLuint vao, vbo, ebo;
    int64_t vertices, indices;
} Malla;

typedef struct {
    uint64_t hash;
    GLuint tex;
    GLuint fbo, prof;  // si es un destino: dónde dibuja la GPU y su profundidad
    int ancho, alto;
    bool suave;
} Tex;

// Los atributos de una malla van en location 0 a 7; los de cada copia, desde la 8.
enum { PRIMERA_COPIA = 8, MAX_COPIA = 8 };

static Malla *mallas;
static int64_t nmallas;
static Tex *texs;
static int64_t ntexs;

static void borrar_malla(Malla *m) {
    if (m->vao) glDeleteVertexArrays(1, &m->vao);
    if (m->vbo) glDeleteBuffers(1, &m->vbo);
    if (m->ebo) glDeleteBuffers(1, &m->ebo);
    memset(m, 0, sizeof *m);
}

static bool armar_malla(Malla *m, const SsMalla *s, int64_t cual, char *error, size_t n) {
    const int64_t *ats = s->atributos.p;
    int64_t paso = 0;
    if (s->atributos.len == 0 || s->atributos.len > PRIMERA_COPIA) {
        snprintf(error, n, M("la malla %lld necesita entre 1 y 8 atributos (tiene %lld)"), (long long)cual,
                 (long long)s->atributos.len);
        return false;
    }
    for (int64_t i = 0; i < s->atributos.len; i++) {
        if (ats[i] < 1 || ats[i] > 4) {
            snprintf(error, n, M("la malla %lld: cada atributo tiene de 1 a 4 valores (el %lld tiene %lld)"),
                     (long long)cual, (long long)i, (long long)ats[i]);
            return false;
        }
        paso += ats[i];
    }
    if (s->datos.len % paso != 0) {
        snprintf(error, n, M("la malla %lld tiene %lld valores, que no es múltiplo de %lld (los valores de un vértice)"),
                 (long long)cual, (long long)s->datos.len, (long long)paso);
        return false;
    }
    int64_t nv = s->datos.len / paso;
    const int32_t *is = s->indices.p;
    for (int64_t i = 0; i < s->indices.len; i++)
        if (is[i] < 0 || is[i] >= nv) {
            snprintf(error, n, M("la malla %lld: el índice %lld es %d, pero hay %lld vértices"), (long long)cual,
                     (long long)i, is[i], (long long)nv);
            return false;
        }
    glGenVertexArrays(1, &m->vao);
    glBindVertexArray(m->vao);
    glGenBuffers(1, &m->vbo);
    glBindBuffer(GL_ARRAY_BUFFER, m->vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(s->datos.len * 4), s->datos.p, GL_STATIC_DRAW);
    int64_t desde = 0;
    for (int64_t i = 0; i < s->atributos.len; i++) {
        glEnableVertexAttribArray((GLuint)i);
        glVertexAttribPointer((GLuint)i, (GLint)ats[i], GL_FLOAT, 0, (GLsizei)(paso * 4), (const void *)(desde * 4));
        desde += ats[i];
    }
    if (s->indices.len > 0) {
        glGenBuffers(1, &m->ebo);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m->ebo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)(s->indices.len * 4), s->indices.p, GL_STATIC_DRAW);
    }
    glBindVertexArray(0);
    m->vertices = nv;
    m->indices = s->indices.len;
    return true;
}

static void borrar_textura(Tex *t) {
    if (t->tex) glDeleteTextures(1, &t->tex);
    if (t->fbo) glDeleteFramebuffers(1, &t->fbo);
    if (t->prof) glDeleteRenderbuffers(1, &t->prof);
    memset(t, 0, sizeof *t);
}

// Una textura sin píxeles es un destino: empieza transparente y la GPU dibuja en
// ella con una pasada (Passes).
static bool armar_destino(Tex *t, const SsTextura *s, int64_t cual, char *error, size_t n) {
    glGenTextures(1, &t->tex);
    glBindTexture(GL_TEXTURE_2D, t->tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)s->ancho, (GLsizei)s->alto, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, s->suave ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, s->suave ? GL_LINEAR : GL_NEAREST);
    if (s->suave) glGenerateMipmap(GL_TEXTURE_2D);
    glGenRenderbuffers(1, &t->prof);
    glBindRenderbuffer(GL_RENDERBUFFER, t->prof);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, (GLsizei)s->ancho, (GLsizei)s->alto);
    glGenFramebuffers(1, &t->fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, t->fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t->tex, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, t->prof);
    bool ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    if (ok) {
        glDisable(GL_SCISSOR_TEST);
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (!ok) {
        snprintf(error, n, M("la GPU no puede dibujar en la textura %lld (de %lld × %lld)"), (long long)cual,
                 (long long)s->ancho, (long long)s->alto);
        return false;
    }
    t->ancho = (int)s->ancho;
    t->alto = (int)s->alto;
    t->suave = s->suave;
    return true;
}

static bool armar_textura(Tex *t, const SsTextura *s, int64_t cual, char *error, size_t n) {
    bool destino = s->px.len == 0;
    if (s->ancho <= 0 || s->alto <= 0 || s->ancho > 16384 || s->alto > 16384 ||
        (!destino && s->px.len != s->ancho * s->alto)) {
        snprintf(error, n, M("la textura %lld es de %lld × %lld, pero tiene %lld píxeles"), (long long)cual,
                 (long long)s->ancho, (long long)s->alto, (long long)s->px.len);
        return false;
    }
    if (destino) return armar_destino(t, s, cual, error, n);
    glGenTextures(1, &t->tex);
    glBindTexture(GL_TEXTURE_2D, t->tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)s->ancho, (GLsizei)s->alto, 0, FORMATO_PX, TIPO_PX,
                 a_opacidad(s->px.p, s->px.len));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    if (s->suave) {
        glGenerateMipmap(GL_TEXTURE_2D);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    } else {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    }
    return true;
}

// Agranda una tabla de cache a n elementos (los nuevos, en cero).
static void *agrandar(void *p, int64_t *cap, int64_t n, size_t elem) {
    if (n <= *cap) return p;
    p = realloc(p, (size_t)n * elem);
    memset((char *)p + (size_t)*cap * elem, 0, (size_t)(n - *cap) * elem);
    *cap = n;
    return p;
}

// ---------------------------------------------------------------- capa (Pantalla)

static GLuint capa_prog, capa_tex, vao_vacio, vbo_copias;

static const char *CAPA_VERTICES =
    "#version 330 core\n"
    "out vec2 uv;\n"
    "void main() {\n"
    "    vec2 p = vec2(float((gl_VertexID & 1) << 2) - 1.0, float((gl_VertexID & 2) << 1) - 1.0);\n"
    "    uv = vec2((p.x + 1.0) * 0.5, (1.0 - p.y) * 0.5);\n"
    "    gl_Position = vec4(p, 0.0, 1.0);\n"
    "}\n";
static const char *CAPA_PIXELES =
    "#version 330 core\n"
    "in vec2 uv;\n"
    "out vec4 color;\n"
    "uniform sampler2D textura0;\n"
    "void main() { color = texture(textura0, uv); }\n";

// ---------------------------------------------------------------- captura

// DUNA_CAPTURE=archivo.ppm guarda el último cuadro al terminar (para pruebas).
static const char *captura;
static unsigned char *captura_px;
static int captura_w, captura_h;

static void guardar_captura(void) {
    if (!captura_px) return;
    FILE *f = fopen(captura, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", captura_w, captura_h);
    for (int y = captura_h - 1; y >= 0; y--)  // OpenGL lee de abajo hacia arriba
        for (int x = 0; x < captura_w; x++) fwrite(captura_px + ((size_t)y * captura_w + x) * 4, 1, 3, f);
    fclose(f);
}

// ---------------------------------------------------------------- lo público

bool ss_iniciar(int w, int h, char *error, size_t n) {
#define CARGAR_GL(r, nombre, a)                                                                        \
    if (!(*(void **)&nombre = vt_gl_funcion(#nombre))) {                                               \
        snprintf(error, n, M("OpenGL no tiene %s (hace falta la versión 3.3)"), #nombre);                \
        return false;                                                                                  \
    }
    FUNCIONES_GL(CARGAR_GL)
    ancho = w;
    alto = h;
    SsSombreador s = {{CAPA_VERTICES, (int64_t)strlen(CAPA_VERTICES)},
                      {CAPA_PIXELES, (int64_t)strlen(CAPA_PIXELES)},
                      {NULL, 0}};
    Prog p = {0};
    armar_prog(&p, &s, -1);
    if (!p.prog) {
        snprintf(error, n, M("no se pudo preparar la capa de Pantalla"));
        return false;
    }
    capa_prog = p.prog;
    free(p.us);
    glGenTextures(1, &capa_tex);
    glBindTexture(GL_TEXTURE_2D, capa_tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, FORMATO_PX, TIPO_PX, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glGenVertexArrays(1, &vao_vacio);
    glGenBuffers(1, &vbo_copias);
    // Las coordenadas de Duna (las de tres) tienen z hacia adelante: una cara de
    // frente gira en la pantalla como el reloj.
    glFrontFace(GL_CW);
    glCullFace(GL_BACK);
    captura = getenv("DUNA_CAPTURE");
    if (captura && *captura) atexit(guardar_captura);
    else captura = NULL;
    listo = true;
    return true;
}

void ss_cambiar(int w, int h) {
    if (!listo) return;
    ancho = w;
    alto = h;
    glBindTexture(GL_TEXTURE_2D, capa_tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, FORMATO_PX, TIPO_PX, NULL);
}

bool ss_recursos(const SsRecursos *r, char *error, size_t n) {
    if (!listo) return true;
    // Mallas
    const SsMalla *ms = r->mallas.p;
    for (int64_t i = r->mallas.len; i < nmallas; i++) borrar_malla(&mallas[i]);
    int64_t cap = nmallas;
    mallas = agrandar(mallas, &cap, r->mallas.len, sizeof *mallas);
    nmallas = r->mallas.len;
    for (int64_t i = 0; i < nmallas; i++) {
        uint64_t h = hash_slice(hash_slice(hash_slice(HASH0, ms[i].datos, 4), ms[i].atributos, 8), ms[i].indices, 4);
        if (mallas[i].hash == h && mallas[i].vao) continue;
        borrar_malla(&mallas[i]);
        if (!armar_malla(&mallas[i], &ms[i], i, error, n)) return false;
        mallas[i].hash = h;
    }
    // Texturas
    const SsTextura *ts = r->texturas.p;
    for (int64_t i = r->texturas.len; i < ntexs; i++) borrar_textura(&texs[i]);
    cap = ntexs;
    texs = agrandar(texs, &cap, r->texturas.len, sizeof *texs);
    ntexs = r->texturas.len;
    for (int64_t i = 0; i < ntexs; i++) {
        uint64_t h = hash_bytes(hash_slice(HASH0, ts[i].px, 4), &ts[i].ancho, 16);
        h = hash_bytes(h, &ts[i].suave, 1);
        if (texs[i].hash == h && texs[i].tex) continue;
        borrar_textura(&texs[i]);
        if (!armar_textura(&texs[i], &ts[i], i, error, n)) return false;
        texs[i].hash = h;
    }
    // Sombreadores
    const SsSombreador *ss = r->sombreadores.p;
    for (int64_t i = r->sombreadores.len; i < nprogs; i++) borrar_prog(&progs[i]);
    cap = nprogs;
    progs = agrandar(progs, &cap, r->sombreadores.len, sizeof *progs);
    nprogs = r->sombreadores.len;
    for (int64_t i = 0; i < nprogs; i++) {
        uint64_t h = hash_bytes(HASH0, ss[i].vertices.p, (size_t)ss[i].vertices.len);
        h = hash_bytes(h, "|", 1);
        h = hash_bytes(h, ss[i].pixeles.p, (size_t)ss[i].pixeles.len);
        const SsStr *us = ss[i].uniformes.p;
        for (int64_t k = 0; k < ss[i].uniformes.len; k++) h = hash_bytes(hash_bytes(h, ",", 1), us[k].p, (size_t)us[k].len);
        if (progs[i].hash == h) continue;  // también si no compiló: no se repite el error
        borrar_prog(&progs[i]);
        armar_prog(&progs[i], &ss[i], i);
        progs[i].hash = h;
    }
    return true;
}

// destino: la textura en la que se dibuja, o -1 si es la ventana.
static bool dibujar_trazo(const SsTrazo *t, int64_t i, int64_t destino, char *error, size_t n) {
    if (t->sombreador < 0 || t->sombreador >= nprogs) {
        snprintf(error, n, M("el trazo %lld usa el sombreador %lld, pero Gpu tiene %lld"), (long long)i,
                 (long long)t->sombreador, (long long)nprogs);
        return false;
    }
    if (t->malla < 0 || t->malla >= nmallas) {
        snprintf(error, n, M("el trazo %lld usa la malla %lld, pero Gpu tiene %lld"), (long long)i, (long long)t->malla,
                 (long long)nmallas);
        return false;
    }
    if (t->mezcla < 0 || t->mezcla > 2) {
        snprintf(error, n, M("el trazo %lld tiene mezcla %lld: puede ser 0 (opaco), 1 (transparencia) o 2 (suma)"),
                 (long long)i, (long long)t->mezcla);
        return false;
    }
    Prog *p = &progs[t->sombreador];
    if (!p->prog) return true;  // no compiló: ya se dijo por qué
    // Si el último uniforme es un bloque, puede recibir menos valores (el resto
    // queda sin definir): así un esqueleto manda solo las articulaciones que tiene.
    const Uniforme *ult = p->nus > 0 ? &p->us[p->nus - 1] : NULL;
    int64_t minimo = ult && ult->tipo == GL_UNIFORM_BUFFER ? p->floats - ult->floats : p->floats;
    if (t->valores.len < minimo || t->valores.len > p->floats) {
        snprintf(error, n, M("el trazo %lld da %lld valores, pero el sombreador %lld espera %d"), (long long)i,
                 (long long)t->valores.len, (long long)t->sombreador, p->floats);
        return false;
    }
    if (t->texturas.len > 8) {
        snprintf(error, n, M("el trazo %lld usa %lld texturas; el máximo es 8"), (long long)i, (long long)t->texturas.len);
        return false;
    }
    // Las copias: cuántas hay y cómo se reparten sus valores en atributos.
    const int64_t *pc = t->por_copia.p;
    int64_t paso = 0, copias = 1;
    if (t->por_copia.len > MAX_COPIA) {
        snprintf(error, n, M("el trazo %lld tiene %lld atributos por copia; el máximo es %d"), (long long)i,
                 (long long)t->por_copia.len, MAX_COPIA);
        return false;
    }
    for (int64_t k = 0; k < t->por_copia.len; k++) {
        if (pc[k] < 1 || pc[k] > 4) {
            snprintf(error, n, M("el trazo %lld: cada atributo de una copia tiene de 1 a 4 valores (el %lld tiene %lld)"),
                     (long long)i, (long long)k, (long long)pc[k]);
            return false;
        }
        paso += pc[k];
    }
    if (paso == 0 && t->copias.len > 0) {
        snprintf(error, n, M("el trazo %lld tiene copias pero no dice su forma (por_copia está vacío)"), (long long)i);
        return false;
    }
    if (paso > 0) {
        if (t->copias.len % paso != 0) {
            snprintf(error, n, M("el trazo %lld tiene %lld valores de copias, que no es múltiplo de %lld"), (long long)i,
                     (long long)t->copias.len, (long long)paso);
            return false;
        }
        copias = t->copias.len / paso;
        if (copias == 0) return true;  // cero copias: nada que dibujar
    }
    glUseProgram(p->prog);
    const int64_t *tx = t->texturas.p;
    for (int64_t k = 0; k < t->texturas.len; k++) {
        if (tx[k] < 0 || tx[k] >= ntexs) {
            snprintf(error, n, M("el trazo %lld usa la textura %lld, pero Gpu tiene %lld"), (long long)i, (long long)tx[k],
                     (long long)ntexs);
            return false;
        }
        if (tx[k] == destino) {
            snprintf(error, n, M("el trazo %lld usa la textura %lld, que es en la que está dibujando"), (long long)i,
                     (long long)tx[k]);
            return false;
        }
        glActiveTexture(GL_TEXTURE0 + (GLenum)k);
        glBindTexture(GL_TEXTURE_2D, texs[tx[k]].tex);
    }
    if (p->volteo >= 0) {
        GLfloat y = destino >= 0 ? -1.0f : 1.0f;
        glUniform1fv(p->volteo, 1, &y);
    }
    const float *v = t->valores.p;
    const float *fin = v + t->valores.len;
    for (int k = 0; k < p->nus; k++) {
        int quedan = (int)(fin - v);
        poner_uniforme(&p->us[k], v, quedan < p->us[k].floats ? quedan : p->us[k].floats);
        v += p->us[k].floats;
    }
    if (t->una_cara) glEnable(GL_CULL_FACE);
    else glDisable(GL_CULL_FACE);
    // La opacidad que queda (importa en un destino, que después se usa como textura):
    // la transparencia la suma como "over"; la suma de luz no la cambia.
    if (t->mezcla == 1) glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    else if (t->mezcla == 2) glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ZERO, GL_ONE);
    Malla *m = &mallas[t->malla];
    glBindVertexArray(m->vao);
    if (paso > 0) {
        glBindBuffer(GL_ARRAY_BUFFER, vbo_copias);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(t->copias.len * 4), t->copias.p, GL_STREAM_DRAW);
        int64_t desde = 0;
        for (int64_t k = 0; k < t->por_copia.len; k++) {
            GLuint lugar = (GLuint)(PRIMERA_COPIA + k);
            glEnableVertexAttribArray(lugar);
            glVertexAttribPointer(lugar, (GLint)pc[k], GL_FLOAT, 0, (GLsizei)(paso * 4), (const void *)(desde * 4));
            glVertexAttribDivisor(lugar, 1);
            desde += pc[k];
        }
    }
    if (m->indices > 0) glDrawElementsInstanced(GL_TRIANGLES, (GLsizei)m->indices, GL_UNSIGNED_INT, 0, (GLsizei)copias);
    else glDrawArraysInstanced(GL_TRIANGLES, 0, (GLsizei)m->vertices, (GLsizei)copias);
    for (int64_t k = 0; k < t->por_copia.len; k++) {  // la malla queda como estaba
        glVertexAttribDivisor((GLuint)(PRIMERA_COPIA + k), 0);
        glDisableVertexAttribArray((GLuint)(PRIMERA_COPIA + k));
    }
    return true;
}

// Primero lo opaco; después lo transparente, en el orden de la lista, sin escribir
// la profundidad (así no tapa lo que está detrás y se dibuja después).
static bool dibujar_trazos(SsSlice trazos, int64_t destino, char *error, size_t n) {
    const SsTrazo *trs = trazos.p;
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    // En un destino la y va al revés (ver compilar), y con ella el giro de las caras.
    glFrontFace(destino >= 0 ? GL_CCW : GL_CW);
    bool ok = true;
    for (int pasada = 0; pasada < 2 && ok; pasada++) {
        if (pasada == 0) {
            glDisable(GL_BLEND);
            glDepthMask(1);
        } else {
            glEnable(GL_BLEND);
            glDepthMask(0);
        }
        for (int64_t i = 0; i < trazos.len && ok; i++)
            if ((trs[i].mezcla != 0) == (pasada == 1)) ok = dibujar_trazo(&trs[i], i, destino, error, n);
    }
    glDepthMask(1);
    glDisable(GL_CULL_FACE);
    glFrontFace(GL_CW);
    return ok;
}

static void limpiar(int32_t fondo, bool con_transparencia) {
    uint32_t f = (uint32_t)fondo;
    float a = con_transparencia ? 1.0f - (float)(f >> 24) / 255.0f : 1.0f;
    glClearColor((float)(f >> 16 & 255) / 255.0f, (float)(f >> 8 & 255) / 255.0f, (float)(f & 255) / 255.0f, a);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

// Las pasadas, en orden: cada una dibuja en su destino.
static bool dibujar_pasadas(const SsSlice *pasadas, char *error, size_t n) {
    const SsPasada *ps = pasadas ? pasadas->p : NULL;
    int64_t np = pasadas ? pasadas->len : 0;
    glDisable(GL_SCISSOR_TEST);
    for (int64_t i = 0; i < np; i++) {
        int64_t d = ps[i].destino;
        if (d < 0 || d >= ntexs || !texs[d].fbo) {
            if (d < 0 || d >= ntexs)
                snprintf(error, n, M("la pasada %lld dibuja en la textura %lld, pero Gpu tiene %lld"), (long long)i,
                         (long long)d, (long long)ntexs);
            else
                snprintf(error, n,
                         M("la pasada %lld dibuja en la textura %lld, que tiene píxeles: para dibujar en una textura, deja px vacío"),
                         (long long)i, (long long)d);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            return false;
        }
        Tex *t = &texs[d];
        glBindFramebuffer(GL_FRAMEBUFFER, t->fbo);
        glViewport(0, 0, t->ancho, t->alto);
        limpiar(ps[i].fondo, true);
        char e[300];
        if (!dibujar_trazos(ps[i].trazos, d, e, sizeof e)) {
            snprintf(error, n, M("la pasada %lld: %s"), (long long)i, e);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            return false;
        }
        if (t->suave) {
            glBindTexture(GL_TEXTURE_2D, t->tex);
            glGenerateMipmap(GL_TEXTURE_2D);
        }
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return true;
}

bool ss_cuadro(const SsLienzo *l, const SsSlice *pasadas, const int32_t *capa, char *error, size_t n) {
    if (!listo) return true;
    if (!dibujar_pasadas(pasadas, error, n)) return false;
    int zx, zy, zw, zh, tw, th;
    vt_gl_zona(&zx, &zy, &zw, &zh, &tw, &th);
    glDisable(GL_SCISSOR_TEST);
    glViewport(0, 0, tw, th);
    glClearColor(0, 0, 0, 1);  // las franjas del costado
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glViewport(zx, zy, zw, zh);
    glEnable(GL_SCISSOR_TEST);
    glScissor(zx, zy, zw, zh);
    limpiar(l ? l->fondo : 0, false);
    if (l && !dibujar_trazos(l->trazos, -1, error, n)) return false;
    if (capa) {
        glDisable(GL_DEPTH_TEST);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glUseProgram(capa_prog);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, capa_tex);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, ancho, alto, FORMATO_PX, TIPO_PX,
                        a_opacidad(capa, (int64_t)ancho * alto));
        glBindVertexArray(vao_vacio);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }
    glBindVertexArray(0);
    if (captura) {
        if (captura_w != zw || captura_h != zh) {
            free(captura_px);
            captura_px = malloc((size_t)zw * zh * 4);
            captura_w = zw;
            captura_h = zh;
        }
        glPixelStorei(GL_PACK_ALIGNMENT, 4);
        if (captura_px) glReadPixels(zx, zy, zw, zh, GL_RGBA, GL_UNSIGNED_BYTE, captura_px);
    }
    vt_gl_mostrar();
    return true;
}
