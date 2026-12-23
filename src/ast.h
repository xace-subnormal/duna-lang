// Árbol sintáctico de Duna. El análisis semántico (sema) lo anota con tipos
// y referencias resueltas; el generador de código (codegen) lo recorre.
#pragma once
#include <map>
#include <set>

#include "common.h"
#include "lexer.h"

struct Expr;
struct Stmt;
struct Slot;
struct Arena;
struct FnDecl;
struct Process;
using ExprP = std::unique_ptr<Expr>;
using StmtP = std::unique_ptr<Stmt>;

enum class EK { Int, Float, Bool, Str, Name, Call, Unary, Binary, Index, Field, SliceLit, Lambda, Block, If, With, Match };

// Un caso de match: Circulo(r) =>, Vacio =>, 0 =>, "hola" =>, else =>
struct Pattern {
    enum K { Variant, Lit, Else } k = Else;
    Loc loc;
    std::string name;                // variante
    std::string qual;                // modulo.Variante
    std::vector<std::string> binds;  // nombres para sus campos (_ ignora uno)
    bool parens = false;
    ExprP lit;                       // literal
    const StructDecl* variant = nullptr;
};

struct Expr {
    EK k;
    Loc loc;
    Type ty;
    int64_t ival = 0;
    double fval = 0;
    bool bval = false;
    std::string s;     // nombre, operador, función llamada o contenido del texto
    std::string qual;  // calificador de arena: Nivel.Terminado
    std::vector<ExprP> a;               // hijos (argumentos, operandos, cond/then/else)
    std::vector<std::string> argNames;  // argumentos con nombre: Vec2(x: 1.0) ("" si es posicional)
    std::vector<std::string> params;    // parámetros de lambda
    std::vector<StmtP> stmts;           // instrucciones de un bloque
    bool hasValue = false;              // el bloque produce el valor de su última expresión
    bool isUnsafe = false;              // bloque unsafe { ... }
    bool range = false;                 // xs[a:b] (a[1] y a[2] pueden ser nulos)
    bool isMap = false;                 // ["pan": 3] o m with ["pan": 4]: claves y valores alternados en a
    bool tail = false;                  // llamada en posición de cola (codegen)
    bool inlineTail = false;            // llamada de cola de una fn que recibe funciones a sí misma: un salto
    bool callParam = false;             // f(x) donde f es un parámetro función
    bool efecto = false;                // una función incluida con efectos (print, send...): la marca sema
    std::vector<Pattern> pats;          // match: un patrón por caso; a[0] es el valor y a[i+1] el caso i
    bool matchErr = false;              // match sobre un !T: los casos son ok(v) y error(e)
    // Resolución
    Slot* slot = nullptr;
    FnDecl* fn = nullptr;
    const StructDecl* st = nullptr;     // construcción de struct: Vec2(...)
    std::vector<int> fieldOf;           // para cada argumento, el índice del campo
    int field = -1;                     // acceso a campo: índice
    bool isTime = false;
    bool tupleDestr = false;            // let (a, b) = t: el acceso a t.0 que arma el parser
    Type keyTy;                         // sort_by, group_by, min_by...: el tipo de la clave
    std::string srcText;                // assert: el texto de la condición, para el informe
    Expr(EK k, Loc l) : k(k), loc(l) {}
};

enum class SK { Let, Var, Assign, Expr, Load, Unload, Start, Stop, Store };

// Qué hace el supervisor (init) si falla un proceso: start p on error ...
enum class OnError { Stop, Continue, Exit };

struct Stmt {
    SK k;
    Loc loc;
    std::string name, qual;
    TypeAnn ann;
    ExprP e;
    Slot* slot = nullptr;
    Arena* arena = nullptr;
    Process* proc = nullptr;
    OnError onError = OnError::Stop;
    bool toVar = false;  // asignación a una variable var
    ExprP target;        // Store: p[i] = v (puntero crudo, en unsafe)
    Type declTy;         // let/var con tipo anotado: el tipo final
    Stmt(SK k, Loc l) : k(k), loc(l) {}
};

struct Slot {
    std::string name;
    Loc loc;
    bool isPrivate = false;  // private data (o de una arena private)
    TypeAnn ann;
    Type ty;
    ExprP init;
    Arena* arena = nullptr;
    int id = 0;
    std::vector<Process*> writers;     // en orden de declaración
    std::vector<Process*> eachSubs;    // procesos con on each(este dato)
    bool soa = false;                  // soa []Struct: una columna por campo en la arena
    bool sysOut = false;               // dato del sistema que escribe el programa (Pantalla, Gpu, Dibujo)
    bool escrito = false;              // algún proceso o init lo escribe
};

struct Arena {
    std::string name;
    Loc loc;
    bool isPrivate = false;
    std::vector<std::unique_ptr<Slot>> slots;
    int id = 0;
    bool isSystem = false;  // la arena Sistema: datos que escribe el runtime
};

// Datos del sistema, en este orden (el runtime los ubica por posición). Los de la
// ventana: Pantalla la escribe el programa y el runtime la muestra; Cuadro, Teclas
// y Raton los publica el runtime en cada cuadro, igual que Touches (los dedos en
// una pantalla táctil, que va al final para no mover a los demás). Los de la GPU (sandstorm): Gpu
// (mallas, texturas y sombreadores) y Dibujo (lo que se dibuja en este cuadro) los
// escribe el programa. Env (las variables de entorno) se llena al arrancar, como Args.
// Pads (los mandos) los publica el runtime en cada cuadro; Sounds y Mixer (el
// mezclador) los escribe el programa, y Playing (cómo van las voces) lo publica el runtime.
// Window (cómo está la ventana) y KeyNames (los nombres de las teclas según el teclado)
// los publica el runtime.
// Passes (lo que la GPU dibuja en texturas antes de Drawing) lo escribe el programa.
inline const char* const SYS_SLOTS[] = {"Args", "Line",  "InputEnd", "Key", "Message", "Connections",
                                        "Screen",   "Frame", "Keys",     "Mouse", "Gpu",     "Drawing",
                                        "Touches",  "Request", "Packet", "Env",
                                        "Pads",     "Sounds",  "Mixer",  "Playing", "Passes",
                                        "Window",   "KeyNames"};
inline const char* const SYS_TYPES[] = {"[]string", "string",    "bool",     "string",      "NetMessage", "int",
                                        "[]i32",    "FrameInfo", "[]string", "MouseState", "GpuResources", "Canvas",
                                        "[]Touch",  "HttpRequest", "NetPacket", "[string: string]",
                                        "[]Pad",    "[]AudioClip", "Mix", "[]Playback", "[]Pass",
                                        "WindowState", "[string: string]"};
constexpr int N_SYS = 23;
constexpr int SYS_PANTALLA = 6;
constexpr int SYS_GPU = 10;
constexpr int SYS_DIBUJO = 11;
constexpr int SYS_SONIDOS = 17;
constexpr int SYS_MEZCLA = 18;
constexpr int SYS_PASADAS = 20;

struct Param {
    std::string name;
    Loc loc;
    TypeAnn ann;
    Type ty;
    // Parámetro función (fn(int) int): la fn que lo recibe se expande en línea.
    bool isFn = false;
    std::vector<Type> sigParams;
    Type sigRet;
};

struct FnDecl {
    std::string name;
    Loc loc;
    bool isPrivate = false;
    std::vector<Param> params;
    TypeAnn retAnn;
    Type ret;
    ExprP body;
    bool isExtern = false;  // extern fn: función de C, sin cuerpo
    std::string cname;      // extern: el símbolo de C (el nombre sin el prefijo del módulo)
    bool isInline = false;  // recibe funciones: se expande en cada llamada
    bool isConst = false;   // const nombre = valor: una fn sin parámetros que se usa sin paréntesis
    // Genéricas: fn nombre[T](xs: []T) T. La declaración es una plantilla: cada
    // combinación de tipos crea una versión (se vuelve a parsear desde sus tokens).
    std::vector<std::string> typeParams;
    std::vector<Token> tokens;                 // de 'fn' al final del cuerpo (solo plantillas)
    std::map<std::string, FnDecl*> instances;  // "nombre[int]" → versión
    std::map<std::string, Type> typeArgs;      // en una versión: T → tipo concreto
    FnDecl* genericOf = nullptr;               // en una versión: su plantilla
    bool isGeneric() const { return !typeParams.empty(); }
    std::vector<Expr*> selfCalls;  // fn que recibe funciones: sus llamadas a sí misma (deben ser de cola)
    bool loops = false;     // fn que recibe funciones y se llama a sí misma: su expansión es un bucle
    int state = 0;          // 0 sin revisar, 1 revisando, 2 lista
};

enum class TrigK { Changed, Each, When, Tick, Start, Next, After };

struct Trigger {
    TrigK k;
    Loc loc;
    std::string name, qual;
    Slot* slot = nullptr;
    ExprP cond;
    int64_t ms = 0;
};

struct NameRef {
    std::string name, qual;
    Loc loc;
    Slot* slot = nullptr;
    bool isTime = false;
};

struct Process {
    std::string name;
    Loc loc;
    bool isPrivate = false;
    std::vector<Trigger> triggers;
    std::vector<NameRef> reads, writes, updates;
    ExprP body;
    bool isUnsafe = false;
    bool background = false;  // calcula en su propio hilo, sobre una copia de lo que lee
    Loc bgLoc;

    // Rellenado por sema
    std::set<Slot*> readable, writable, trigSlots, usedRead, usedWrite;
    bool readsTime = false, usedTime = false;
    bool readsNow = false, usedNow = false;  // Now: la hora del reloj, como Time
    Slot* implicitTarget = nullptr;  // dato que recibe el valor del cuerpo
    std::set<Arena*> loads;          // arenas que (re)carga
    int declIdx = 0, order = 0, level = 0;
    std::string exclusive;           // si no es vacío: corre solo (no en paralelo) y por qué
    bool started = false;
    Slot* eachSlot = nullptr;        // on each(Dato): corre una vez por cada valor publicado

    Trigger* whenTrigger() {
        for (auto& t : triggers)
            if (t.k == TrigK::When) return &t;
        return nullptr;
    }
    bool has(TrigK k) const {
        for (auto& t : triggers)
            if (t.k == k) return true;
        return false;
    }
    int64_t tickMs() const {
        for (auto& t : triggers)
            if (t.k == TrigK::Tick || t.k == TrigK::After) return t.ms;
        return 0;
    }
};

// use "archivo.duna" (relativo al archivo que lo usa) o use nombre (biblioteca estándar)
struct Use {
    std::string path;
    std::string alias;  // use x as y; vacío: el nombre del módulo
    bool isStd = false;
    Loc loc;
};

// Un archivo cargado con use (o el principal, que es el 0). Sus declaraciones se
// renombran con prefix ("graphics.rgb"); el principal no tiene prefijo.
struct ModInfo {
    std::string name, prefix, path;
    std::map<std::string, int> imports;  // nombre con que este archivo usa otro módulo → índice
};

// test "nombre" { ... }: lo corre dunac test (run y build no lo compilan).
struct TestDecl {
    std::string name;
    Loc loc;
    ExprP body;
};

struct Program {
    std::vector<Use> uses;
    std::vector<TestDecl> tests;    // solo los del archivo principal
    bool testMode = false;          // dunac test: se generan los tests en vez de init
    std::vector<std::unique_ptr<StructDecl>> structs;
    std::vector<std::unique_ptr<Arena>> arenas;
    std::vector<std::unique_ptr<FnDecl>> fns;
    std::vector<std::unique_ptr<Process>> procs;
    ExprP init;
    Loc initLoc;
    std::vector<Slot*> slots;       // por id
    std::vector<Process*> order;    // orden topológico de ejecución
    std::vector<ModInfo> mods;      // 0: el programa principal
    std::map<int, int> fileMod;     // archivo (diag.files) → módulo
};
