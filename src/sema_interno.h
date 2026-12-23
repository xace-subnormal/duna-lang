// Por dentro de la revisión (sema): lo que comparten sema.cpp, sema_expr.cpp,
// sema_builtin.cpp y sema_decl.cpp. No es una interfaz: la de afuera es sema.h.
#pragma once

#include "sema.h"

#include "parser.h"

#include <algorithm>
#include <functional>
#include <map>
#include <set>

namespace sema_i {


inline const Type ERR = Type::of(TK::Error);
inline const Type VOID = Type::of(TK::Void);
inline const Type INT = Type::of(TK::Int);
inline const Type FLOAT = Type::of(TK::Float);
inline const Type BOOL = Type::of(TK::Bool);

inline const std::set<std::string> BUILTINS = {"print", "exit", "len",   "int",   "float", "abs", "i32", "u8", "f32",
                                        "sqrt",  "min",  "max",   "range", "zip",   "map",
                                        "filter", "sum", "count", "fold", "error",
                                        "str", "contains", "starts_with", "ends_with", "split", "join",
                                        "trim", "upper", "lower", "replace", "find", "program_path",
                                        "listen", "send", "broadcast", "ptr", "as_slice", "is_null",
                                        "sin", "cos", "tan", "atan2", "floor", "window", "capture_mouse", "fullscreen", "frame_size",
                                        "keys", "values", "remove",
                                        "band", "bor", "bxor", "bnot", "shl", "shr", "ushr",
                                        "bytes", "from_bytes", "code", "char", "chars", "lines", "parse_int", "fixed", "chunks",
                                        "exp", "log", "log10", "round", "ceil", "pow", "hypot",
                                        "assert", "sort", "sort_by", "sort_desc", "unique", "group_by", "min_by", "max_by", "sum_by",
                                        // archivos, sonido y red (ver IO_BUILTINS)
                                        "read_file", "read_bytes", "write_file", "write_bytes", "append_file",
                                        "file_exists", "list_dir", "make_dir", "play_sound", "stop_sounds", "load_sound",
                                        "rumble", "listen_public", "connect", "connect_tls", "disconnect",
                                        // sistema
                                        "exec", "remove_file", "rename", "file_info",
                                        // HTTP
                                        "http_listen", "http_listen_public", "respond", "http_get", "http_post", "http_request",
                                        // red binaria
                                        "listen_binary", "listen_binary_public", "connect_binary", "send_bytes",
                                        "broadcast_bytes", "listen_stream", "listen_stream_public", "connect_stream"};
inline const std::set<std::string> SCALARS = {"int", "i64", "float", "f64", "bool", "string", "i32", "u8", "f32"};
inline const Type STR = Type::of(TK::Str);

// ¿Puede ser la clave de un diccionario? int, string, una tupla de claves, como
// (x, y) en una grilla, o un enum cuyas variantes solo guardan claves: el runtime
// sabe compararlas (ver duna_map_* en el runtime).
inline bool keyType(const Type& t) {
    if (t.fallible) return false;
    if (t.k == TK::Int || t.k == TK::Str) return true;
    if (t.k == TK::Enum) {
        for (auto& v : t.s->variants)
            for (auto& f : v->fields)
                if (!keyType(f.ty)) return false;
        return true;
    }
    if (t.k != TK::Struct || !t.s->isTuple) return false;
    for (auto& f : t.s->fields)
        if (!keyType(f.ty)) return false;
    return true;
}

// El texto de la condición de un assert, tal como está escrita: desde el paréntesis
// de "assert(" hasta la coma o el paréntesis que la cierra (en la misma línea).
inline std::string assertText(Loc l) {
    if (l.file < 0 || l.file >= (int)diag.fileLines.size() || l.line < 1 || l.line > (int)diag.fileLines[l.file].size()) return "";
    const std::string& ln = diag.fileLines[l.file][l.line - 1];
    size_t a = ln.find("assert", l.col > 0 ? (size_t)(l.col - 1) : 0);
    if (a == std::string::npos) a = ln.find("assert");
    if (a == std::string::npos) return "";
    size_t i = ln.find('(', a);
    if (i == std::string::npos) return "";
    int depth = 0;
    bool str = false;
    size_t j = i + 1;
    for (; j < ln.size(); j++) {
        char c = ln[j];
        if (str) {
            if (c == '\\') j++;
            else if (c == '"') str = false;
            continue;
        }
        if (c == '"') str = true;
        else if (c == '(' || c == '[' || c == '{') depth++;
        else if (c == ')' || c == ']' || c == '}') {
            if (depth == 0) break;
            depth--;
        } else if (c == ',' && depth == 0) break;
    }
    std::string t = ln.substr(i + 1, j - i - 1);
    size_t b = t.find_first_not_of(" \t"), e = t.find_last_not_of(" \t");
    return b == std::string::npos ? "" : t.substr(b, e - b + 1);
}

// ¿Se puede ordenar? Números, bool, string, y tuplas y slices de ellos (en orden
// lexicográfico).
// Los structs no: se ordenan por una clave, con sort_by.
// Funciones matemáticas de un argumento que bajan a un intrínseco de LLVM.
inline bool mathFn(const std::string& n) { return n == "exp" || n == "log" || n == "log10" || n == "round" || n == "ceil"; }

inline bool sortable(const Type& t) {
    if (t.fallible) return false;
    if (t.numeric() || t.k == TK::Bool || t.k == TK::Str) return true;
    if (t.k == TK::Slice) return !isMap(t) && sortable(t.elem(0));  // en orden lexicográfico
    if (t.k != TK::Struct || !t.s->isTuple) return false;
    for (auto& f : t.s->fields)
        if (!sortable(f.ty)) return false;
    return true;
}

// Un flujo de un solo valor se guarda como slice (se "recolecta").
inline Type valueOf(const Type& t) {
    if (t.k == TK::Stream && t.width == 1) return Type::sliceOf(t.elem(0));
    return t;
}

// Un T se puede usar donde se espera !T (es el caso sin error).
inline bool opaco(const Type& t) { return t.isStruct() && t.s->isOpaque; }
inline bool assignable(const Type& from, const Type& to) {
    if (from.err() || to.err()) return true;
    // *u8 es el puntero genérico (como void* en C): se convierte a cualquier *T y al revés.
    if (from.k == TK::RawPtr && to.k == TK::RawPtr && (from.e1 == TK::U8 || to.e1 == TK::U8)) return true;
    Type v = valueOf(from);
    return v == to || (to.fallible && v == to.base());
}



// [] o [:] (también { [] }): un literal vacío, cuyo tipo sale del contexto.
inline bool pureEmpty(const Expr* e) {
    if (e->k == EK::SliceLit) return e->a.empty();
    if (e->k == EK::Block)
        return !e->isUnsafe && e->stmts.size() == 1 && e->stmts[0]->k == SK::Expr && pureEmpty(e->stmts[0]->e.get());
    return false;
}
// Una rama cuyo tipo sale de las otras: [], o una tupla con un [] adentro, como (0, []).
inline bool faltaTipo(const Expr* e) {
    if (pureEmpty(e)) return true;
    if (e->k == EK::Block)
        return !e->isUnsafe && e->stmts.size() == 1 && e->stmts[0]->k == SK::Expr && faltaTipo(e->stmts[0]->e.get());
    if (e->k != EK::Call || e->s.empty() || e->s[0] != '(') return false;
    for (auto& x : e->a)
        if (faltaTipo(x.get())) return true;
    return false;
}
// ¿t le da su tipo a un [] (o a una tupla con uno)?
inline bool daTipo(const Type& t) { return t.k == TK::Slice || (t.k == TK::Struct && t.s->isTuple); }
inline bool emptyIsMap(const Expr* e) { return e->k == EK::SliceLit ? e->isMap : emptyIsMap(e->stmts[0]->e.get()); }

// Una copia del árbol tal como sale del parser (sin anotaciones de sema), para
// revisarla a modo de prueba sin tocar el original: sema cambia el árbol al revisarlo.
inline ExprP cloneExpr(const Expr* e);
inline StmtP cloneStmt(const Stmt* s) {
    auto c = std::make_unique<Stmt>(s->k, s->loc);
    c->name = s->name;
    c->qual = s->qual;
    c->ann = s->ann;
    if (s->e) c->e = cloneExpr(s->e.get());
    c->onError = s->onError;
    c->toVar = s->toVar;
    if (s->target) c->target = cloneExpr(s->target.get());
    return c;
}
inline ExprP cloneExpr(const Expr* e) {
    auto c = std::make_unique<Expr>(e->k, e->loc);
    c->ival = e->ival;
    c->fval = e->fval;
    c->bval = e->bval;
    c->s = e->s;
    c->qual = e->qual;
    for (auto& x : e->a) c->a.push_back(x ? cloneExpr(x.get()) : nullptr);
    c->argNames = e->argNames;
    c->params = e->params;
    for (auto& s : e->stmts) c->stmts.push_back(cloneStmt(s.get()));
    c->isUnsafe = e->isUnsafe;
    c->range = e->range;
    c->isMap = e->isMap;
    c->tupleDestr = e->tupleDestr;
    c->srcText = e->srcText;
    for (auto& p : e->pats) {
        Pattern q;
        q.k = p.k;
        q.loc = p.loc;
        q.name = p.name;
        q.qual = p.qual;
        q.binds = p.binds;
        q.parens = p.parens;
        if (p.lit) q.lit = cloneExpr(p.lit.get());
        c->pats.push_back(std::move(q));
    }
    return c;
}

// Cómo se escribe el valor cero de un tipo (para sugerencias).
inline std::string zeroText(const Type& t) {
    switch (t.k) {
        case TK::Int:
        case TK::I32:
        case TK::U8: return "0";
        case TK::Float:
        case TK::F32: return "0.0";
        case TK::Bool: return "false";
        case TK::Slice: return "[]";
        case TK::Struct: return t.s->name + "()";
        default: return "...";
    }
}

// ¿Todos los valores dentro del tipo son números? (para + y - campo a campo)
inline bool allNumeric(const Type& t) {
    if (t.numeric()) return true;
    if (!t.isStruct()) return false;
    for (auto& f : t.s->fields)
        if (!allNumeric(f.ty)) return false;
    return true;
}

// El tipo numérico común de todos los campos (para multiplicar por un número), o Error.
inline TK uniformKind(const Type& t) {
    if (t.numeric()) return t.k;
    if (!t.isStruct() || t.s->fields.empty()) return TK::Error;
    TK k = uniformKind(t.s->fields[0].ty);
    for (auto& f : t.s->fields)
        if (uniformKind(f.ty) != k) return TK::Error;
    return k;
}

inline std::string plural(size_t n, const char* one, const char* many) {
    return std::to_string(n) + " " + (n == 1 ? one : many);
}

inline void toFloat(Expr* e) {
    e->k = EK::Float;
    e->fval = (double)e->ival;
    e->ty = FLOAT;
}

// Un literal numérico toma el tipo que se espera de él: en "x + 1" con x: u8, el 1
// es u8. Devuelve false si no es un literal o no puede tener ese tipo.
inline bool fitsLiteral(Expr* e, const Type& t) {
    if (!t.numeric()) return false;
    if (e->k == EK::Float) return t.isFloat();
    if (e->k != EK::Int) return false;
    if (t.k == TK::U8) return e->ival >= 0 && e->ival <= 255;
    if (t.k == TK::I32) return e->ival >= INT32_MIN && e->ival <= INT32_MAX;
    return true;
}

inline bool retypeLiteral(Expr* e, const Type& t) {
    if (!fitsLiteral(e, t)) return false;
    if (e->k == EK::Int && t.isFloat()) {
        e->k = EK::Float;
        e->fval = (double)e->ival;
    }
    e->ty = Type::of(t.k);
    return true;
}

inline std::string sigName(const Param& p) {
    std::string s = "fn(";
    for (size_t i = 0; i < p.sigParams.size(); i++) s += (i ? ", " : "") + typeName(p.sigParams[i]);
    return s + ") " + typeName(p.sigRet);
}

enum class CtxK { Fn, Proc, Guard, Init, DataInit };

struct Local {
    Type ty;
    bool isVar = false;
    Local(Type t = Type(), bool v = false) : ty(t), isVar(v) {}
};

struct Ctx {
    CtxK k;
    Process* proc = nullptr;
    FnDecl* fn = nullptr;
    int unsafeDepth = 0;
    std::vector<std::map<std::string, Local>> scopes;
};

// ¿Todos los campos (aplanando los structs anidados) son números o bool?
inline bool soaLeaves(const StructDecl* d) {
    for (auto& f : d->fields) {
        if (f.ty.isStruct()) {
            if (!soaLeaves(f.ty.s)) return false;
        } else if (!f.ty.scalar()) {
            return false;
        }
    }
    return true;
}

// ¿La anotación usa alguno de los tipos genéricos (T, []T, Par[T, int]...)?
inline bool mentions(const TypeAnn& a, const std::function<bool(const std::string&)>& isTP) {
    if (a.fn) return false;
    if (a.args.empty()) return a.qual.empty() && isTP(a.name);
    for (auto& x : a.args)
        if (mentions(x, isTP)) return true;
    return false;
}

// Time y Now: los dos relojes. Los mensajes hablan de Time; para Now se cambia el nombre.
inline std::string reloj(std::string m, const std::string& nombre) {
    for (size_t i = m.find("Time"); i != std::string::npos; i = m.find("Time", i + nombre.size())) m.replace(i, 4, nombre);
    return m;
}

inline std::vector<Type> elems(const Type& s) {
    std::vector<Type> v{s.elem(0)};
    if (s.width == 2) v.push_back(s.elem(1));
    return v;
}

class Sema {
public:
    explicit Sema(Program& p) : P(p) {}
    void run();

private:
    Program& P;
    std::map<std::string, StructDecl*> structs;
    std::map<std::string, StructDecl*> variants;  // variante de enum → su declaración
    std::map<std::string, Arena*> arenas;
    std::map<std::string, Slot*> slots;
    std::map<std::string, FnDecl*> fns;
    std::map<std::string, Process*> procs;
    std::vector<Ctx> ctxs;
    // !T solo puede aparecer donde se maneja: como resultado de una función que
    // devuelve !T, o como operando de try / else.
    bool pendingAllow = false, allowHere = false;
    bool inTest = false;  // dentro de un bloque test (assert sí; load y start no)
    // Arenas cargadas en este punto del bloque init, y en cualquier parte del programa.
    std::set<Arena*> initLoaded, loadedSomewhere;
    std::set<Slot*> reportedEarly;
    std::set<std::string> tupleErrs;  // let (a, b) = ... ya informados

    Ctx& C() { return ctxs.back(); }
    void pushCtx(CtxK k, Process* pr = nullptr, FnDecl* f = nullptr) {
        Ctx c;
        c.k = k;
        c.proc = pr;
        c.fn = f;
        c.scopes.emplace_back();
        ctxs.push_back(std::move(c));
    }
    bool inUnsafe() {
        return C().unsafeDepth > 0 || (C().k == CtxK::Proc && C().proc->isUnsafe);
    }
    void exclusive(const std::string& why) {
        if ((C().k == CtxK::Proc || C().k == CtxK::Guard) && C().proc->exclusive.empty()) C().proc->exclusive = why;
    }

    Type resolve(const TypeAnn& a);
    // Tipos recursivos: dentro de un struct, un []X o el valor de un diccionario no
    // necesitan el tamaño de X, así que X (y las entradas de esos diccionarios) se
    // resuelven después, al terminar el struct de más afuera.
    int structDepth = 0, indirecto = 0;
    std::vector<StructDecl*> porResolver;
    void resolveStruct(StructDecl* d);
    void resolveStruct0(StructDecl* d);
    // Tipos genéricos: las versiones (Par[int, string]) se crean al usarlas.
    std::map<std::string, StructDecl*> structInst;
    std::vector<std::unique_ptr<StructDecl>> structInsts;
    StructDecl* instStruct(StructDecl* g, const std::vector<Type>& args);
    std::string unify(const TypeAnn& a, Type t, std::map<std::string, Type>& b,
                      const std::function<bool(const std::string&)>& isTP);
    const StructDecl* genericCtor(Expr* e, const StructDecl* st, const Type* want, std::vector<Type>& pre);
    const StructDecl* genericVariant(const StructDecl* v, const Type* want, Loc l, const std::string& shown);
    const Type* nameWant = nullptr;  // el tipo esperado de un nombre (para Nada en un enum genérico)
    // Diccionarios: [K: V] es un slice de entradas Entry[K, V] { key, value }.
    Type mapOf(const Type& k, const Type& v);
    ExprP entry(ExprP k, ExprP v, const Type& m, Loc l);
    Type mapLit(Expr* e, const Type* want);
    Type mapIndex(Expr* e, const Type& m);
    Type mapWith(Expr* e, const Type& m);
    Type sliceWith(Expr* e, const Type& xs);
    const Type* local(const std::string& n);
    Slot* findSlot(const std::string& name, const std::string& qual, Loc l, bool reportUnqualified);
    std::vector<std::string> visibleNames();
    bool effects(Loc l, const std::string& what);
    void readSlot(Slot* s, Loc l);
    void readTime(Loc l, const std::string& reloj = "Time");
    void writeSlot(Slot* s, Loc l);

    Type ex(Expr* e, const Type* want = nullptr) {
        bool allow = pendingAllow || (want && want->fallible);
        pendingAllow = false;
        bool saved = allowHere;
        allowHere = allow;
        Type t = ex_(e, want);
        allowHere = saved;
        if (t.fallible && !allow) {
            std::string what = e->k == EK::Call ? "'" + e->s + M("' puede devolver un error") : M("esto puede ser un error");
            diag.error(e->loc, what + " (" + typeName(t) + M(") y hay que manejarlo"),
                       M("usa 'try' para propagarlo o 'else' para dar un valor alternativo: ") +
                           (e->k == EK::Call ? e->s + "(...) else ..." : std::string("x else ...")));
            t = t.base();
        }
        e->ty = t;
        return t;
    }
    void noFallible(const Type& t, const TypeAnn& a, const std::string& what) {
        if (t.fallible)
            diag.error(a.loc, what + M(" no puede ser ") + typeName(t),
                       M("!T solo se usa como tipo de retorno de una función; maneja el error antes de guardarlo"));
    }
    void checkInitLoaded(Slot* s, Loc l);
    Type tryE(Expr* e, const Type* want);
    Type elseE(Expr* e, const Type* want);
    Type errorE(Expr* e, const Type* want);
    Type ex_(Expr* e, const Type* want);
    Type name(Expr* e);
    Type field(Expr* e);
    Type binary(Expr* e, const Type* want);
    Type structBinary(Expr* e, Type lt, Type rt);
    Type sliceLit(Expr* e, const Type* want);
    Type block(Expr* e, const Type* want);
    Type ifE(Expr* e, const Type* want);
    Type matchE(Expr* e, const Type* want);
    Type call(Expr* e, const Type* want);
    Type moduleName(Expr* e, const Type* want);
    Type construct(Expr* e, const StructDecl* st, const std::vector<Type>* pre = nullptr);
    Type builtin(Expr* e, const Type* want = nullptr);
    // Deducir el acumulador vacío de fold ([] o [:]) revisando a modo de prueba una
    // copia de la función con el acumulador sin tipo (ERR hace de comodín).
    int speculating = 0;
    std::string holeName;  // el acumulador, durante la prueba
    int holeKind = 0;      // 0: [], 1: [:], 2: cualquiera de los dos (fold(acc, ...) dentro de la prueba)
    Type holeHint = ERR;   // el tipo que le pidió el contexto a holeName
    bool holeFits(const Type& t) const { return t.k == TK::Slice && (holeKind == 2 || isMap(t) == (holeKind == 1)); }
    Type guessAcc(int kind, Expr* f, const std::vector<Type>& elemTs);
    Type asStream(Expr* arg, const std::string& who);
    Type fnArg(Expr* f, const std::vector<Type>& params, const std::string& who, const Type* want = nullptr);
    Param* fnParam(const std::string& n);
    Type fnRet(FnDecl* f, Loc l);
    void checkExternUse(FnDecl* f, Loc l);
    void checkFn(FnDecl* f);
    void markInlineTail(Expr* e, FnDecl* f);
    void inlineCycles();
    void constCycles();
    void declareParams(FnDecl* F);
    // Módulos: cada nombre se busca según el archivo donde está escrito. Sin prefijo,
    // entre las declaraciones de su módulo; con prefijo (graphics.rgb), en el módulo
    // que ese archivo usa con ese nombre.
    int modOf(Loc l) const {
        auto it = P.fileMod.find(l.file);
        return it == P.fileMod.end() ? 0 : it->second;
    }
    std::string own(const std::string& n, Loc l) const { return P.mods.empty() ? n : P.mods[modOf(l)].prefix + n; }
    int aliasMod(const std::string& a, Loc l) const {
        if (P.mods.empty()) return -1;
        auto& im = P.mods[modOf(l)].imports;
        auto it = im.find(a);
        return it == im.end() ? -1 : it->second;
    }
    bool isModule(const std::string& q, Loc l) { return !q.empty() && !local(q) && aliasMod(q, l) >= 0; }
    // La clave de un nombre (con su prefijo de módulo, si lo tiene); "" si q no es un módulo.
    std::string key(const std::string& n, const std::string& q, Loc l) const {
        if (q.empty()) return own(n, l);
        int m = aliasMod(q, l);
        return m < 0 ? "" : P.mods[m].prefix + n;
    }
    // La clave de un tipo: como key, pero los tipos del sistema (Mesh, FrameInfo...)
    // se ven sin prefijo desde todos los módulos.
    std::string typeKey(const std::string& n, const std::string& q, Loc l) const {
        std::string k = key(n, q, l);
        if (q.empty() && !structs.count(k)) {
            auto it = structs.find(n);
            if (it != structs.end() && it->second->isSystem) return n;
        }
        return k;
    }
    // private: una declaración privada solo se nombra desde el archivo que la declara.
    bool hidden(bool priv, Loc decl, Loc use) const { return priv && !P.mods.empty() && modOf(decl) != modOf(use); }
    bool hidden(const StructDecl* d, Loc use) const {
        if (d && d->parent) d = d->parent;  // una variante es privada si su enum lo es
        return d && hidden(d->isPrivate, d->loc, use);
    }
    bool hidden(const FnDecl* f, Loc use) const { return f && hidden(f->isPrivate, f->loc, use); }
    bool hidden(const Slot* s, Loc use) const { return s && hidden(s->isPrivate, s->loc, use); }
    bool hidden(const Arena* a, Loc use) const { return a && hidden(a->isPrivate, a->loc, use); }
    bool hidden(const Process* p, Loc use) const { return p && hidden(p->isPrivate, p->loc, use); }
    // Informa el uso de algo privado de otro módulo; devuelve si lo era.
    template <class D> bool privateUse(const D* d, const std::string& shown, Loc use) {
        if (!hidden(d, use)) return false;
        diag.error(use, "'" + shown + M("' es privado de su módulo"),
                   M("lo que se declara con private solo se puede usar dentro de su archivo"));
        return true;
    }
    void noModule(const std::string& q, Loc l) {
        std::vector<std::string> c;
        if (!P.mods.empty())
            for (auto& kv : P.mods[modOf(l)].imports) c.push_back(kv.first);
        std::string s = suggest(q, c);
        diag.error(l, M("no existe el módulo '") + q + "'",
                   s.empty() ? M("los módulos se nombran con use, por ejemplo: use graphics") : M("¿quisiste decir '") + s + "'?");
    }
    FnDecl* instantiate(FnDecl* g, Expr* e, std::vector<Type>& pre, std::vector<bool>& checked);
    std::vector<std::unique_ptr<FnDecl>> instances;     // versiones de las fn genéricas
    const std::map<std::string, Type>* subst = nullptr;  // T → tipo, al revisar una versión
    void stmt(Stmt* s);
    void checkProcess(Process* pr);
    void checkBackground();
    void graph();
};

}  // namespace sema_i
