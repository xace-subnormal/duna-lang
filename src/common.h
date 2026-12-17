// Tipos básicos compartidos por todo el compilador: posiciones, tipos y diagnósticos.
#pragma once
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "idioma.h"

struct Loc {
    int line = 0, col = 0;
    int file = 0;  // índice en diag.files (0: el programa principal)
};

// Clases de tipo. Los slices contienen escalares, strings, structs, enums u otros
// slices ([][]int).
// Un "flujo" (Stream) es el resultado intermedio de una tubería (map, filter,
// zip, range): nunca se guarda en memoria, el compilador lo fusiona en un bucle.
// Str es el tipo string (texto UTF-8 inmutable: { ptr, bytes }). Ptr es un puntero
// crudo de uso interno del generador de código.
enum class TK { Error, Void, Int, Float, Bool, Str, Struct, Slice, Stream, Ptr, I32, U8, F32, Enum, RawPtr };
// Enteros: int (i64), i32, u8 (sin signo). Reales: float (f64), f32.
inline bool isIntK(TK k) { return k == TK::Int || k == TK::I32 || k == TK::U8; }
inline bool isFloatK(TK k) { return k == TK::Float || k == TK::F32; }

struct StructDecl;

struct Type {
    TK k = TK::Void;
    TK e1 = TK::Void, e2 = TK::Void;     // elemento(s) de slice o flujo
    const StructDecl* s = nullptr;       // struct (si k == Struct) o struct de e1
    const StructDecl* s2 = nullptr;      // struct de e2
    int width = 0;                       // valores por elemento de flujo (zip = 2)
    bool fallible = false;               // !T: un T o un error
    // Si un elemento es a su vez un slice (e1 o e2 == Slice), su tipo completo. Se
    // comparte entre copias (es inmutable) y no hay tablas globales: los tipos de una
    // compilación no quedan vivos en la siguiente (el LSP y --live compilan muchas veces).
    std::shared_ptr<const Type> in, in2;

    static Type of(TK k) { Type t; t.k = k; return t; }
    static Type structOf(const StructDecl* d) { Type t; t.k = TK::Struct; t.s = d; return t; }
    static Type enumOf(const StructDecl* d) { Type t; t.k = TK::Enum; t.s = d; return t; }
    // *T: puntero crudo (solo en unsafe); e1/s describen T
    static Type ptrTo(const Type& el) { Type t; t.k = TK::RawPtr; t.e1 = el.k; t.s = el.s; return t; }
    static std::shared_ptr<const Type> inner(const Type& el) {
        if (el.k != TK::Slice) return nullptr;
        Type b = el;
        b.fallible = false;
        return std::make_shared<const Type>(std::move(b));
    }
    static Type sliceOf(const Type& el) { Type t; t.k = TK::Slice; t.e1 = el.k; t.s = el.s; t.in = inner(el); return t; }
    static Type streamOf(const Type& el) {
        Type t; t.k = TK::Stream; t.e1 = el.k; t.s = el.s; t.in = inner(el); t.width = 1; return t;
    }
    static Type streamOf2(const Type& a, const Type& b) {
        Type t; t.k = TK::Stream; t.e1 = a.k; t.s = a.s; t.e2 = b.k; t.s2 = b.s; t.width = 2;
        t.in = inner(a); t.in2 = inner(b);
        return t;
    }
    Type elem(int i = 0) const {
        if (i == 0 && in) return *in;
        if (i == 1 && in2) return *in2;
        Type t;
        t.k = i == 0 ? e1 : e2;
        t.s = i == 0 ? s : s2;
        return t;
    }
    Type base() const { Type t = *this; t.fallible = false; return t; }
    Type orError() const { Type t = *this; t.fallible = true; return t; }
    bool err() const { return k == TK::Error; }
    bool isVoid() const { return k == TK::Void; }
    bool isStruct() const { return k == TK::Struct; }
    bool numeric() const { return !fallible && (isIntK(k) || isFloatK(k)); }
    bool isInt() const { return !fallible && isIntK(k); }
    bool isFloat() const { return !fallible && isFloatK(k); }
    bool scalar() const { return numeric() || (!fallible && k == TK::Bool); }
    bool isStr() const { return !fallible && k == TK::Str; }
    // lo que puede ir en un slice (también otro slice: [][]int)
    bool element() const { return scalar() || isStruct() || isStr() || (!fallible && (k == TK::Enum || k == TK::Slice)); }
    static bool sameIn(const std::shared_ptr<const Type>& a, const std::shared_ptr<const Type>& b) {
        return a == b || (a && b && *a == *b);
    }
    bool operator==(const Type& o) const {
        return k == o.k && e1 == o.e1 && e2 == o.e2 && s == o.s && s2 == o.s2 && width == o.width &&
               fallible == o.fallible && sameIn(in, o.in) && sameIn(in2, o.in2);
    }
    bool operator!=(const Type& o) const { return !(*this == o); }
};

struct FnTypeAnn;
struct TypeAnn {
    std::string name;
    std::string qual;       // modulo.Tipo
    bool slice = false;
    bool fallible = false;  // !T
    bool ptr = false;       // *T
    bool soa = false;       // soa []T (solo en datos)
    bool present = false;
    Loc loc;
    std::shared_ptr<FnTypeAnn> fn;  // fn(int, int) float: solo en parámetros de fn
    std::vector<TypeAnn> args;      // Par[int, string]: los tipos de un tipo genérico
    bool map = false;               // [K: V]: un diccionario (args[0] es K y args[1] es V)
};
struct FnTypeAnn {
    std::vector<TypeAnn> params;
    TypeAnn ret;
};

struct Field {
    std::string name;
    Loc loc;
    TypeAnn ann;
    Type ty;
};

struct StructDecl {
    std::string name;
    Loc loc;
    std::vector<Field> fields;
    int state = 0;  // resolución de tipos: 0 pendiente, 1 en curso, 2 lista
    mutable int rec = -1;  // ¿se contiene a sí mismo a través de slices o diccionarios? (-1: sin calcular)
    bool isSystem = false;  // de los datos del sistema: se ve desde todos los módulos
    bool isPrivate = false;  // private: solo se nombra en el archivo que lo declara (sus variantes también)
    int size = 0, align = 1;
    // Enum: type Forma { Circulo(r: float), Vacio }. Cada variante es un StructDecl
    // con sus campos; en memoria, el enum es { i64 etiqueta, [palabras x i64] datos }.
    bool isEnum = false;
    std::vector<std::unique_ptr<StructDecl>> variants;
    const StructDecl* parent = nullptr;  // en una variante: su enum
    int tag = 0;                         // en una variante: su número
    int payloadWords = 0;                // en un enum
    // Tipos genéricos: type Par[A, B] { a: A, b: B } es una plantilla; cada
    // combinación de tipos crea una versión (Par[int, string]) con sus campos
    // resueltos (monomorfización).
    std::vector<std::string> typeParams;  // en la plantilla: A, B
    const StructDecl* genericOf = nullptr;  // en una versión: su plantilla
    std::vector<Type> typeArgs;             // en una versión: los tipos de A, B...
    std::map<std::string, Type> subst;      // en una versión (y sus variantes): A → int
    std::string shown;                      // en una versión: el nombre al imprimir (Par)
    bool isGeneric() const { return !typeParams.empty(); }
    // Un diccionario [K: V] es un slice de entradas { key: K, value: V } ordenadas
    // por clave y sin claves repetidas: este struct es el de sus entradas.
    bool mapEntry = false;
    // Una tupla (int, string) es una versión de una plantilla del sistema "(2)" con
    // campos 0, 1...: se escribe y se imprime entre paréntesis.
    bool isTuple = false;
    // extern type Sqlite: un objeto de C (un puntero) del que Duna no sabe nada. Por
    // dentro es un struct con un solo campo int, "$", que no se puede nombrar.
    bool isOpaque = false;
    const StructDecl* variant(const std::string& n) const {
        for (auto& v : variants)
            if (v->name == n) return v.get();
        return nullptr;
    }
    int index(const std::string& f) const {
        for (size_t i = 0; i < fields.size(); i++)
            if (fields[i].name == f) return (int)i;
        return -1;
    }
};

std::string typeName(const Type& t);
// ¿Es un diccionario [K: V]? (un slice de entradas, ver StructDecl::mapEntry)
bool isMap(const Type& t);
// ¿El tipo contiene strings? (al publicarlo hay que copiar sus bytes a la arena del dato)
bool hasStr(const Type& t);
// ¿Un valor de este tipo, dentro de un struct, tiene datos fuera de línea (bytes de
// strings o elementos de slices) que hay que copiar con él?
inline bool outOfLine(const Type& t) { return t.k == TK::Slice || hasStr(t); }
// ¿Es un tipo recursivo (Nodo { hijos: []Nodo }, o un enum con []Json)? Sus
// recorridos (copiar, comparar, imprimir) van en funciones que se llaman a sí mismas.
bool recursive(const Type& t);
// Tamaño y alineación en memoria (coinciden con el data layout de LLVM).
int sizeOf(const Type& t);
int alignOf(const Type& t);

// Errores y avisos con el fragmento de código señalado, al estilo de Rust.
struct Diagnostics {
    std::string file;                 // el programa principal
    std::vector<std::string> lines;
    std::vector<std::string> files;   // todos los archivos (programa y módulos)
    std::vector<std::vector<std::string>> fileLines;
    int addFile(const std::string& f, const std::string& src);
    int errors = 0, warnings = 0;
    bool color = false;
    // Si está, los mensajes se guardan aquí en vez de imprimirse (dunac lsp).
    struct Record {
        bool isErr;
        Loc loc;
        std::string msg, hint;
    };
    std::vector<Record>* sink = nullptr;

    void load(const std::string& f, const std::string& src);
    void report(bool isErr, Loc l, const std::string& msg, const std::string& hint);
    void error(Loc l, const std::string& msg, const std::string& hint = "") {
        report(true, l, msg, hint);
    }
    void warning(Loc l, const std::string& msg, const std::string& hint = "") {
        report(false, l, msg, hint);
    }
};
extern Diagnostics diag;

// Se lanza cuando un error impide seguir (lexer y parser).
struct CompileError {};

// Devuelve el candidato más parecido a `name` o "" si ninguno se parece.
std::string suggest(const std::string& name, const std::vector<std::string>& cands);
