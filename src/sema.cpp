#include "sema.h"

#include "parser.h"

#include <algorithm>
#include <functional>

namespace {

const Type ERR = Type::of(TK::Error);
const Type VOID = Type::of(TK::Void);
const Type INT = Type::of(TK::Int);
const Type FLOAT = Type::of(TK::Float);
const Type BOOL = Type::of(TK::Bool);

const std::set<std::string> BUILTINS = {"print", "exit", "len",   "int",   "float", "abs", "i32", "u8", "f32",
                                        "sqrt",  "min",  "max",   "range", "zip",   "map",
                                        "filter", "sum", "count", "fold", "error",
                                        "str", "contains", "starts_with", "ends_with", "split", "join",
                                        "trim", "upper", "lower", "replace", "find", "program_path",
                                        "listen", "send", "broadcast", "ptr", "as_slice", "is_null",
                                        "sin", "cos", "tan", "atan2", "floor", "window", "capture_mouse",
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
const std::set<std::string> SCALARS = {"int", "i64", "float", "f64", "bool", "string", "i32", "u8", "f32"};
const Type STR = Type::of(TK::Str);

// ¿Puede ser la clave de un diccionario? int, string, una tupla de claves, como
// (x, y) en una grilla, o un enum cuyas variantes solo guardan claves: el runtime
// sabe compararlas (ver duna_map_* en el runtime).
bool keyType(const Type& t) {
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
std::string assertText(Loc l) {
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
bool mathFn(const std::string& n) { return n == "exp" || n == "log" || n == "log10" || n == "round" || n == "ceil"; }

bool sortable(const Type& t) {
    if (t.fallible) return false;
    if (t.numeric() || t.k == TK::Bool || t.k == TK::Str) return true;
    if (t.k == TK::Slice) return !isMap(t) && sortable(t.elem(0));  // en orden lexicográfico
    if (t.k != TK::Struct || !t.s->isTuple) return false;
    for (auto& f : t.s->fields)
        if (!sortable(f.ty)) return false;
    return true;
}

// Un flujo de un solo valor se guarda como slice (se "recolecta").
Type valueOf(const Type& t) {
    if (t.k == TK::Stream && t.width == 1) return Type::sliceOf(t.elem(0));
    return t;
}

// Un T se puede usar donde se espera !T (es el caso sin error).
bool assignable(const Type& from, const Type& to) {
    if (from.err() || to.err()) return true;
    // *u8 es el puntero genérico (como void* en C): se convierte a cualquier *T y al revés.
    if (from.k == TK::RawPtr && to.k == TK::RawPtr && (from.e1 == TK::U8 || to.e1 == TK::U8)) return true;
    Type v = valueOf(from);
    return v == to || (to.fallible && v == to.base());
}

}  // namespace

// (Fuera del espacio anónimo: codegen también la usa.) Expresiones que nunca producen un valor porque cortan la ejecución: error("...").
bool isNever(const Expr* e) {
    if (e->k == EK::Call) return e->s == "error" && !e->fn && !e->st;
    if (e->k == EK::Block)
        return !e->stmts.empty() && e->stmts.back()->k == SK::Expr && isNever(e->stmts.back()->e.get());
    if (e->k == EK::If) return e->a.size() == 3 && isNever(e->a[1].get()) && isNever(e->a[2].get());
    if (e->k == EK::Match) {  // a[0] es el valor; los casos, a[1]...
        for (size_t i = 1; i < e->a.size(); i++)
            if (!isNever(e->a[i].get())) return false;
        return e->a.size() > 1;
    }
    return false;
}

namespace {

// [] o [:] (también { [] }): un literal vacío, cuyo tipo sale del contexto.
bool pureEmpty(const Expr* e) {
    if (e->k == EK::SliceLit) return e->a.empty();
    if (e->k == EK::Block)
        return !e->isUnsafe && e->stmts.size() == 1 && e->stmts[0]->k == SK::Expr && pureEmpty(e->stmts[0]->e.get());
    return false;
}
bool emptyIsMap(const Expr* e) { return e->k == EK::SliceLit ? e->isMap : emptyIsMap(e->stmts[0]->e.get()); }

// Una copia del árbol tal como sale del parser (sin anotaciones de sema), para
// revisarla a modo de prueba sin tocar el original: sema cambia el árbol al revisarlo.
ExprP cloneExpr(const Expr* e);
StmtP cloneStmt(const Stmt* s) {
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
ExprP cloneExpr(const Expr* e) {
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
std::string zeroText(const Type& t) {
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
bool allNumeric(const Type& t) {
    if (t.numeric()) return true;
    if (!t.isStruct()) return false;
    for (auto& f : t.s->fields)
        if (!allNumeric(f.ty)) return false;
    return true;
}

// El tipo numérico común de todos los campos (para multiplicar por un número), o Error.
TK uniformKind(const Type& t) {
    if (t.numeric()) return t.k;
    if (!t.isStruct() || t.s->fields.empty()) return TK::Error;
    TK k = uniformKind(t.s->fields[0].ty);
    for (auto& f : t.s->fields)
        if (uniformKind(f.ty) != k) return TK::Error;
    return k;
}

std::string plural(size_t n, const char* one, const char* many) {
    return std::to_string(n) + " " + (n == 1 ? one : many);
}

void toFloat(Expr* e) {
    e->k = EK::Float;
    e->fval = (double)e->ival;
    e->ty = FLOAT;
}

// Un literal numérico toma el tipo que se espera de él: en "x + 1" con x: u8, el 1
// es u8. Devuelve false si no es un literal o no puede tener ese tipo.
bool fitsLiteral(Expr* e, const Type& t) {
    if (!t.numeric()) return false;
    if (e->k == EK::Float) return t.isFloat();
    if (e->k != EK::Int) return false;
    if (t.k == TK::U8) return e->ival >= 0 && e->ival <= 255;
    if (t.k == TK::I32) return e->ival >= INT32_MIN && e->ival <= INT32_MAX;
    return true;
}

bool retypeLiteral(Expr* e, const Type& t) {
    if (!fitsLiteral(e, t)) return false;
    if (e->k == EK::Int && t.isFloat()) {
        e->k = EK::Float;
        e->fval = (double)e->ival;
    }
    e->ty = Type::of(t.k);
    return true;
}

static std::string sigName(const Param& p) {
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

// ---------------------------------------------------------------- tipos

// ¿Todos los campos (aplanando los structs anidados) son números o bool?
static bool soaLeaves(const StructDecl* d) {
    for (auto& f : d->fields) {
        if (f.ty.isStruct()) {
            if (!soaLeaves(f.ty.s)) return false;
        } else if (!f.ty.scalar()) {
            return false;
        }
    }
    return true;
}

Type Sema::resolve(const TypeAnn& a) {
    if (a.soa) {
        diag.error(a.loc, M("soa solo se puede usar en el tipo de un dato"), M("por ejemplo: data Ps: soa []Particula = []"));
        return ERR;
    }
    if (a.fn) {
        diag.error(a.loc, M("un tipo función solo puede ser el de un parámetro de fn"),
                   M("por ejemplo: fn aplicar(f: fn(int) int, x: int) int = f(x)"));
        return ERR;
    }
    if (a.map) {  // [K: V]
        Type k = resolve(a.args[0]);
        indirecto++;
        Type v = resolve(a.args[1]);
        indirecto--;
        if (k.err() || v.err()) return ERR;
        if (!keyType(k)) {
            diag.error(a.args[0].loc, M("las claves de un diccionario son int, string, enums o tuplas de ellos, pero esta es ") + typeName(k));
            return ERR;
        }
        if (v.fallible || v.k == TK::RawPtr) {
            diag.error(a.args[1].loc, M("el valor de un diccionario no puede ser ") + typeName(v));
            return ERR;
        }
        Type m = mapOf(k, v);
        return a.fallible ? m.orError() : m;
    }
    if (a.slice && a.name == "[]") {  // [][]T: un slice de slices
        indirecto++;
        Type el = resolve(a.args[0]);
        indirecto--;
        if (el.err()) return ERR;
        if (el.fallible || el.k == TK::RawPtr) {
            diag.error(a.args[0].loc, M("un slice no puede contener ") + typeName(el));
            return ERR;
        }
        Type t = Type::sliceOf(el);
        return a.fallible ? t.orError() : t;
    }
    Type el;
    std::string tk = typeKey(a.name, a.qual, a.loc);
    if (!a.qual.empty() && tk.empty()) {
        noModule(a.qual, a.loc);
        return ERR;
    }
    if (a.qual.empty() && subst && subst->count(a.name)) {  // un tipo genérico, en una versión
        el = subst->at(a.name);
        if (el.k == TK::Slice && a.ptr) {
            diag.error(a.loc, M("aquí ") + a.name + M(" es ") + typeName(el) + M(", y no hay punteros a slices"));
            return ERR;
        }
        if (!a.slice && !a.ptr) return a.fallible ? el.orError() : el;
    } else if (a.name == "int" || a.name == "i64") el = INT;
    else if (a.name == "float" || a.name == "f64") el = FLOAT;
    else if (a.name == "i32") el = Type::of(TK::I32);
    else if (a.name == "u8") el = Type::of(TK::U8);
    else if (a.name == "f32") el = Type::of(TK::F32);
    else if (a.name == "bool") el = BOOL;
    else if (a.name == "string" && a.qual.empty()) el = STR;
    else if (structs.count(tk)) {
        StructDecl* d = structs[tk];
        std::string shown = (a.qual.empty() ? "" : a.qual + ".") + a.name;
        if (privateUse(d, shown, a.loc)) return ERR;
        if (d->isGeneric()) {
            std::string ps;
            for (auto& tp : d->typeParams) ps += (ps.empty() ? "" : ", ") + tp;
            if (a.args.size() != d->typeParams.size()) {
                std::string ints;
                for (size_t k = 0; k < d->typeParams.size(); k++) ints += (k ? ", " : "") + std::string("int");
                if (a.args.empty())
                    diag.error(a.loc, "'" + shown + M("' es genérico: escribe sus tipos"),
                               M("por ejemplo: ") + shown + "[" + ints + "]");
                else
                    diag.error(a.loc, "'" + shown + "[" + ps + M("]' lleva ") +
                                          plural(d->typeParams.size(), M("tipo"), M("tipos")) + M(", pero le diste ") +
                                          std::to_string(a.args.size()));
                return ERR;
            }
            std::vector<Type> args;
            int ind = indirecto;
            indirecto = 0;  // Par[Nodo, int] guarda un Nodo adentro
            for (auto& x : a.args) {
                Type t = resolve(x);
                if (t.err()) {
                    indirecto = ind;
                    return ERR;
                }
                if (t.fallible || t.k == TK::RawPtr) {
                    diag.error(x.loc, M("el tipo de un genérico no puede ser ") + typeName(t));
                    indirecto = ind;
                    return ERR;
                }
                args.push_back(t);
            }
            indirecto = ind;
            d = instStruct(d, args);
        } else if (!a.args.empty()) {
            diag.error(a.loc, "'" + shown + M("' no es genérico: escribe ") + shown + M(" sin tipos entre corchetes"));
            return ERR;
        } else if (d->state != 2 && structDepth > 0 && (a.slice || indirecto > 0)) {
            if (d->state == 0) porResolver.push_back(d);  // []Nodo dentro de Nodo: no hace falta su tamaño
        } else if (d->state != 2) {
            auto saved = subst;  // sus campos no usan los tipos genéricos de quien lo nombra
            subst = nullptr;
            resolveStruct(d);
            subst = saved;
        }
        if (d->state == 1 && !a.slice && indirecto == 0 && d->genericOf) {  // A[T] { a: A[T] }
            diag.error(a.loc, M("el tipo '") + d->name + M("' se contiene a sí mismo"),
                       M("un valor no puede contener otro de su mismo tipo (ocuparía memoria sin fin): usa []") + d->name +
                           M(", que puede estar vacío"));
            return ERR;
        }
        el = d->isEnum ? Type::enumOf(d) : Type::structOf(d);
    } else {
        std::vector<std::string> c(SCALARS.begin(), SCALARS.end());
        for (auto& kv : structs) c.push_back(kv.first);
        std::string s = suggest(a.name, c);
        if (a.qual.empty() && !P.mods.empty())  // ¿es de un módulo que este archivo usa?
            for (auto& im : P.mods[modOf(a.loc)].imports)
                if (structs.count(P.mods[im.second].prefix + a.name)) s = im.first + "." + a.name;
        diag.error(a.loc, M("tipo desconocido '") + a.name + "'",
                   s.empty() ? M("los tipos son int, float, bool, string, i32, u8, f32, los declarados con 'type' y sus slices ([]int...)")
                             : M("¿quisiste decir '") + s + "'?");
        return ERR;
    }
    if (a.ptr) {
        if (!el.element()) {
            diag.error(a.loc, M("un puntero apunta a un número, bool, string, struct o enum"));
            return ERR;
        }
        return Type::ptrTo(el);
    }
    Type t = a.slice ? Type::sliceOf(el) : el;
    return a.fallible ? t.orError() : t;
}

// Resuelve los campos de un struct y calcula su tamaño (como el data layout de LLVM).
void Sema::resolveStruct(StructDecl* d) {
    if (d->state == 2) return;
    if (d->state == 1) {
        std::string n = d->shown.empty() || d->genericOf ? d->name : d->shown;  // P[int], no P
        diag.error(d->loc, M("el tipo '") + n + M("' se contiene a sí mismo"),
                   M("un valor no puede contener otro de su mismo tipo (ocuparía memoria sin fin): usa []") + n +
                       M(", que puede estar vacío"));
        d->state = 2;
        return;
    }
    int ind = indirecto;
    indirecto = 0;  // los campos de este struct empiezan de nuevo
    structDepth++;
    resolveStruct0(d);
    structDepth--;
    indirecto = ind;
    if (structDepth == 0)  // los que quedaron para después
        while (!porResolver.empty()) {
            StructDecl* x = porResolver.back();
            porResolver.pop_back();
            if (x->state == 0) resolveStruct(x);
        }
}

void Sema::resolveStruct0(StructDecl* d) {
    d->state = 1;
    if (d->isEnum) {
        if (d->variants.empty()) diag.error(d->loc, M("el enum '") + d->name + M("' no tiene variantes"));
        int words = 0;
        for (auto& v : d->variants) {
            resolveStruct(v.get());
            words = std::max(words, (v->size + 7) / 8);
        }
        d->payloadWords = words;
        d->size = 8 + 8 * words;
        d->align = 8;
        d->state = 2;
        return;
    }
    std::set<std::string> seen;
    int off = 0, al = 1;
    for (auto& f : d->fields) {
        if (!seen.insert(f.name).second) diag.error(f.loc, M("el campo '") + f.name + M("' está repetido"));
        if (f.ann.present) f.ty = resolve(f.ann);  // las entradas de un diccionario ya traen sus tipos
        if (f.ty.fallible) {
            noFallible(f.ty, f.ann, M("un campo"));
            f.ty = ERR;
        }
        if (f.ty.k == TK::RawPtr) {
            diag.error(f.ann.loc, M("un campo no puede ser un puntero"), M("los punteros solo viven en variables y parámetros"));
            f.ty = ERR;
        }
        if (f.ty.err()) f.ty = INT;  // para seguir revisando sin errores en cascada
        int fa = alignOf(f.ty);
        off = (off + fa - 1) / fa * fa + sizeOf(f.ty);
        al = std::max(al, fa);
    }
    if (d->fields.empty() && !d->parent) diag.error(d->loc, M("el tipo '") + d->name + M("' no tiene campos"));
    d->align = al;
    d->size = std::max(al, (off + al - 1) / al * al);
    d->state = 2;
}

// ---------------------------------------------------------------- tipos genéricos

// ¿La anotación usa alguno de los tipos genéricos (T, []T, Par[T, int]...)?
static bool mentions(const TypeAnn& a, const std::function<bool(const std::string&)>& isTP) {
    if (a.fn) return false;
    if (a.args.empty()) return a.qual.empty() && isTP(a.name);
    for (auto& x : a.args)
        if (mentions(x, isTP)) return true;
    return false;
}

// La versión de una plantilla para unos tipos: Par[int, string]. Se crea una sola
// vez, con copias de los campos (y variantes) resueltas con A → int, B → string.
StructDecl* Sema::instStruct(StructDecl* g, const std::vector<Type>& args) {
    std::string key = g->isTuple ? "(" : g->name + "[";
    for (size_t i = 0; i < args.size(); i++) key += (i ? ", " : "") + typeName(args[i]);
    key += g->isTuple ? ")" : "]";
    auto it = structInst.find(key);
    if (it != structInst.end()) return it->second;
    auto d = std::make_unique<StructDecl>();
    StructDecl* r = d.get();
    r->name = key;
    r->shown = g->name;
    r->loc = g->loc;
    r->isPrivate = g->isPrivate;
    r->isEnum = g->isEnum;
    r->isTuple = g->isTuple;
    r->genericOf = g;
    r->typeArgs = args;
    for (size_t i = 0; i < args.size(); i++) r->subst[g->typeParams[i]] = args[i];
    auto copyFields = [](const StructDecl* from, StructDecl* to) {
        for (auto& f : from->fields) {
            Field c = f;
            c.ty = Type();
            to->fields.push_back(c);
        }
    };
    copyFields(g, r);
    for (auto& v : g->variants) {
        auto V = std::make_unique<StructDecl>();
        V->name = v->name;
        V->loc = v->loc;
        V->parent = r;
        V->tag = v->tag;
        copyFields(v.get(), V.get());
        r->variants.push_back(std::move(V));
    }
    structInst[key] = r;
    structInsts.push_back(std::move(d));
    auto saved = subst;
    subst = &r->subst;
    resolveStruct(r);
    subst = saved;
    return r;
}

// Deduce los tipos genéricos de la anotación a a partir del tipo t de un valor:
// T con int, []T con []int, Par[T, U] con Par[int, string]. Anota en b; devuelve
// un error si un mismo tipo genérico sale distinto, o "" si está bien.
std::string Sema::unify(const TypeAnn& a, Type t, std::map<std::string, Type>& b,
                        const std::function<bool(const std::string&)>& isTP) {
    t = valueOf(t).base();
    if (a.map) {  // [K: V] con [string: int]
        if (!isMap(t)) return M("se esperaba un diccionario, pero es ") + typeName(t);
        std::string err = unify(a.args[0], t.s->fields[0].ty, b, isTP);
        return err.empty() ? unify(a.args[1], t.s->fields[1].ty, b, isTP) : err;
    }
    if (a.slice) {
        if (t.k != TK::Slice) return M("se esperaba un slice, pero es ") + typeName(t);
        t = t.elem(0);
        if (a.name == "[]") return unify(a.args[0], t, b, isTP);  // [][]T
    }
    if (a.args.empty()) {
        if (!a.qual.empty() || !isTP(a.name)) return "";
        if (t.isVoid()) return M("no puedo deducir ") + a.name;
        auto it = b.find(a.name);
        if (it == b.end()) b[a.name] = t;
        else if (it->second != t)
            return a.name + M(" tendría que ser ") + typeName(it->second) + M(" y también ") + typeName(t);
        return "";
    }
    if ((t.k != TK::Struct && t.k != TK::Enum) || !t.s->genericOf) return "";  // lo informa la revisión de tipos
    auto g = structs.find(typeKey(a.name, a.qual, a.loc));
    if (g == structs.end() || g->second != t.s->genericOf) return "";
    for (size_t i = 0; i < a.args.size() && i < t.s->typeArgs.size(); i++) {
        std::string err = unify(a.args[i], t.s->typeArgs[i], b, isTP);
        if (!err.empty()) return err;
    }
    return "";
}

// Crear un valor de un tipo genérico, Par(1, "x") o Algo(3): la versión sale del
// tipo esperado (let p: Par[int, string] = ...) o de los argumentos. st es la
// plantilla o una de sus variantes; devuelve lo mismo en la versión.
const StructDecl* Sema::genericCtor(Expr* e, const StructDecl* st, const Type* want, std::vector<Type>& pre) {
    const StructDecl* g = st->parent ? st->parent : st;
    auto inVersion = [&](const StructDecl* v) { return st->parent ? v->variant(st->name) : v; };
    if (want) {
        Type w = want->base();
        if ((w.k == TK::Struct || w.k == TK::Enum) && w.s->genericOf == g) return inVersion(w.s);
    }
    auto isTP = [&](const std::string& n) {
        return std::find(g->typeParams.begin(), g->typeParams.end(), n) != g->typeParams.end();
    };
    std::map<std::string, Type> b;
    for (size_t i = 0; i < e->a.size(); i++) {
        int idx = (int)i;
        if (i < e->argNames.size() && !e->argNames[i].empty()) idx = st->index(e->argNames[i]);
        if (idx < 0 || idx >= (int)st->fields.size()) continue;  // construct lo informa
        const TypeAnn& fa = st->fields[idx].ann;
        if (!mentions(fa, isTP)) continue;  // con tipo fijo: se revisa después, con ese tipo
        // [] o [:] no dicen su tipo: se revisan después, con el que digan los demás.
        if (e->a[i]->k == EK::SliceLit && e->a[i]->a.empty()) continue;
        Type t = ex(e->a[i].get());
        pre[i] = t;
        if (t.err()) return nullptr;
        std::string err = unify(fa, t, b, isTP);
        if (!err.empty()) {
            diag.error(e->a[i]->loc, M("al crear ") + e->s + ": " + err);
            return nullptr;
        }
    }
    std::vector<Type> args;
    std::string gname = g->name.substr(g->name.rfind('.') == std::string::npos ? 0 : g->name.rfind('.') + 1);
    std::string missing, example = (e->qual.empty() ? "" : e->qual + ".") + gname + "[";
    for (size_t k = 0; k < g->typeParams.size(); k++) {
        const std::string& tp = g->typeParams[k];
        if (b.count(tp)) args.push_back(b[tp]);
        else missing += (missing.empty() ? "" : ", ") + tp;
        example += (k ? ", " : "") + (b.count(tp) ? typeName(b[tp]) : std::string("int"));
    }
    example += "]";
    if (!missing.empty()) {
        diag.error(e->loc, M("no puedo deducir ") + missing + M(" al crear ") + (e->qual.empty() ? "" : e->qual + ".") + e->s +
                               M(": los argumentos no lo dicen"),
                   M("escribe el tipo donde lo guardas, por ejemplo: let x: ") + example + " = ...");
        return nullptr;
    }
    return inVersion(instStruct(const_cast<StructDecl*>(g), args));
}

// Una variante sin datos de un enum genérico (Nada): su versión sale del tipo esperado.
const StructDecl* Sema::genericVariant(const StructDecl* v, const Type* want, Loc l, const std::string& shown) {
    if (want) {
        Type w = want->base();
        if (w.k == TK::Enum && w.s->genericOf == v->parent) return w.s->variant(v->name);
    }
    const std::string& pn = v->parent->name;
    size_t dot = shown.rfind('.');
    std::string example = (dot == std::string::npos ? "" : shown.substr(0, dot + 1)) +
                          pn.substr(pn.rfind('.') == std::string::npos ? 0 : pn.rfind('.') + 1) + "[";
    for (size_t k = 0; k < v->parent->typeParams.size(); k++) example += (k ? ", " : "") + std::string("int");
    example += "]";
    diag.error(l, M("no sé de qué tipo es '") + shown + "': " + example.substr(0, example.find('[')) + M(" es genérico"),
               M("escribe el tipo donde lo guardas, por ejemplo: let x: ") + example + " = " + shown);
    return nullptr;
}

// ---------------------------------------------------------------- diccionarios

// [K: V]: un slice de Entry[K, V] { key: K, value: V }, ordenado por clave. El
// struct de las entradas se crea una vez por par de tipos.
Type Sema::mapOf(const Type& k, const Type& v) {
    std::string key = "Entry[" + typeName(k) + ", " + typeName(v) + "]";
    auto it = structInst.find(key);
    if (it == structInst.end()) {
        auto d = std::make_unique<StructDecl>();
        d->name = key;
        d->shown = "Entry";
        d->mapEntry = true;
        Field fk, fv;
        fk.name = "key";
        fk.ty = k;
        fv.name = "value";
        fv.ty = v;
        d->fields = {fk, fv};
        StructDecl* r = d.get();
        structInst[key] = r;
        structInsts.push_back(std::move(d));
        // [string: Json] dentro de Json: la entrada guarda un Json, que todavía no
        // tiene tamaño; se resuelve al terminar.
        bool espera = structDepth > 0 && ((v.s && (v.k == TK::Struct || v.k == TK::Enum) && v.s->state != 2) ||
                                          (k.s && k.k == TK::Struct && k.s->state != 2));
        if (espera) porResolver.push_back(r);
        else resolveStruct(r);
        it = structInst.find(key);
    }
    return Type::sliceOf(Type::structOf(it->second));
}

// La construcción de una entrada, Entry(k, v), ya revisada.
ExprP Sema::entry(ExprP k, ExprP v, const Type& m, Loc l) {
    auto c = std::make_unique<Expr>(EK::Call, l);
    c->s = "Entry";
    c->st = m.s;
    c->fieldOf = {0, 1};
    c->ty = Type::structOf(m.s);
    c->a.push_back(std::move(k));
    c->a.push_back(std::move(v));
    return c;
}

// ["pan": 3, "leche": 2] y [:]. Los pares se vuelven entradas; codegen las ordena
// por clave y, si una clave se repite, se queda con la última.
Type Sema::mapLit(Expr* e, const Type* want) {
    bool known = want && isMap(want->base());
    Type w = known ? want->base() : ERR;
    if (e->a.empty()) {
        if (known) return w;
        if (want && want->err()) return ERR;  // la anotación ya tenía un error
        diag.error(e->loc, M("no puedo saber de qué tipo es este diccionario vacío"),
                   M("anota el tipo, por ejemplo: let m: [string: int] = [:]"));
        return ERR;
    }
    Type kw = known ? w.s->fields[0].ty : ERR, vw = known ? w.s->fields[1].ty : ERR;
    std::vector<Type> ks, vs;
    bool bad = false, anyFloat = false;
    for (size_t i = 0; i < e->a.size(); i += 2) {
        Type k = ex(e->a[i].get(), known ? &kw : nullptr);
        Type v = ex(e->a[i + 1].get(), known ? &vw : nullptr);
        if (k.err() || v.err()) bad = true;
        if (v.k == TK::Float) anyFloat = true;
        ks.push_back(k);
        vs.push_back(v);
    }
    if (bad) return ERR;
    Type kt = known ? kw : ks[0], vt = known ? vw : (anyFloat && vs[0].k == TK::Int ? FLOAT : vs[0]);
    if (!keyType(kt)) {
        diag.error(e->a[0]->loc, M("las claves de un diccionario son int, string, enums o tuplas de ellos, pero esta es ") + typeName(kt));
        return ERR;
    }
    if (vt.isVoid() || vt.k == TK::Stream || vt.k == TK::RawPtr) {
        diag.error(e->a[1]->loc, M("el valor de un diccionario no puede ser ") + typeName(vt));
        return ERR;
    }
    for (size_t j = 0; j < ks.size(); j++) {
        Expr* ke = e->a[2 * j].get();
        Expr* ve = e->a[2 * j + 1].get();
        if (!assignable(ks[j], kt)) {
            diag.error(ke->loc, M("todas las claves deben ser ") + typeName(kt) + M(", pero esta es ") + typeName(ks[j]));
            bad = true;
        }
        if (vt.k == TK::Float && vs[j].k == TK::Int && ve->k == EK::Int) toFloat(ve);
        else if (!assignable(vs[j], vt)) {
            diag.error(ve->loc, M("todos los valores deben ser ") + typeName(vt) + M(", pero este es ") + typeName(vs[j]));
            bad = true;
        }
    }
    if (bad) return ERR;
    Type m = mapOf(kt, vt);
    std::vector<ExprP> pairs = std::move(e->a);
    e->a.clear();
    for (size_t i = 0; i < pairs.size(); i += 2) {
        Loc l = pairs[i]->loc;
        e->a.push_back(entry(std::move(pairs[i]), std::move(pairs[i + 1]), m, l));
    }
    return m;
}

// m[k]: !V, un error si la clave no está.
Type Sema::mapIndex(Expr* e, const Type& m) {
    if (e->range) {
        diag.error(e->loc, M("un diccionario no se puede cortar"), M("para tomar una parte: m |> filter(e => ...)"));
        return ERR;
    }
    const Type& kt = m.s->fields[0].ty;
    Type k = ex(e->a[1].get(), &kt);
    if (k.err()) return ERR;
    if (!assignable(k, kt)) {
        diag.error(e->a[1]->loc, M("las claves de este diccionario son ") + typeName(kt) + M(", pero esto es ") + typeName(k));
        return ERR;
    }
    return m.s->fields[1].ty.orError();
}

// m with ["pan": 4, "sal": 1]: un diccionario nuevo con esas claves agregadas o
// cambiadas. a[1] queda como un literal de diccionario con los cambios.
Type Sema::mapWith(Expr* e, const Type& m) {
    auto lit = std::make_unique<Expr>(EK::SliceLit, e->loc);
    lit->isMap = true;
    for (size_t i = 1; i < e->a.size(); i++) lit->a.push_back(std::move(e->a[i]));
    e->a.resize(1);
    Type t = ex(lit.get(), &m);
    if (t.err()) return ERR;
    if (t != m) {
        diag.error(e->loc, M("los cambios son ") + typeName(t) + M(", pero el diccionario es ") + typeName(m));
        return ERR;
    }
    e->a.push_back(std::move(lit));
    return m;
}

// xs with [2: 9, 0: 1]: una copia de xs con esos elementos cambiados. Los índices
// deben existir (como en xs[i]); en a quedan índices y valores alternados.
Type Sema::sliceWith(Expr* e, const Type& xs) {
    Type et = xs.elem(0);
    bool bad = false;
    for (size_t i = 1; i + 1 < e->a.size(); i += 2) {
        Type k = ex(e->a[i].get(), &INT);
        Type v = ex(e->a[i + 1].get(), &et);
        if (!k.err() && k.k != TK::Int) {
            diag.error(e->a[i]->loc, M("en un slice, with cambia posiciones: el índice debe ser un entero, pero es ") + typeName(k),
                       M("por ejemplo: xs with [0: 5]"));
            bad = true;
        }
        if (!v.err() && !assignable(v, et)) {
            diag.error(e->a[i + 1]->loc, M("los elementos de este slice son ") + typeName(et) + M(", pero esto es ") + typeName(v));
            bad = true;
        }
        if (k.err() || v.err()) bad = true;
    }
    return bad ? ERR : xs;
}

// ---------------------------------------------------------------- utilidades

const Type* Sema::local(const std::string& n) {
    if (ctxs.empty()) return nullptr;
    auto& sc = C().scopes;
    for (auto it = sc.rbegin(); it != sc.rend(); ++it) {
        auto f = it->find(n);
        if (f != it->end()) return &f->second.ty;
    }
    return nullptr;
}

std::vector<std::string> Sema::visibleNames() {
    std::vector<std::string> v;
    if (!ctxs.empty())
        for (auto& sc : C().scopes)
            for (auto& kv : sc) v.push_back(kv.first);
    for (auto& kv : slots) v.push_back(kv.first);
    for (auto& kv : fns) v.push_back(kv.first);
    return v;
}

Slot* Sema::findSlot(const std::string& name, const std::string& qual, Loc l, bool reportUnqualified) {
    if (!qual.empty() && aliasMod(qual, l) >= 0 && !arenas.count(own(qual, l))) {  // modulo.Dato
        auto it = slots.find(key(name, qual, l));
        if (it != slots.end()) {
            privateUse(it->second, qual + "." + name, l);  // se informa y se sigue con el dato
            return it->second;
        }
        if (reportUnqualified) diag.error(l, M("el módulo '") + qual + M("' no tiene un dato '") + name + "'");
        return nullptr;
    }
    if (!qual.empty()) {
        auto a = arenas.find(own(qual, l));
        if (a == arenas.end()) {
            std::vector<std::string> c;
            for (auto& kv : arenas) c.push_back(kv.first);
            std::string s = suggest(qual, c);
            diag.error(l, M("no existe la arena '") + qual + "'", s.empty() ? "" : M("¿quisiste decir '") + s + "'?");
            return nullptr;
        }
        std::vector<std::string> c;
        std::string sk = a->second->isSystem ? name : own(name, l);
        for (auto& s : a->second->slots) {
            if (s->name == sk) return s.get();
            c.push_back(s->name);
        }
        std::string s = suggest(name, c);
        diag.error(l, M("la arena '") + qual + M("' no tiene un dato '") + name + "'",
                   s.empty() ? "" : M("¿quisiste decir '") + s + "'?");
        return nullptr;
    }
    auto it = slots.find(own(name, l));
    if (it != slots.end()) return it->second;
    it = slots.find(name);  // los datos del sistema se ven desde todos los módulos
    if (it != slots.end() && it->second->arena->isSystem) return it->second;
    if (reportUnqualified) {
        std::vector<std::string> c;
        for (auto& kv : slots) c.push_back(kv.first);
        std::string s = suggest(name, c);
        diag.error(l, M("no existe el dato '") + name + "'",
                   s.empty() ? M("los datos se declaran con 'data' dentro de una arena") : M("¿quisiste decir '") + s + "'?");
    }
    return nullptr;
}

// Lo que puede hacer un proceso de fondo: imprimir (se muestra al publicar) y usar
// archivos. Lo demás cambia el plan, las arenas o el estado global del runtime, y
// tiene que correr en el hilo principal.
static bool backgroundAllows(const std::string& what) {
    static const std::set<std::string> ok = {"print",     "read_file",   "read_bytes", "list_dir",  "file_exists",
                                             "write_file", "append_file", "make_dir",   "load_sound",
                                             "exec",       "remove_file", "rename",     "file_info",
                                             "http_get",   "http_post",   "http_request"};
    return ok.count(what) > 0;
}

bool Sema::effects(Loc l, const std::string& what) {
    switch (C().k) {
        case CtxK::Proc:
            if (C().proc->background && !backgroundAllows(what)) {
                diag.error(l, M("un proceso de fondo no puede usar ") + what,
                           M("start, stop, load, unload, exit, la red, el sonido y la ventana corren en el hilo principal; "
                             "hazlo en otro proceso que reaccione al resultado"));
                return false;
            }
            if (what != "print") exclusive(std::string(M("usa ")) + what);
            return true;
        case CtxK::Init: return true;
        case CtxK::Fn:
            if (C().fn->isConst) diag.error(l, M("una constante no puede usar ") + what, M("mueve este efecto a un proceso"));
            else
                diag.error(l, M("las funciones fn son puras: no pueden usar ") + what,
                           M("mueve este efecto a un proceso; la función puede devolver el valor a usar"));
            return false;
        case CtxK::Guard:
            diag.error(l, M("la condición de when no puede usar ") + what);
            return false;
        case CtxK::DataInit:
            diag.error(l, M("el valor inicial de un dato no puede usar ") + what);
            return false;
    }
    return false;
}

void Sema::readSlot(Slot* s, Loc l) {
    switch (C().k) {
        case CtxK::Fn:
            if (C().fn->isConst)
                diag.error(l, M("una constante no puede leer el dato '") + s->name + "'",
                           M("una constante vale siempre lo mismo; para un valor que cambia usa el dato"));
            else
                diag.error(l, M("las funciones fn son puras: no pueden leer el dato '") + s->name + "'",
                           M("pásalo como parámetro desde el proceso que lo lee"));
            break;
        case CtxK::DataInit:
            diag.error(l, M("el valor inicial de un dato no puede leer otros datos ('") + s->name + "')");
            break;
        case CtxK::Guard: C().proc->trigSlots.insert(s); break;
        case CtxK::Init: checkInitLoaded(s, l); break;
        case CtxK::Proc: {
            Process* pr = C().proc;
            if (pr->readable.count(s)) pr->usedRead.insert(s);
            else if (pr->writable.count(s))
                diag.error(l, "'" + s->name + M("' es write (solo escritura) en el proceso '") + pr->name + "'",
                           M("para leerlo y reescribirlo declara 'update ") + s->name + M("' en vez de 'write ") +
                               s->name + "'");
            else
                diag.error(l, M("el proceso '") + pr->name + M("' no declara que lee '") + s->name + "'",
                           M("agrega 'read ") + s->name + M("' en la cabecera del proceso"));
            break;
        }
    }
}

// Time y Now: los dos relojes. Los mensajes hablan de Time; para Now se cambia el nombre.
static std::string reloj(std::string m, const std::string& nombre) {
    for (size_t i = m.find("Time"); i != std::string::npos; i = m.find("Time", i + nombre.size())) m.replace(i, 4, nombre);
    return m;
}

void Sema::readTime(Loc l, const std::string& nombre) {
    switch (C().k) {
        case CtxK::Fn:
            if (C().fn->isConst) diag.error(l, reloj(M("una constante no puede leer Time"), nombre));
            else diag.error(l, reloj(M("las funciones fn son puras: no pueden leer Time"), nombre), M("pásalo como parámetro"));
            break;
        case CtxK::DataInit: diag.error(l, reloj(M("el valor inicial de un dato no puede leer Time"), nombre)); break;
        case CtxK::Guard:
            diag.error(l, reloj(M("when no puede depender de Time"), nombre), M("usa on tick(100ms) para activarte con el tiempo"));
            break;
        case CtxK::Init: break;
        case CtxK::Proc: {
            bool now = nombre == "Now";
            if (now ? C().proc->readsNow : C().proc->readsTime) (now ? C().proc->usedNow : C().proc->usedTime) = true;
            else
                diag.error(l, M("el proceso '") + C().proc->name + reloj(M("' no declara que lee 'Time'"), nombre),
                           reloj(M("agrega 'read Time' en la cabecera del proceso"), nombre));
            break;
        }
    }
}

void Sema::writeSlot(Slot* s, Loc l) {
    switch (C().k) {
        case CtxK::Fn:
            if (C().fn->isConst) diag.error(l, M("una constante no puede escribir el dato '") + s->name + "'");
            else
                diag.error(l, M("las funciones fn son puras: no pueden escribir el dato '") + s->name + "'",
                           M("devuelve el valor y deja que un proceso lo escriba"));
            break;
        case CtxK::Guard: diag.error(l, M("la condición de when no puede escribir datos")); break;
        case CtxK::DataInit: diag.error(l, M("el valor inicial de un dato no puede escribir otros datos")); break;
        case CtxK::Init:
            if (s->arena->isSystem && !s->sysOut) diag.error(l, "'" + s->name + M("' lo escribe el sistema"));
            s->escrito = true;
            checkInitLoaded(s, l);
            break;
        case CtxK::Proc: {
            Process* pr = C().proc;
            if (pr->writable.count(s)) pr->usedWrite.insert(s);
            else if (pr->readable.count(s))
                diag.error(l, M("el proceso '") + pr->name + M("' solo lee '") + s->name + "'",
                           M("para leerlo y reescribirlo declara 'update ") + s->name + "'");
            else
                diag.error(l, M("el proceso '") + pr->name + M("' no declara que escribe '") + s->name + "'",
                           M("agrega 'write ") + s->name + M("' (o 'update ") + s->name + M("' si también lo lee)"));
            break;
        }
    }
}

// ---------------------------------------------------------------- expresiones

Type Sema::ex_(Expr* e, const Type* want) {
    switch (e->k) {
        case EK::Int:
            if (want && want->numeric() && want->k != TK::Int) {
                if (!fitsLiteral(e, *want)) {
                    diag.error(e->loc, std::to_string(e->ival) + M(" no cabe en ") + typeName(*want),
                               want->k == TK::U8 ? M("u8 va de 0 a 255") : M("i32 va de -2147483648 a 2147483647"));
                    return ERR;
                }
                retypeLiteral(e, *want);
                return e->ty;
            }
            return INT;
        case EK::Float: return want && want->k == TK::F32 ? Type::of(TK::F32) : FLOAT;
        case EK::Bool: return BOOL;
        case EK::Str: return Type::of(TK::Str);
        case EK::Name: nameWant = want; return name(e);
        case EK::Field: return field(e);
        case EK::Unary: {
            if (e->s == "try") return tryE(e, want);
            Type t = ex(e->a[0].get(), e->s == "-" ? want : nullptr);
            if (t.err()) return ERR;
            if (e->s == "-") {
                if (!allNumeric(t)) {
                    diag.error(e->loc, M("'-' necesita un número, pero recibió ") + typeName(t));
                    return ERR;
                }
                return t;
            }
            if (t.k != TK::Bool) {
                diag.error(e->loc, M("'not' necesita un bool, pero recibió ") + typeName(t));
                return ERR;
            }
            return BOOL;
        }
        case EK::Binary: return binary(e, want);
        case EK::Index: {
            Type b = valueOf(ex(e->a[0].get()));
            if (isMap(b)) return mapIndex(e, b);
            bool bad = b.err();
            for (size_t k = 1; k < e->a.size(); k++) {
                if (!e->a[k]) continue;
                Type i = ex(e->a[k].get());
                if (i.err()) bad = true;
                else if (i.k != TK::Int) {
                    diag.error(e->a[k]->loc, M("el índice debe ser int, pero es ") + typeName(i));
                    bad = true;
                }
            }
            if (bad) return ERR;
            if (b.k == TK::RawPtr) {
                if (!inUnsafe()) diag.error(e->loc, M("leer a través de un puntero requiere unsafe"));
                if (e->range) diag.error(e->loc, M("un puntero no se puede cortar"), M("usa as_slice(p, n)"));
                return b.elem(0);
            }
            if (b.k != TK::Slice && !b.isStr()) {
                diag.error(e->loc, M("solo se pueden indexar slices y strings, pero esto es ") + typeName(b));
                return ERR;
            }
            if (e->range || b.isStr()) return b;  // un trozo; en un string, s[i] es un carácter
            return b.elem(0);
        }
        case EK::With: {
            Type b = ex(e->a[0].get());
            if (b.err() && speculating && e->isMap && e->a.size() >= 3) {  // acc with [k: v], con acc el comodín
                Type k = valueOf(ex(e->a[1].get())), v = valueOf(ex(e->a[2].get()));
                if (k.err() || v.err()) return ERR;
                if (holeKind == 0) return k.k == TK::Int ? Type::sliceOf(v) : ERR;
                return holeKind == 1 && keyType(k) ? mapOf(k, v) : ERR;
            }
            if (b.err()) return ERR;
            if (e->isMap && valueOf(b).k == TK::Slice && !isMap(valueOf(b))) return sliceWith(e, valueOf(b));
            if (e->isMap) {
                if (!isMap(b)) {
                    diag.error(e->loc, M("with [...] se usa con diccionarios y slices, pero esto es ") + typeName(b),
                               b.isStruct() ? M("para un struct: p with { campo: valor }") : "");
                    return ERR;
                }
                return mapWith(e, b);
            }
            if (isMap(b)) {
                diag.error(e->loc, M("para cambiar claves de un diccionario usa corchetes"), M("por ejemplo: m with [\"pan\": 4]"));
                return ERR;
            }
            if (!b.isStruct()) {
                diag.error(e->loc, M("with solo se usa con structs, pero esto es ") + typeName(b));
                return ERR;
            }
            bool bad = false;
            std::set<int> seen;
            for (size_t k = 1; k < e->a.size(); k++) {
                const std::string& f = e->argNames[k - 1];
                int idx = b.s->index(f);
                if (idx < 0) {
                    std::vector<std::string> c;
                    for (auto& fd : b.s->fields) c.push_back(fd.name);
                    std::string sg = suggest(f, c);
                    diag.error(e->a[k]->loc, b.s->name + M(" no tiene un campo '") + f + "'",
                               sg.empty() ? "" : M("¿quisiste decir '") + sg + "'?");
                    bad = true;
                    continue;
                }
                if (!seen.insert(idx).second) diag.error(e->a[k]->loc, M("el campo '") + f + M("' está repetido"));
                e->fieldOf.push_back(idx);
                const Type& ft = b.s->fields[idx].ty;
                Type t = ex(e->a[k].get(), &ft);
                if (!assignable(t, ft)) {
                    diag.error(e->a[k]->loc, M("el campo '") + f + M("' de ") + b.s->name + M(" es ") + typeName(ft) +
                                                 M(", pero recibió ") + typeName(t));
                    bad = true;
                }
            }
            return bad ? ERR : b;
        }
        case EK::SliceLit: return e->isMap ? mapLit(e, want) : sliceLit(e, want);
        case EK::Lambda:
            diag.error(e->loc, M("las funciones anónimas solo se pueden usar como argumento de map, filter o fold"),
                       M("por ejemplo: xs |> map(x => x * 2)"));
            return ERR;
        case EK::Block: {
            if (e->isUnsafe) {
                if (C().k == CtxK::Proc && C().proc->background)
                    diag.error(e->loc, M("un proceso de fondo no puede usar unsafe"),
                               M("no se puede saber qué toca el código de C desde otro hilo"));
                C().unsafeDepth++;
                exclusive(std::string(M("usa ")) + "unsafe");
            }
            Type t = block(e, want);
            if (e->isUnsafe) C().unsafeDepth--;
            return t;
        }
        case EK::If: return ifE(e, want);
        case EK::Match: return matchE(e, want);
        case EK::Call: return call(e, want);
    }
    return ERR;
}

Type Sema::name(Expr* e) {
    const Type* want = nameWant;
    nameWant = nullptr;
    if (speculating && e->qual.empty() && e->s == holeName && want && holeFits(want->base()) && holeHint.err())
        holeHint = want->base();  // f(acc) con f(xs: []int): acc es []int
    if (isModule(e->qual, e->loc) && !arenas.count(own(e->qual, e->loc))) return moduleName(e, want);
    if (!e->qual.empty() && !arenas.count(own(e->qual, e->loc))) {
        // No es Arena.Dato: es variable.campo.
        auto base = std::make_unique<Expr>(EK::Name, e->loc);
        base->s = e->qual;
        e->qual.clear();
        e->k = EK::Field;
        e->a.push_back(std::move(base));
        return field(e);
    }
    if (e->qual.empty()) {
        if (const Type* t = local(e->s)) return *t;
        if (e->s == "Time" || e->s == "Now") {
            e->isTime = true;
            readTime(e->loc, e->s);
            return FLOAT;
        }
    }
    if (Slot* s = findSlot(e->s, e->qual, e->loc, false)) {
        e->slot = s;
        readSlot(s, e->loc);
        return s->ty;
    }
    if (!e->qual.empty()) return ERR;  // findSlot ya reportó
    std::string k = own(e->s, e->loc);
    if (fns.count(k) && fns[k]->isConst) {  // una constante: se usa como una fn sin parámetros
        FnDecl* f = fns[k];
        if (f->state == 1) {
            diag.error(e->loc, M("la constante '") + f->name + M("' depende de sí misma"));
            return ERR;
        }
        e->k = EK::Call;
        e->fn = f;
        return fnRet(f, e->loc);
    }
    if (fns.count(k) || BUILTINS.count(e->s)) {
        diag.error(e->loc, "'" + e->s + M("' es una función; para llamarla escribe ") + e->s + "(...)");
        return ERR;
    }
    if (variants.count(k)) {
        const StructDecl* v = variants[k];
        if (!v->fields.empty()) {
            diag.error(e->loc, "'" + e->s + M("' lleva datos: escribe ") + e->s + "(...)");
            return ERR;
        }
        if (v->parent->isGeneric() && !(v = genericVariant(v, want, e->loc, e->s))) return ERR;
        e->st = v;
        return Type::enumOf(v->parent);
    }
    if (structs.count(k)) {
        diag.error(e->loc, "'" + e->s + M("' es un tipo; para crear un valor escribe ") + e->s + "(...)");
        return ERR;
    }
    if (aliasMod(e->s, e->loc) >= 0) {
        diag.error(e->loc, "'" + e->s + M("' es un módulo, no un valor"), M("para usar algo suyo escribe ") + e->s + M(".nombre"));
        return ERR;
    }
    if (arenas.count(k)) {
        diag.error(e->loc, "'" + e->s + M("' es una arena, no un valor"),
                   M("para nombrar uno de sus datos escribe ") + e->s + M(".Dato"));
        return ERR;
    }
    if (e->qual.empty() && (e->s == "PI" || e->s == "E")) {  // constantes de la biblioteca
        e->k = EK::Float;
        e->fval = e->s == "PI" ? 3.141592653589793 : 2.718281828459045;
        return ex_(e, nullptr);
    }
    std::string s = suggest(e->s, visibleNames());
    diag.error(e->loc, M("no existe '") + e->s + "'", s.empty() ? "" : M("¿quisiste decir '") + s + "'?");
    return ERR;
}

// modulo.nombre, sin llamar: un dato, una constante o una variante del módulo.
Type Sema::moduleName(Expr* e, const Type* want) {
    std::string k = key(e->s, e->qual, e->loc), shown = e->qual + "." + e->s;
    if (Slot* s = findSlot(e->s, e->qual, e->loc, false)) {
        e->slot = s;
        readSlot(s, e->loc);
        return s->ty;
    }
    if (fns.count(k) && fns[k]->isConst) {
        FnDecl* f = fns[k];
        if (privateUse(f, shown, e->loc)) return ERR;
        if (f->state == 1) {
            diag.error(e->loc, M("la constante '") + shown + M("' depende de sí misma"));
            return ERR;
        }
        e->k = EK::Call;
        e->fn = f;
        e->qual.clear();
        return fnRet(f, e->loc);
    }
    if (fns.count(k)) {
        diag.error(e->loc, "'" + shown + M("' es una función; para llamarla escribe ") + shown + "(...)");
        return ERR;
    }
    if (variants.count(k)) {
        const StructDecl* v = variants[k];
        if (privateUse(v, shown, e->loc)) return ERR;
        if (!v->fields.empty()) {
            diag.error(e->loc, "'" + shown + M("' lleva datos: escribe ") + shown + "(...)");
            return ERR;
        }
        if (v->parent->isGeneric() && !(v = genericVariant(v, want, e->loc, shown))) return ERR;
        e->st = v;
        e->qual.clear();
        return Type::enumOf(v->parent);
    }
    if (structs.count(k)) {
        diag.error(e->loc, "'" + shown + M("' es un tipo; para crear un valor escribe ") + shown + "(...)");
        return ERR;
    }
    std::vector<std::string> c;
    std::string pre = key("", e->qual, e->loc);
    auto add = [&](const std::string& n, bool hid) {
        if (!hid && n.compare(0, pre.size(), pre) == 0) c.push_back(n.substr(pre.size()));
    };
    for (auto& kv : fns) add(kv.first, hidden(kv.second, e->loc));
    for (auto& kv : slots) add(kv.first, hidden(kv.second, e->loc));
    for (auto& kv : variants) add(kv.first, hidden(kv.second, e->loc));
    std::string s = suggest(e->s, c);
    diag.error(e->loc, M("el módulo '") + e->qual + M("' no tiene '") + e->s + "'", s.empty() ? "" : M("¿quisiste decir '") + e->qual + "." + s + "'?");
    return ERR;
}

Type Sema::field(Expr* e) {
    Type b = ex(e->a[0].get());
    if (b.err()) return ERR;
    if (e->tupleDestr && (!b.isStruct() || !b.s->isTuple || (int64_t)b.s->fields.size() != e->ival)) {
        // let (a, b) = valor: se informa una vez por declaración, no por nombre.
        std::string k = e->a[0]->s + "@" + std::to_string(e->a[0]->loc.file);
        if (tupleErrs.insert(k).second) {
            if (!b.isStruct() || !b.s->isTuple)
                diag.error(e->loc, M("let (a, b) = ... toma los elementos de una tupla, pero esto es ") + typeName(b));
            else
                diag.error(e->loc, M("la tupla tiene ") + plural(b.s->fields.size(), M("elemento"), M("elementos")) +
                                       " (" + typeName(b) + M("), pero hay ") + std::to_string(e->ival) + M(" nombres"),
                           M("usa _ para ignorar un elemento"));
        }
        return ERR;
    }
    if (!b.isStruct()) {
        if (b.k == TK::Slice && b.e1 == TK::Struct)
            diag.error(e->loc, M("esto es ") + typeName(b) + M(", no un ") + b.s->name,
                       M("para tomar '") + e->s + M("' de cada elemento usa map(v => v.") + e->s + ")");
        else diag.error(e->loc, M("un valor de tipo ") + typeName(b) + M(" no tiene campos"));
        return ERR;
    }
    int idx = b.s->index(e->s);
    if (idx < 0 && b.s->isTuple) {
        diag.error(e->loc, typeName(b) + M(" no tiene un elemento ") + e->s,
                   M("los elementos se cuentan desde 0: de .0 a .") + std::to_string(b.s->fields.size() - 1));
        return ERR;
    }
    if (idx < 0) {
        std::vector<std::string> c;
        for (auto& f : b.s->fields) c.push_back(f.name);
        std::string s = suggest(e->s, c);
        diag.error(e->loc, b.s->name + M(" no tiene un campo '") + e->s + "'",
                   s.empty() ? "" : M("¿quisiste decir '") + s + "'?");
        return ERR;
    }
    e->field = idx;
    return b.s->fields[idx].ty;
}

Type Sema::binary(Expr* e, const Type* want) {
    const std::string& op = e->s;
    Expr* L = e->a[0].get();
    Expr* R = e->a[1].get();
    if (op == "else") return elseE(e, want);
    bool arith = op == "+" || op == "-" || op == "*" || op == "/" || op == "%";
    bool logic = op == "and" || op == "or";

    Type lt, rt;
    bool wantSlice = arith && want && want->k == TK::Slice;
    if (pureEmpty(L) && !pureEmpty(R) && !wantSlice) {  // [] == xs, [] + xs: el vacío toma el tipo de la derecha
        rt = ex(R);
        Type g = valueOf(rt);
        lt = ex(L, g.k == TK::Slice ? &g : nullptr);
    } else {
        lt = ex(L, (arith && want && (want->numeric() || want->k == TK::Slice)) ? want : nullptr);
        if (op == "+" && lt.k == TK::Stream && lt.width == 1) lt = valueOf(lt);
        // El tipo de la izquierda guía a la derecha: literales (x * 2), slices y la
        // versión de un genérico (Elegido != Nada).
        Type lg = valueOf(lt);
        rt = ex(R, (lt.numeric() || lg.k == TK::Slice || lt.k == TK::Enum || lt.k == TK::Struct) ? &lg : nullptr);
    }
    if (lt.numeric() && rt.numeric() && lt != rt && retypeLiteral(L, rt)) lt = rt;
    if (speculating && lt.err() != rt.err()) {  // revisando a modo de prueba: ERR es un comodín
        bool cmp = op == "==" || op == "!=" || op == "<" || op == ">" || op == "<=" || op == ">=";
        return cmp || logic ? BOOL : valueOf(lt.err() ? rt : lt);
    }
    if (lt.err() || rt.err()) return ERR;
    if (lt.k == TK::RawPtr || rt.k == TK::RawPtr) {  // p + n, p - n, p - q, p == q
        bool cmp = op == "==" || op == "!=";
        if (!cmp && !inUnsafe()) diag.error(e->loc, M("la aritmética de punteros requiere unsafe"));
        if (lt.k == TK::RawPtr && rt.isInt() && rt.k == TK::Int && (op == "+" || op == "-")) return lt;
        if (lt == rt && op == "-") return INT;
        if (lt == rt && cmp) return BOOL;
        diag.error(e->loc, "'" + op + M("' no está definido entre ") + typeName(lt) + M(" y ") + typeName(rt),
                   M("con punteros: p + n, p - n, p - q, p == q"));
        return ERR;
    }
    if (lt.isStruct() || rt.isStruct()) return structBinary(e, lt, rt);
    if ((isMap(lt) || isMap(valueOf(rt))) && op != "==" && op != "!=") {
        diag.error(e->loc, "'" + op + M("' no se usa con diccionarios"),
                   op == "+" ? M("para agregar claves: m with [\"pan\": 4]") : "");
        return ERR;
    }
    if ((lt.k == TK::Slice || valueOf(rt).k == TK::Slice) && op == "+") {  // concatenación de slices
        if (valueOf(rt) != lt) {
            diag.error(e->loc, M("'+' entre slices necesita dos del mismo tipo, pero recibió ") + typeName(lt) + M(" y ") +
                                   typeName(valueOf(rt)));
            return ERR;
        }
        return lt;
    }
    if (lt.isStr() || rt.isStr()) {
        if (lt != rt) {
            diag.error(e->loc, "'" + op + M("' entre ") + typeName(lt) + M(" y ") + typeName(rt) + M(" no está definido"),
                       op == "+" ? M("para armar un texto con valores usa interpolación: \"total: {x}\"") : M("convierte con str(x)"));
            return ERR;
        }
        if (op == "+") return STR;
        if (arith || logic) {
            diag.error(e->loc, "'" + op + M("' no se puede usar con strings"), M("+ concatena; == y < comparan"));
            return ERR;
        }
        return BOOL;  // == != < <= > >=: orden lexicográfico
    }

    if (logic) {
        if (lt.k != TK::Bool || rt.k != TK::Bool) {
            diag.error(e->loc, "'" + op + M("' necesita dos bool, pero recibió ") + typeName(lt) + M(" y ") + typeName(rt));
            return ERR;
        }
        return BOOL;
    }
    if (lt.numeric() && rt.numeric() && lt != rt) {
        diag.error(e->loc, M("no se pueden mezclar ") + typeName(lt) + M(" y ") + typeName(rt) + M(" en '") + op + "'",
                   M("convierte uno de los dos: ") + typeName(rt) + M("(x) o ") + typeName(lt) + "(x)");
        return ERR;
    }
    if (arith) {
        if (!lt.numeric() || !rt.numeric()) {
            diag.error(e->loc, "'" + op + M("' necesita números, pero recibió ") + typeName(lt) + M(" y ") + typeName(rt));
            return ERR;
        }
        return lt;
    }
    if (op == "==" || op == "!=") {
        if ((!lt.scalar() && lt.k != TK::Enum && lt.k != TK::RawPtr && lt.k != TK::Slice) || lt != rt) {
            diag.error(e->loc, M("no se puede comparar ") + typeName(lt) + M(" con ") + typeName(rt));
            return ERR;
        }
        return BOOL;
    }
    if (!lt.numeric() || !rt.numeric()) {
        diag.error(e->loc, "'" + op + M("' necesita números, pero recibió ") + typeName(lt) + M(" y ") + typeName(rt));
        return ERR;
    }
    return BOOL;
}

// Operadores campo a campo: v + w, v - w, v * 2.0, 2.0 * v, v / 2.0, v == w.
Type Sema::structBinary(Expr* e, Type lt, Type rt) {
    const std::string& op = e->s;
    if (op == "==" || op == "!=") {
        if (lt != rt) {
            diag.error(e->loc, M("no se puede comparar ") + typeName(lt) + M(" con ") + typeName(rt));
            return ERR;
        }
        return BOOL;
    }
    if (op == "+" || op == "-") {
        if (lt != rt) {
            diag.error(e->loc, "'" + op + M("' entre structs necesita dos valores del mismo tipo, pero recibió ") +
                                   typeName(lt) + M(" y ") + typeName(rt));
            return ERR;
        }
        if (!allNumeric(lt)) {
            diag.error(e->loc, "'" + op + M("' necesita que todos los campos de ") + typeName(lt) + M(" sean números"));
            return ERR;
        }
        return lt;
    }
    if (op == "*" || op == "/") {
        bool structLeft = lt.isStruct();
        Type st = structLeft ? lt : rt, sc = structLeft ? rt : lt;
        Expr* scE = e->a[structLeft ? 1 : 0].get();
        if (sc.isStruct()) {
            diag.error(e->loc, "'" + op + M("' entre dos structs no está definido"),
                       M("multiplica o divide por un número, o construye el resultado campo por campo"));
            return ERR;
        }
        if (!structLeft && op == "/") {
            diag.error(e->loc, M("no se puede dividir un número entre un ") + typeName(st));
            return ERR;
        }
        TK k = uniformKind(st);
        if (k == TK::Error) {
            diag.error(e->loc, M("para usar '") + op + M("' con ") + typeName(st) +
                                   M(", todos sus campos deben ser del mismo tipo numérico"));
            return ERR;
        }
        if (sc.k != k && retypeLiteral(scE, Type::of(k))) {
        } else if (sc.k != k) {
            diag.error(scE->loc, typeName(st) + M(" tiene campos ") + typeName(Type::of(k)) + M(", así que '") + op +
                                     M("' necesita un ") + typeName(Type::of(k)) + M(", pero recibió ") + typeName(sc));
            return ERR;
        }
        return st;
    }
    diag.error(e->loc, M("el operador '") + op + M("' no se puede usar con ") + typeName(lt.isStruct() ? lt : rt));
    return ERR;
}

Type Sema::sliceLit(Expr* e, const Type* want) {
    bool known = want && want->k == TK::Slice;
    if (e->a.empty()) {
        if (known) return *want;
        diag.error(e->loc, M("no puedo saber de qué tipo es este slice vacío"),
                   M("anota el tipo, por ejemplo: let xs: []int = []"));
        return ERR;
    }
    Type ew = known ? want->elem(0) : ERR;
    std::vector<Type> ts(e->a.size());
    std::vector<bool> done(e->a.size());
    if (!known) {  // [[1, 2], []]: el tipo de los slices vacíos sale del primero que no lo es
        auto empty = [](Expr* x) { return x->k == EK::SliceLit && x->a.empty(); };
        for (size_t i = 0; i < e->a.size(); i++)
            if (!empty(e->a[i].get())) {
                ts[i] = ex(e->a[i].get());
                done[i] = true;
                if (ts[i].k == TK::Stream) ts[i] = valueOf(ts[i]);
                if (ts[i].k == TK::Slice) {
                    ew = ts[i];
                    known = true;
                }
                break;
            }
    }
    bool anyFloat = false, bad = false;
    for (size_t i = 0; i < e->a.size(); i++) {
        if (!done[i]) ts[i] = ex(e->a[i].get(), known ? &ew : nullptr);
        if (ts[i].k == TK::Stream) ts[i] = valueOf(ts[i]);  // [xs |> map(...)]: se recolecta
        Type t = ts[i];
        if (t.err()) bad = true;
        if (t.k == TK::Float) anyFloat = true;
    }
    if (bad) return ERR;
    Type target = anyFloat ? FLOAT : ts[0];
    if (!target.element()) {
        diag.error(e->a[0]->loc, M("un slice solo puede contener números, bool, string, structs, enums u otros slices, pero esto es ") +
                                     typeName(target));
        return ERR;
    }
    for (size_t i = 0; i < e->a.size(); i++) {
        if (ts[i] == target) continue;
        if (target.k == TK::Float && e->a[i]->k == EK::Int) {
            toFloat(e->a[i].get());
            continue;
        }
        diag.error(e->a[i]->loc, M("todos los elementos del slice deben ser ") + typeName(target) + M(", pero este es ") +
                                     typeName(ts[i]));
        return ERR;
    }
    return Type::sliceOf(target);
}

Type Sema::block(Expr* e, const Type* want) {
    C().scopes.emplace_back();
    Type result = VOID;
    for (size_t i = 0; i < e->stmts.size(); i++) {
        Stmt* s = e->stmts[i].get();
        bool last = i + 1 == e->stmts.size();
        if (last && s->k == SK::Expr) {
            pendingAllow = allowHere;
            Type t = ex(s->e.get(), want);
            if (!t.isVoid()) {
                e->hasValue = true;
                result = valueOf(t);
            }
        } else {
            stmt(s);
            if (s->k == SK::Expr && s->e->k != EK::If && s->e->k != EK::Block && !s->e->ty.isVoid() &&
                !s->e->ty.err())
                diag.warning(s->loc, M("el valor de esta expresión no se usa"),
                             M("guárdalo con let o asígnalo a un dato"));
        }
    }
    C().scopes.pop_back();
    return result;
}

Type Sema::ifE(Expr* e, const Type* want) {
    bool allow = allowHere;
    Type c = ex(e->a[0].get());
    if (!c.err() && c.k != TK::Bool)
        diag.error(e->a[0]->loc, M("la condición del if debe ser bool, pero es ") + typeName(c));
    // En init, una arena cargada en una sola rama no cuenta como cargada después del if.
    std::set<Arena*> before = initLoaded;
    pendingAllow = allow;
    // if c { [] } else { xs }: sin tipo esperado, la rama vacía toma el de la otra.
    bool late = e->a.size() == 3 && pureEmpty(e->a[1].get()) && !pureEmpty(e->a[2].get()) &&
                !(want && want->base().k == TK::Slice);
    Type t1 = late ? ERR : ex(e->a[1].get(), want);
    std::set<Arena*> after1 = initLoaded;
    initLoaded = before;
    if (e->a.size() < 3) {
        for (Arena* a : before)
            if (!after1.count(a)) initLoaded.erase(a);
        return VOID;
    }
    pendingAllow = allow;
    Type v1 = valueOf(t1);
    Type t2 = ex(e->a[2].get(), want ? want : (t1.numeric() || v1.k == TK::Slice ? &v1 : nullptr));
    if (late) {
        Type v2 = valueOf(t2);
        pendingAllow = allow;
        t1 = ex(e->a[1].get(), v2.k == TK::Slice ? &v2 : nullptr);
    }
    std::set<Arena*> both;
    for (Arena* a : initLoaded)
        if (after1.count(a)) both.insert(a);
    initLoaded = both;
    // Una rama que termina con error(...) no produce valor: el if toma el tipo de la otra.
    if (isNever(e->a[1].get()) && !t2.isVoid()) t1 = t2;
    if (isNever(e->a[2].get()) && !t1.isVoid()) t2 = t1;
    if (t1.isVoid() || t2.isVoid()) return VOID;
    if (speculating && t1.err() != t2.err()) return t1.err() ? t2 : t1;
    if (t1.err() || t2.err()) return ERR;
    if (t1 != t2) {
        if (t1.base() == t2.base()) {
            e->hasValue = true;
            return t1.orError();
        }
        diag.error(e->loc, M("las ramas del if producen tipos distintos: ") + typeName(t1) + M(" y ") + typeName(t2));
        return ERR;
    }
    e->hasValue = true;
    return t1;
}

// match: los casos de un enum deben cubrir todas sus variantes (o tener else);
// los de un número, string o bool, tener else (salvo true y false).
Type Sema::matchE(Expr* e, const Type* want) {
    bool allow = allowHere;
    pendingAllow = true;  // un !T se puede separar con ok(v) / error(e)
    Type t = ex(e->a[0].get());
    if (t.err()) return ERR;
    bool errM = e->matchErr = t.fallible;
    bool isEnum = !errM && t.k == TK::Enum;
    if (!errM && !isEnum && !t.isInt() && !t.isStr() && t.k != TK::Bool) {
        diag.error(e->a[0]->loc, M("match funciona con enums, enteros, strings y bool, pero esto es ") + typeName(t));
        return ERR;
    }
    std::set<int> covered;
    std::set<bool> bools;
    bool hasElse = false, have = false, bad = false;
    Type res;
    std::set<Arena*> before = initLoaded, common;
    bool firstArm = true;
    std::vector<size_t> later;  // casos [] o [:] sin tipo esperado: se revisan al final con el de los demás
    for (size_t i = 0; i < e->pats.size(); i++) {
        Pattern& pt = e->pats[i];
        if (hasElse) diag.error(pt.loc, M("este caso nunca se usa: else ya cubre todo"), M("pon else al final"));
        C().scopes.emplace_back();
        if (pt.k == Pattern::Else) {
            hasElse = true;
        } else if (errM) {
            // match sobre un !T: ok(v) recibe el valor; error(e), el mensaje.
            bool isOk = pt.k == Pattern::Variant && pt.qual.empty() && pt.name == "ok";
            bool isErr = pt.k == Pattern::Variant && pt.qual.empty() && pt.name == "error";
            if (!isOk && !isErr) {
                diag.error(pt.loc, M("en un match de ") + typeName(t) + M(" los casos son ok(v) y error(e)"),
                           M("por ejemplo: match f(x) { ok(v) => v, error(e) => 0 }"));
                bad = true;
            } else if (!covered.insert(isOk ? 0 : 1).second) {
                diag.error(pt.loc, M("el caso ") + pt.name + M(" está repetido"));
            } else if (pt.parens && pt.binds.size() != 1) {
                diag.error(pt.loc, pt.name + M(" lleva un solo nombre, pero el caso nombra ") + std::to_string(pt.binds.size()),
                           isOk ? M("por ejemplo: ok(v)") : M("por ejemplo: error(e), donde e es el mensaje"));
                bad = true;
            } else if (!pt.binds.empty() && pt.binds[0] != "_") {
                if (isOk && t.base().isVoid()) {
                    diag.error(pt.loc, M("esto no produce un valor: escribe ok sin paréntesis"));
                    bad = true;
                } else {
                    C().scopes.back()[pt.binds[0]] = isOk ? t.base() : STR;
                }
            }
        } else if (pt.k == Pattern::Variant && pt.qual.empty() && (pt.name == "ok" || pt.name == "error") &&
                   !(isEnum && t.s->variant(pt.name))) {
            diag.error(pt.loc, M("esto no puede fallar (es ") + typeName(t) + M("): no hay caso ") + pt.name,
                       M("ok(v) y error(e) separan el valor y el error de un !T"));
            bad = true;
        } else if (pt.k == Pattern::Variant) {
            // La variante se busca en el enum del valor: con o sin el prefijo del módulo.
            std::string epre;
            if (isEnum && t.s->name.find('.') != std::string::npos) epre = t.s->name.substr(0, t.s->name.find('.') + 1);
            if (!pt.qual.empty() && key("", pt.qual, pt.loc) != epre) {
                if (aliasMod(pt.qual, pt.loc) < 0) noModule(pt.qual, pt.loc);
                else diag.error(pt.loc, "'" + pt.qual + "." + pt.name + M("' no es una variante de ") + typeName(t));
                bad = true;
                continue;
            }
            const StructDecl* v = isEnum ? t.s->variant(epre + pt.name) : nullptr;
            if (!isEnum) {
                diag.error(pt.loc, "'" + pt.name + M("' no es un valor que se pueda comparar"),
                           M("en un match de ") + typeName(t) + M(" los casos son valores como 1 o \"a\", o else"));
                bad = true;
            } else if (!v) {
                std::vector<std::string> c;
                for (auto& x : t.s->variants) c.push_back(x->name);
                std::string sg = suggest(pt.name, c);
                diag.error(pt.loc, t.s->name + M(" no tiene una variante '") + pt.name + "'",
                           sg.empty() ? "" : M("¿quisiste decir '") + sg + "'?");
                bad = true;
            } else {
                pt.variant = v;
                if (!covered.insert(v->tag).second) diag.error(pt.loc, M("el caso ") + v->name + M(" está repetido"));
                if (pt.parens && pt.binds.size() != v->fields.size()) {
                    diag.error(pt.loc, v->name + M(" tiene ") + plural(v->fields.size(), M("campo"), M("campos")) +
                                           M(", pero el caso nombra ") + std::to_string(pt.binds.size()),
                               M("usa _ para ignorar un campo"));
                    bad = true;
                } else {
                    for (size_t k = 0; k < pt.binds.size(); k++)
                        if (pt.binds[k] != "_") C().scopes.back()[pt.binds[k]] = v->fields[k].ty;
                }
            }
        } else {
            if (isEnum) {
                diag.error(pt.loc, M("en un match de ") + typeName(t) + M(" los casos son sus variantes"));
                bad = true;
            } else {
                Type lt = ex(pt.lit.get(), &t);
                if (!lt.err() && lt != t) {
                    diag.error(pt.loc, M("el caso es ") + typeName(lt) + M(", pero el valor es ") + typeName(t));
                    bad = true;
                }
                if (pt.lit->k == EK::Bool && !bools.insert(pt.lit->bval).second)
                    diag.error(pt.loc, M("el caso está repetido"));
            }
        }
        initLoaded = before;
        pendingAllow = allow;
        Type guide = valueOf(res);
        bool guided = have && (res.numeric() || guide.k == TK::Slice);
        if (!want && !guided && pureEmpty(e->a[i + 1].get())) later.push_back(i);
        Type at = later.size() && later.back() == i ? ERR : ex(e->a[i + 1].get(), want ? want : guided ? &guide : nullptr);
        C().scopes.pop_back();
        if (firstArm) common = initLoaded;
        else
            for (auto it = common.begin(); it != common.end();) it = initLoaded.count(*it) ? std::next(it) : common.erase(it);
        firstArm = false;
        if (isNever(e->a[i + 1].get()) || (later.size() && later.back() == i)) continue;
        if (at.err()) {
            if (!speculating) bad = true;
            continue;
        }
        if (!have) {
            res = at;
            have = true;
        } else if (at != res) {
            if (at.base() == res.base()) res = res.orError();
            else if (!res.isVoid() && !at.isVoid()) {
                diag.error(e->a[i + 1]->loc, M("los casos del match producen tipos distintos: ") + typeName(res) + M(" y ") +
                                                  typeName(at));
                bad = true;
            } else {
                res = VOID;
            }
        }
    }
    for (size_t i : later) {
        Type guide = valueOf(res);
        Type at = ex(e->a[i + 1].get(), have && guide.k == TK::Slice ? &guide : nullptr);
        if (at.err()) bad = true;
        else if (!have) {
            res = at;
            have = true;
        } else if (at != res) {
            diag.error(e->a[i + 1]->loc, M("los casos del match producen tipos distintos: ") + typeName(res) + M(" y ") +
                                              typeName(at));
            bad = true;
        }
    }
    initLoaded = firstArm ? before : common;
    if (!hasElse) {
        if (errM) {
            if (covered.size() < 2 && !bad)
                diag.error(e->loc, std::string(M("al match le falta el caso ")) + (covered.count(0) ? "error(e)" : "ok(v)"),
                               M("un match de ") + typeName(t) + M(" necesita ok(v) y error(e), o else"));
        } else if (isEnum && covered.size() < t.s->variants.size()) {
            std::string miss;
            for (auto& v : t.s->variants)
                if (!covered.count(v->tag)) miss += (miss.empty() ? "" : ", ") + v->name;
            diag.error(e->loc, M("al match le faltan casos de ") + t.s->name + ": " + miss, M("agrégalos o usa else => ..."));
        } else if (!isEnum && !(t.k == TK::Bool && bools.size() == 2)) {
            diag.error(e->loc, M("al match le falta el caso else"), M("por ejemplo: else => 0"));
        }
    }
    if (bad) return ERR;
    if (!have || res.isVoid()) return VOID;
    e->hasValue = true;
    return res;
}

// En init, los datos de una arena solo se pueden usar después de cargarla.
void Sema::checkInitLoaded(Slot* s, Loc l) {
    if (initLoaded.count(s->arena) || !reportedEarly.insert(s).second) return;
    diag.error(l, M("init usa '") + s->name + M("' antes de cargar su arena '") + s->arena->name + "'",
               M("pon 'load ") + s->arena->name + M("' antes de esta línea (si la carga está dentro de un if, solo cuenta dentro de ese if)"));
}

// try f(x): si f falla, la función actual devuelve ese error (o el proceso falla).
Type Sema::tryE(Expr* e, const Type* want) {
    Type w = want ? want->base().orError() : ERR;
    pendingAllow = true;
    Type t = ex(e->a[0].get(), want ? &w : nullptr);
    if (t.err()) return ERR;
    if (!t.fallible) {
        diag.error(e->loc, M("esto no puede fallar (es ") + typeName(t) + M("): no necesita try"), M("quita 'try'"));
        return t;
    }
    if (C().k == CtxK::Fn && C().fn->isConst)
        diag.error(e->loc, M("una constante no puede ser un error"), M("usa else para dar un valor alternativo"));
    else if (C().k == CtxK::Fn && !C().fn->ret.fallible && !C().fn->ret.err())
        diag.error(e->loc, M("try propaga el error, pero la función '") + C().fn->name + M("' no devuelve !T"),
                   M("declara el tipo de retorno como !") + typeName(C().fn->ret.isVoid() ? INT : C().fn->ret) +
                       M(", o usa else para dar un valor alternativo"));
    return t.base();
}

// a else b: el valor de a, o b si a es un error.
Type Sema::elseE(Expr* e, const Type* want) {
    Expr* L = e->a[0].get();
    Expr* R = e->a[1].get();
    bool allow = allowHere;
    Type w = want ? want->base().orError() : ERR;
    pendingAllow = true;
    Type lt = ex(L, want ? &w : nullptr);
    if (!lt.err() && !lt.fallible) {
        diag.error(L->loc, M("esto no puede fallar (es ") + typeName(lt) + M("): no necesita else"),
                   M("else da un valor alternativo para funciones que devuelven !T"));
        lt = ERR;
    }
    Type T = lt.err() ? ERR : lt.base();
    pendingAllow = allow;
    Type rt = ex(R, lt.err() ? nullptr : &T);
    if (speculating && lt.err() && !rt.err()) return rt.base();  // acc[k] else 0
    if (lt.err() || rt.err()) return ERR;
    if (rt.fallible && rt.base() == T) return lt;  // a else b, donde b también puede fallar
    if (!isNever(R) && !assignable(rt, T)) {
        diag.error(R->loc, M("el valor alternativo de else debe ser ") + typeName(T) + M(", pero es ") + typeName(rt));
        return ERR;
    }
    return T;
}

// error("mensaje"): en una función que devuelve !T, la termina con ese error;
// en un proceso, hace fallar la activación (sus escrituras no se publican).
Type Sema::errorE(Expr* e, const Type* want) {
    if (e->a.size() != 1) {
        diag.error(e->loc, M("error recibe un mensaje"), M("por ejemplo: error(\"faltan {n} unidades\")"));
        return ERR;
    }
    Type m = ex(e->a[0].get());
    if (!m.err() && !m.isStr()) {
        diag.error(e->a[0]->loc, M("el mensaje de error debe ser string, pero es ") + typeName(m),
                   M("por ejemplo: error(\"valor inválido: {x}\")"));
        return ERR;
    }
    switch (C().k) {
        case CtxK::Fn:
            if (C().fn->isConst) {
                diag.error(e->loc, M("una constante no puede ser un error"));
                return ERR;
            }
            if (!C().fn->ret.fallible && !C().fn->ret.err()) {
                diag.error(e->loc, M("la función '") + C().fn->name + M("' no devuelve !T, así que no puede producir un error"),
                           C().fn->retAnn.present ? M("declara el tipo de retorno como !") + typeName(C().fn->ret)
                                                  : M("anota el tipo de retorno, por ejemplo: !float"));
                return ERR;
            }
            break;
        case CtxK::DataInit:
            diag.error(e->loc, M("el valor inicial de un dato no puede ser un error"));
            return ERR;
        default: break;
    }
    return want && !want->isVoid() ? *want : VOID;
}

Type Sema::fnRet(FnDecl* f, Loc l) {
    if (f->retAnn.present || f->state == 2 || f->isExtern) return f->ret;
    if (f->state == 1) {
        const std::string& n = f->genericOf ? f->genericOf->name : f->name;
        std::string tps;
        if (f->genericOf)
            for (size_t k = 0; k < f->genericOf->typeParams.size(); k++) tps += (k ? ", " : "") + f->genericOf->typeParams[k];
        diag.error(l, M("no puedo deducir el tipo de retorno de '") + n + M("' porque es recursiva"),
                   M("anota el tipo, por ejemplo: fn ") + n + (tps.empty() ? "" : "[" + tps + "]") + "(...) int = ...");
        return ERR;
    }
    checkFn(f);
    return f->ret;
}

void Sema::checkExternUse(FnDecl* f, Loc l) {
    if (f->isExtern && !inUnsafe())
        diag.error(l, "'" + f->name + M("' es una función extern (escrita en C): llamarla requiere unsafe"),
                   M("envuelve la llamada: unsafe { ") + f->name + "(...) }");
}

Type Sema::construct(Expr* e, const StructDecl* st, const std::vector<Type>* pre) {
    e->st = st;
    bool named = false, positional = false;
    for (size_t i = 0; i < e->a.size(); i++) {
        if (i < e->argNames.size() && !e->argNames[i].empty()) named = true;
        else positional = true;
    }
    if (named && positional) {
        diag.error(e->loc, M("al crear un ") + st->name + M(" usa todos los campos con nombre o ninguno"),
                   M("por ejemplo: ") + st->name + "(x: 1.0, y: 2.0)");
        return ERR;
    }
    if (st->fields.empty() && !e->a.empty()) {
        diag.error(e->loc, st->name + M(" no lleva datos"), M("escribe solo ") + st->name);
        return ERR;
    }
    if (positional && e->a.size() != st->fields.size()) {
        std::string names;
        for (auto& f : st->fields) names += (names.empty() ? "" : ", ") + f.name;
        diag.error(e->loc, st->name + M(" tiene ") + plural(st->fields.size(), M("campo"), M("campos")) + " (" + names +
                               M("), pero le pasaste ") + std::to_string(e->a.size()),
                   M("con nombres puedes omitir campos (valen cero): ") + st->name + "(" + st->fields[0].name + ": ...)");
        return ERR;
    }
    std::set<int> seen;
    bool bad = false;
    for (size_t i = 0; i < e->a.size(); i++) {
        int idx = (int)i;
        if (named) {
            idx = st->index(e->argNames[i]);
            if (idx < 0) {
                std::vector<std::string> c;
                for (auto& f : st->fields) c.push_back(f.name);
                std::string s = suggest(e->argNames[i], c);
                diag.error(e->a[i]->loc, st->name + M(" no tiene un campo '") + e->argNames[i] + "'",
                           s.empty() ? "" : M("¿quisiste decir '") + s + "'?");
                bad = true;
                continue;
            }
            if (!seen.insert(idx).second) {
                diag.error(e->a[i]->loc, M("el campo '") + e->argNames[i] + M("' está repetido"));
                bad = true;
            }
        }
        e->fieldOf.push_back(idx);
        const Type& ft = st->fields[idx].ty;
        Type t = pre && i < pre->size() && !(*pre)[i].isVoid() ? (*pre)[i] : ex(e->a[i].get(), &ft);
        if (!assignable(t, ft) && st->isTuple) {
            diag.error(e->a[i]->loc, M("el elemento ") + st->fields[idx].name + M(" de ") + st->name + M(" es ") + typeName(ft) +
                                         M(", pero recibió ") + typeName(t));
            bad = true;
        } else if (!assignable(t, ft)) {
            diag.error(e->a[i]->loc, M("el campo '") + st->fields[idx].name + M("' de ") + st->name + M(" es ") + typeName(ft) +
                                         M(", pero recibió ") + typeName(t));
            bad = true;
        }
    }
    if (bad) return ERR;
    return st->parent ? Type::enumOf(st->parent) : Type::structOf(st);
}

Type Sema::call(Expr* e, const Type* want) {
    std::string k;
    if (!e->qual.empty()) {  // modulo.funcion(...)
        if (!isModule(e->qual, e->loc)) {
            if (local(e->qual))
                diag.error(e->loc, M("no hay métodos: '") + e->qual + M("' es una variable"),
                           M("pásala como argumento: ") + e->s + "(" + e->qual + ", ...)");
            else noModule(e->qual, e->loc);
            for (auto& a : e->a)
                if (a->k != EK::Lambda) ex(a.get());
            return ERR;
        }
        k = key(e->s, e->qual, e->loc);
    } else {
        k = typeKey(e->s, "", e->loc);
    }
    auto sit = structs.find(k);
    if (sit != structs.end() && sit->second->isEnum) {
        std::string names;
        for (auto& v : sit->second->variants) names += (names.empty() ? "" : ", ") + v->name;
        diag.error(e->loc, "'" + e->s + M("' es un enum: crea una de sus variantes (") + names + ")");
        return ERR;
    }
    std::string callShown = e->qual.empty() ? e->s : e->qual + "." + e->s;
    if (sit != structs.end() || variants.count(k)) {
        const StructDecl* st = sit != structs.end() ? sit->second : variants[k];
        if (privateUse(st, callShown, e->loc)) return ERR;
        std::vector<Type> pre(e->a.size());
        const StructDecl* g = st->parent ? st->parent : st;
        if (g->isGeneric() && !(st = genericCtor(e, st, want, pre))) return ERR;
        return construct(e, st, &pre);
    }
    for (auto& n : e->argNames)
        if (!n.empty()) {
            diag.error(e->loc, M("solo la creación de structs acepta argumentos con nombre"),
                       M("escribe los argumentos de '") + e->s + M("' sin nombre"));
            return ERR;
        }
    Param* fp = e->qual.empty() ? fnParam(e->s) : nullptr;
    if (fp) {  // llamada a un parámetro función
        e->callParam = true;
        if (e->a.size() != fp->sigParams.size()) {
            diag.error(e->loc, "'" + e->s + M("' es ") + sigName(*fp) + M(": recibe ") +
                                   plural(fp->sigParams.size(), M("argumento"), M("argumentos")) + M(", pero le pasaste ") +
                                   std::to_string(e->a.size()));
            return ERR;
        }
        bool bad = false;
        for (size_t i = 0; i < e->a.size(); i++) {
            Type t = ex(e->a[i].get(), &fp->sigParams[i]);
            if (!assignable(t, fp->sigParams[i])) {
                diag.error(e->a[i]->loc, "'" + e->s + M("' espera ") + typeName(fp->sigParams[i]) + M(" en el argumento ") +
                                             std::to_string(i + 1) + M(", pero recibió ") + typeName(t));
                bad = true;
            }
        }
        return bad ? ERR : fp->sigRet;
    }
    if (e->qual.empty() && e->s == "error") return errorE(e, want);
    if (e->qual.empty() && BUILTINS.count(e->s)) {
        // Un extern fn propio con el nombre de un builtin (extern fn exp de libm, de
        // antes de que exp fuera builtin) tiene prioridad.
        auto x = fns.find(k);
        if (x == fns.end() || !x->second->isExtern) return builtin(e, want);
    }
    auto it = fns.find(k);
    if (it == fns.end()) {
        // Sugerencias con los nombres como se escriben desde este archivo.
        std::vector<std::string> c;
        std::string mine = own("", e->loc);
        auto add = [&](const std::string& n, bool hid) {
            if (hid) return;
            if (!e->qual.empty()) {
                std::string pre = key("", e->qual, e->loc);
                if (n.compare(0, pre.size(), pre) == 0) c.push_back(e->qual + "." + n.substr(pre.size()));
                return;
            }
            if (n.compare(0, mine.size(), mine) == 0 && n.find('.', mine.size()) == std::string::npos) c.push_back(n.substr(mine.size()));
            for (auto& im : P.mods.empty() ? std::map<std::string, int>{} : P.mods[modOf(e->loc)].imports) {
                const std::string& pre = P.mods[im.second].prefix;
                if (n.compare(0, pre.size(), pre) == 0 && n.size() > pre.size()) c.push_back(im.first + "." + n.substr(pre.size()));
            }
        };
        if (e->qual.empty()) c.assign(BUILTINS.begin(), BUILTINS.end());
        for (auto& kv : fns) add(kv.first, hidden(kv.second, e->loc));
        for (auto& kv : structs) add(kv.first, hidden(kv.second, e->loc));
        std::string shown = e->qual.empty() ? e->s : e->qual + "." + e->s;
        std::string s = suggest(e->qual.empty() ? e->s : shown, c);
        if (s.empty() && e->qual.empty()) s = suggest(e->s, c);
        if (e->qual.empty()) {  // ¿está en un módulo que este archivo usa?
            for (auto& x : c)
                if (x.size() > e->s.size() && x.compare(x.size() - e->s.size() - 1, std::string::npos, "." + e->s) == 0) s = x;
        }
        if (!e->qual.empty())
            diag.error(e->loc, M("el módulo '") + e->qual + M("' no tiene la función '") + e->s + "'",
                       s.empty() ? "" : M("¿quisiste decir '") + s + "'?");
        else
            diag.error(e->loc, M("no existe la función '") + e->s + "'", s.empty() ? "" : M("¿quisiste decir '") + s + "'?");
        return ERR;
    }
    FnDecl* f = it->second;
    if (privateUse(f, callShown, e->loc)) {
        for (auto& a : e->a)
            if (a->k != EK::Lambda) ex(a.get());
        return ERR;
    }
    std::vector<Type> pre(e->a.size());
    std::vector<bool> checked(e->a.size(), false);
    if (f->isGeneric()) {
        f = instantiate(f, e, pre, checked);
        if (!f) {
            for (size_t i = 0; i < e->a.size(); i++)  // revisa los demás argumentos, por sus errores
                if (!checked[i] && e->a[i]->k != EK::Lambda) ex(e->a[i].get());
            return ERR;
        }
    }
    if (f->isConst) {
        diag.error(e->loc, "'" + f->name + M("' es una constante: escribe ") + f->name + M(", sin paréntesis"));
        return ERR;
    }
    e->fn = f;
    checkExternUse(f, e->loc);
    if (f->isInline && f->state == 1) {
        // Solo la recursión de cola que reenvía las mismas funciones: la expansión se
        // vuelve un bucle. Si no es de cola, lo dice checkFn al terminar el cuerpo.
        if (ctxs.empty() || C().k != CtxK::Fn || C().fn != f) {
            diag.error(e->loc, "'" + f->name + M("' recibe funciones, así que no puede llamarse a sí misma"),
                       M("las fn que reciben funciones se expanden en cada llamada"));
            return ERR;
        }
        for (size_t i = 0; i < e->a.size() && i < f->params.size(); i++) {
            if (!f->params[i].isFn) continue;
            Expr* a = e->a[i].get();
            if (a->k != EK::Name || !a->qual.empty() || a->s != f->params[i].name || !fnParam(a->s)) {
                diag.error(a->loc, "'" + f->name + M("' solo puede llamarse a sí misma con las mismas funciones que recibió"),
                           M("pasa '") + f->params[i].name + M("' tal cual, en la misma posición"));
                return ERR;
            }
        }
        f->selfCalls.push_back(e);
    }
    Type ret = fnRet(f, e->loc);
    if (e->a.size() != f->params.size()) {
        diag.error(e->loc, "'" + f->name + M("' recibe ") + plural(f->params.size(), M("argumento"), M("argumentos")) +
                               M(", pero le pasaste ") + std::to_string(e->a.size()));
        return ERR;
    }
    bool bad = false;
    for (size_t i = 0; i < e->a.size(); i++) {
        if (f->params[i].isFn) {
            const Param& fp = f->params[i];
            Type r = fnArg(e->a[i].get(), fp.sigParams, "'" + f->name + "'", &fp.sigRet);
            if (r.err()) bad = true;
            else if (!assignable(r, fp.sigRet)) {
                diag.error(e->a[i]->loc, "'" + fp.name + M("' de '") + f->name + M("' es ") + sigName(fp) +
                                             M(", pero la función que recibió devuelve ") + typeName(r));
                bad = true;
            }
            continue;
        }
        Type t = checked[i] ? pre[i] : ex(e->a[i].get(), &f->params[i].ty);
        if (t.err()) {
            bad = true;
            continue;
        }
        if (!assignable(t, f->params[i].ty)) {
            diag.error(e->a[i]->loc, M("el parámetro '") + f->params[i].name + M("' de '") + f->name + M("' es ") +
                                         typeName(f->params[i].ty) + M(", pero recibió ") + typeName(t));
            bad = true;
        }
    }
    return bad ? ERR : ret;
}

Type Sema::asStream(Expr* arg, const std::string& who) {
    Type t = ex(arg);
    if (t.err()) return ERR;
    if (t.k == TK::Slice) return Type::streamOf(t.elem(0));
    if (t.k == TK::Stream) return t;
    diag.error(arg->loc, "'" + who + M("' necesita un slice o un flujo, pero recibió ") + typeName(t));
    return ERR;
}

static std::vector<Type> elems(const Type& s) {
    std::vector<Type> v{s.elem(0)};
    if (s.width == 2) v.push_back(s.elem(1));
    return v;
}

// Parámetro función de la fn que se está revisando (o nullptr).
Param* Sema::fnParam(const std::string& n) {
    if (ctxs.empty() || C().k != CtxK::Fn || local(n)) return nullptr;
    for (auto& p : C().fn->params)
        if (p.isFn && p.name == n) return &p;
    return nullptr;
}

Type Sema::fnArg(Expr* f, const std::vector<Type>& params, const std::string& who, const Type* want) {
    if (f->k == EK::Name && f->qual.empty()) {
        if (Param* fp = fnParam(f->s)) {
            if (fp->sigParams != params) {
                std::string ps;
                for (size_t i = 0; i < params.size(); i++) ps += (i ? ", " : "") + typeName(params[i]);
                diag.error(f->loc, "'" + f->s + M("' es ") + sigName(*fp) + M(", pero ") + who + M(" le pasa (") + ps + ")");
                return ERR;
            }
            return fp->sigRet;
        }
    }
    if (f->k == EK::Lambda) {
        if (f->params.size() != params.size()) {
            diag.error(f->loc, M("la función anónima recibe ") + plural(f->params.size(), M("parámetro"), M("parámetros")) +
                                   M(", pero ") + who + M(" le pasa ") + std::to_string(params.size()),
                       params.size() == 2 && who != "fold" ? M("zip produce pares: escribe (a, b) => ...") : "");
            return ERR;
        }
        C().scopes.emplace_back();
        for (size_t i = 0; i < params.size(); i++) C().scopes.back()[f->params[i]] = params[i];
        Type t = valueOf(ex(f->a[0].get(), want));
        C().scopes.pop_back();
        f->ty = t;
        return t;
    }
    if (f->k == EK::Name && ((f->qual.empty() && !local(f->s)) || isModule(f->qual, f->loc))) {
        auto it = fns.find(key(f->s, f->qual, f->loc));
        if (it != fns.end()) {
            FnDecl* fd = it->second;
            if (privateUse(fd, (f->qual.empty() ? "" : f->qual + ".") + f->s, f->loc)) return ERR;
            if (fd->isGeneric()) {
                diag.error(f->loc, "'" + fd->name + M("' es genérica, así que no se puede pasar por nombre"),
                           M("usa una función anónima: x => ") + fd->name + "(x)");
                return ERR;
            }
            if (fd->isConst) {
                diag.error(f->loc, "'" + fd->name + M("' es una constante, no una función"),
                           M("usa una función anónima: x => ..."));
                return ERR;
            }
            f->fn = fd;
            checkExternUse(fd, f->loc);
            if (fd->isInline) {
                diag.error(f->loc, "'" + fd->name + M("' recibe funciones, así que no se puede pasar por nombre"),
                           M("usa una función anónima: x => ") + fd->name + "(...)");
                return ERR;
            }
            Type r = fnRet(fd, f->loc);
            if (r.fallible) {
                diag.error(f->loc, "'" + fd->name + M("' puede devolver un error, así que ") + who + M(" no puede usarla directamente"),
                           M("usa una función anónima que maneje el error: x => ") + fd->name + "(x) else ...");
                return ERR;
            }
            if (fd->params.size() != params.size()) {
                diag.error(f->loc, "'" + fd->name + M("' recibe ") +
                                       plural(fd->params.size(), M("parámetro"), M("parámetros")) + M(", pero ") + who +
                                       M(" le pasa ") + std::to_string(params.size()));
                return ERR;
            }
            for (size_t i = 0; i < params.size(); i++) {
                if (fd->params[i].ty != params[i] && !fd->params[i].ty.err()) {
                    diag.error(f->loc, "'" + fd->name + M("' espera ") + typeName(fd->params[i].ty) + M(", pero ") + who +
                                           M(" le pasa ") + typeName(params[i]));
                    return ERR;
                }
            }
            return r;
        }
        if ((f->qual.empty() && BUILTINS.count(f->s)) || structs.count(key(f->s, f->qual, f->loc))) {
            diag.error(f->loc, "'" + f->s + M("' todavía no se puede pasar por nombre"),
                       M("usa una función anónima: x => ") + f->s + "(x)");
            return ERR;
        }
    }
    diag.error(f->loc, who + M(" necesita una función"), M("por ejemplo: map(x => x * 2) o map(doble)"));
    return ERR;
}

Type Sema::builtin(Expr* e, const Type* want) {
    auto& A = e->a;
    const std::string& n = e->s;
    Loc l = e->loc;
    auto arity = [&](size_t lo, size_t hi) {
        if (A.size() >= lo && A.size() <= hi) return true;
        std::string need = lo == hi ? plural(lo, M("argumento"), M("argumentos"))
                                    : M("entre ") + std::to_string(lo) + M(" y ") + std::to_string(hi) + M(" argumentos");
        std::string hint;
        if (n == "map" || n == "filter" || n == "sum" || n == "count" || n == "fold")
            hint = M("con |> el valor de la izquierda es el primer argumento: xs |> ") + n + "(...)";
        diag.error(l, "'" + n + M("' recibe ") + need + M(", pero le pasaste ") + std::to_string(A.size()), hint);
        return false;
    };

    if (n == "print") {
        effects(l, "print");
        for (auto& a : A) {
            Type t = ex(a.get());
            if (t.k == TK::Stream && t.width == 2)
                diag.error(a->loc, M("no se puede imprimir un zip directamente"), M("transfórmalo antes con map"));
            else if (t.isVoid())
                diag.error(a->loc, M("no se puede imprimir algo que no produce un valor"));
        }
        return VOID;
    }
    if (n == "ptr" || n == "as_slice" || n == "is_null") {
        if (!inUnsafe()) diag.error(l, "'" + n + M("' solo se puede usar dentro de unsafe"));
        if (!arity(n == "as_slice" ? 2 : 1, n == "as_slice" ? 2 : 1)) return ERR;
        Type t = ex(A[0].get());
        if (t.err()) return ERR;
        if (n == "ptr") {
            if (t.k != TK::Slice) {
                diag.error(A[0]->loc, M("'ptr' necesita un slice, pero recibió ") + typeName(t));
                return ERR;
            }
            return Type::ptrTo(t.elem(0));
        }
        if (t.k != TK::RawPtr) {
            diag.error(A[0]->loc, "'" + n + M("' necesita un puntero, pero recibió ") + typeName(t));
            return ERR;
        }
        if (n == "is_null") return BOOL;
        Type c = ex(A[1].get());
        if (!c.err() && c.k != TK::Int) diag.error(A[1]->loc, M("la cantidad debe ser int, pero es ") + typeName(c));
        return Type::sliceOf(t.elem(0));
    }
    // Archivos, sonido y red: efectos (solo en procesos e init) con argumentos de tipo fijo.
    struct IoSig {
        std::vector<Type> args;
        Type ret;
        const char* sysRet = nullptr;  // devuelve !struct del sistema: exec, file_info, http_*
        int dict = -1;                 // el argumento que es un [string: string] (cabeceras)
    };
    static const Type U8S = Type::sliceOf(Type::of(TK::U8)), F32S = Type::sliceOf(Type::of(TK::F32)),
                      STRS = Type::sliceOf(STR);
    static const std::map<std::string, IoSig> IO_BUILTINS = {
        {"read_file", {{STR}, STR.orError()}},
        {"read_bytes", {{STR}, U8S.orError()}},
        {"write_file", {{STR, STR}, VOID}},
        {"write_bytes", {{STR, U8S}, VOID}},
        {"append_file", {{STR, STR}, VOID}},
        {"file_exists", {{STR}, BOOL}},
        {"list_dir", {{STR}, STRS.orError()}},
        {"make_dir", {{STR}, VOID}},
        {"play_sound", {{F32S}, VOID}},
        {"stop_sounds", {{}, VOID}},
        {"rumble", {{INT, FLOAT, FLOAT, FLOAT}, VOID}},
        {"load_sound", {{STR}, F32S.orError()}},
        {"listen_public", {{INT}, VOID}},
        {"connect", {{STR, INT}, INT.orError()}},
        {"connect_tls", {{STR, INT}, INT.orError()}},
        {"disconnect", {{INT}, VOID}},
        {"exec", {{STR, STRS}, VOID, "ExecOutput"}},
        {"remove_file", {{STR}, VOID}},
        {"rename", {{STR, STR}, VOID}},
        {"file_info", {{STR}, VOID, "FileInfo"}},
        {"http_listen", {{INT}, VOID}},
        {"http_listen_public", {{INT}, VOID}},
        {"respond", {{INT, INT, VOID, STR}, VOID, nullptr, 2}},
        {"http_get", {{STR}, VOID, "HttpResponse"}},
        {"http_post", {{STR, STR, STR}, VOID, "HttpResponse"}},
        {"http_request", {{STR, STR, VOID, STR}, VOID, "HttpResponse", 2}},
        {"listen_binary", {{INT}, VOID}},
        {"listen_binary_public", {{INT}, VOID}},
        {"connect_binary", {{STR, INT}, INT.orError()}},
        {"send_bytes", {{INT, U8S}, VOID}},
        {"broadcast_bytes", {{U8S}, VOID}},
        {"listen_stream", {{INT}, VOID}},
        {"listen_stream_public", {{INT}, VOID}},
        {"connect_stream", {{STR, INT}, INT.orError()}},
    };
    if (auto io = IO_BUILTINS.find(n); io != IO_BUILTINS.end()) {
        effects(l, n);
        IoSig sig = io->second;
        if (sig.dict >= 0) sig.args[sig.dict] = mapOf(STR, STR);
        if (!arity(sig.args.size(), sig.args.size())) return ERR;
        bool bad = false;
        for (size_t i = 0; i < sig.args.size(); i++) {
            Type t = valueOf(ex(A[i].get(), &sig.args[i]));
            if (t.err()) {
                bad = true;
            } else if (t != sig.args[i]) {
                diag.error(A[i]->loc, "'" + n + M("' espera ") + typeName(sig.args[i]) + M(" en el argumento ") +
                                          std::to_string(i + 1) + M(", pero recibió ") + typeName(t),
                           sig.args[i] == F32S ? M("las muestras son f32: xs |> map(x => f32(x))") : "");
                bad = true;
            }
        }
        if (bad) return ERR;
        return sig.sysRet ? Type::structOf(structs[sig.sysRet]).orError() : sig.ret;
    }
    // Funciones puras con argumentos de tipo fijo (las implementa el runtime).
    static const std::map<std::string, IoSig> PURE_BUILTINS = {
        {"bytes", {{STR}, U8S}},
        {"from_bytes", {{U8S}, STR.orError()}},
        {"code", {{STR}, INT}},
        {"char", {{INT}, STR}},
        {"chars", {{STR}, STRS}},
        {"lines", {{STR}, STRS}},
        {"parse_int", {{STR, INT}, INT.orError()}},
        {"fixed", {{FLOAT, INT}, STR}},
    };
    if (auto pb = PURE_BUILTINS.find(n); pb != PURE_BUILTINS.end()) {
        const IoSig& sig = pb->second;
        if (!arity(sig.args.size(), sig.args.size())) return ERR;
        bool bad = false;
        for (size_t i = 0; i < sig.args.size(); i++) {
            Type t = valueOf(ex(A[i].get(), &sig.args[i]));
            if (t.err()) {
                bad = true;
            } else if (t != sig.args[i]) {
                diag.error(A[i]->loc, "'" + n + M("' espera ") + typeName(sig.args[i]) + M(" en el argumento ") +
                                          std::to_string(i + 1) + M(", pero recibió ") + typeName(t));
                bad = true;
            }
        }
        return bad ? ERR : sig.ret;
    }
    if (n == "listen" || n == "send" || n == "broadcast") {
        effects(l, n);
        std::vector<TK> want = n == "listen" ? std::vector<TK>{TK::Int}
                               : n == "send" ? std::vector<TK>{TK::Int, TK::Str}
                                               : std::vector<TK>{TK::Str};
        if (!arity(want.size(), want.size())) return ERR;
        for (size_t i = 0; i < want.size(); i++) {
            Type t = ex(A[i].get());
            if (!t.err() && t.k != want[i])
                diag.error(A[i]->loc, "'" + n + M("' espera ") + typeName(Type::of(want[i])) + M(" en el argumento ") +
                                          std::to_string(i + 1) + M(", pero recibió ") + typeName(t));
        }
        return VOID;
    }
    if (n == "exit") {
        effects(l, "exit");
        if (!arity(0, 1)) return ERR;
        if (A.size() == 1) {
            Type t = ex(A[0].get());
            if (!t.err() && t.k != TK::Int) diag.error(A[0]->loc, M("el código de salida debe ser int"));
        }
        return VOID;
    }
    if (n == "len") {
        if (!arity(1, 1)) return ERR;
        Type t = valueOf(ex(A[0].get()));
        if (t.err()) return ERR;
        if (t.k != TK::Slice && !t.isStr()) {
            diag.error(A[0]->loc, M("len necesita un slice o un string, pero recibió ") + typeName(t));
            return ERR;
        }
        return INT;
    }
    if (n == "str") {
        if (!arity(1, 1)) return ERR;
        Type t = valueOf(ex(A[0].get()));
        if (t.err()) return ERR;
        if (t.isVoid() || t.k == TK::Stream) {
            diag.error(A[0]->loc, M("str no puede convertir ") + typeName(t) + M(" en texto"));
            return ERR;
        }
        return STR;
    }
    // Diccionarios: contains(m, k), remove(m, k), keys(m), values(m). contains
    // también es de texto: contains(s, t).
    if (n == "contains" || n == "remove" || n == "keys" || n == "values") {
        bool two = n == "contains" || n == "remove";
        if (!arity(two ? 2 : 1, two ? 2 : 1)) return ERR;
        Type m = valueOf(ex(A[0].get()));
        if (m.err()) return ERR;
        if (n == "contains" && !isMap(m)) {
            Type t = ex(A[1].get());
            if (t.err()) return ERR;
            if (!m.isStr() || !t.isStr()) {
                diag.error(l, M("'contains' necesita dos strings, o un diccionario y una clave, pero recibió ") + typeName(m) +
                                  M(" y ") + typeName(t));
                return ERR;
            }
            return BOOL;
        }
        if (!isMap(m)) {
            diag.error(A[0]->loc, "'" + n + M("' necesita un diccionario, pero recibió ") + typeName(m));
            return ERR;
        }
        const Type& kt = m.s->fields[0].ty;
        const Type& vt = m.s->fields[1].ty;
        if (two) {
            Type k = ex(A[1].get(), &kt);
            if (k.err()) return ERR;
            if (!assignable(k, kt)) {
                diag.error(A[1]->loc, M("las claves de este diccionario son ") + typeName(kt) + M(", pero esto es ") + typeName(k));
                return ERR;
            }
            return n == "contains" ? BOOL : m;
        }
        if (n == "keys") return Type::sliceOf(kt);
        if (!vt.element()) {
            diag.error(l, M("values no puede armar un slice de ") + typeName(vt), M("recorre el diccionario: m |> map(e => ...)"));
            return ERR;
        }
        return Type::sliceOf(vt);
    }
    // Funciones de texto: (nombre, cantidad de argumentos string, tipo de retorno)
    static const std::map<std::string, std::pair<int, TK>> TEXT = {
        {"contains", {2, TK::Bool}}, {"starts_with", {2, TK::Bool}}, {"ends_with", {2, TK::Bool}},
        {"trim", {1, TK::Str}},      {"upper", {1, TK::Str}},        {"lower", {1, TK::Str}},
        {"replace", {3, TK::Str}},   {"split", {2, TK::Slice}},      {"find", {2, TK::Int}},
        {"program_path", {1, TK::Str}}};
    auto tf = TEXT.find(n);
    if (tf != TEXT.end()) {
        size_t k = (size_t)tf->second.first;
        if (!arity(k, k)) return ERR;
        bool bad = false;
        for (auto& a : A) {
            Type t = ex(a.get());
            if (!t.err() && !t.isStr()) {
                diag.error(a->loc, "'" + n + M("' necesita strings, pero recibió ") + typeName(t),
                           t.err() ? "" : M("convierte con str(x)"));
                bad = true;
            }
            if (t.err()) bad = true;
        }
        if (bad) return ERR;
        if (tf->second.second == TK::Slice) return Type::sliceOf(STR);
        return Type::of(tf->second.second);
    }
    if (n == "join") {
        if (!arity(2, 2)) return ERR;
        Type xs = valueOf(ex(A[0].get()));
        Type sep = ex(A[1].get());
        if (xs.err() || sep.err()) return ERR;
        if (xs != Type::sliceOf(STR)) {
            diag.error(A[0]->loc, M("join necesita un []string, pero recibió ") + typeName(xs),
                       M("convierte cada elemento: xs |> map(x => str(x)) |> join(\", \")"));
            return ERR;
        }
        if (!sep.isStr()) {
            diag.error(A[1]->loc, M("el separador de join debe ser string, pero es ") + typeName(sep));
            return ERR;
        }
        return STR;
    }
    if (n == "atan2" || n == "pow" || n == "hypot") {
        if (!arity(2, 2)) return ERR;
        for (auto& a : A) {
            Type t = ex(a.get());
            if (!t.err() && !t.numeric()) diag.error(a->loc, "'" + n + M("' necesita números, pero recibió ") + typeName(t));
        }
        return FLOAT;
    }
    if (n == "window") {
        effects(l, "window");
        if (!arity(3, 3)) return ERR;
        Type t = ex(A[0].get());
        if (!t.err() && !t.isStr()) diag.error(A[0]->loc, M("el título de la ventana debe ser string, pero es ") + typeName(t));
        for (int i = 1; i < 3; i++) {
            Type d = ex(A[i].get());
            if (!d.err() && d.k != TK::Int)
                diag.error(A[i]->loc, std::string(i == 1 ? M("el ancho") : M("el alto")) + M(" de la ventana debe ser int, pero es ") +
                                          typeName(d));
        }
        return VOID;
    }
    if (n == "capture_mouse") {
        effects(l, "capture_mouse");
        if (!arity(1, 1)) return ERR;
        Type t = ex(A[0].get());
        if (!t.err() && t.k != TK::Bool) diag.error(A[0]->loc, M("'capture_mouse' espera true o false, pero recibió ") + typeName(t));
        return VOID;
    }
    if (n == "int" || n == "float" || n == "abs" || n == "sqrt" || n == "i32" || n == "u8" || n == "f32" || n == "sin" ||
        n == "cos" || n == "tan" || n == "floor" || mathFn(n)) {
        if (!arity(1, 1)) return ERR;
        Type t = ex(A[0].get());
        if (t.err()) return ERR;
        // int("42") y float("1.5") leen un número de un texto: pueden fallar.
        if (t.isStr() && (n == "int" || n == "float")) return Type::of(n == "int" ? TK::Int : TK::Float).orError();
        if (!t.numeric()) {
            diag.error(A[0]->loc, "'" + n + M("' necesita un número, pero recibió ") + typeName(t));
            return ERR;
        }
        if (n == "int") return INT;
        if (n == "i32") return Type::of(TK::I32);
        if (n == "u8") return Type::of(TK::U8);
        if (n == "f32") return Type::of(TK::F32);
        if (n == "abs") return t;
        if ((n == "sqrt" || n == "sin" || n == "cos" || n == "tan" || n == "floor" || mathFn(n)) && t.k == TK::F32) return t;
        return FLOAT;
    }
    if (n == "min" || n == "max") {
        if (!arity(1, 2)) return ERR;
        if (A.size() == 1) {
            Type s = asStream(A[0].get(), n);
            if (s.err()) return ERR;
            if (s.width != 1 || !s.elem(0).numeric()) {
                diag.error(A[0]->loc, "'" + n + M("' necesita números, pero recibió ") + typeName(s));
                return ERR;
            }
            return s.elem(0);
        }
        Type a = ex(A[0].get());
        Type b = ex(A[1].get(), a.numeric() ? &a : nullptr);
        if (a.numeric() && b.numeric() && a != b && retypeLiteral(A[0].get(), b)) a = b;
        if (a.err() || b.err()) return ERR;
        if (!a.numeric() || a != b) {
            diag.error(l, "'" + n + M("' necesita dos números del mismo tipo, pero recibió ") + typeName(a) + M(" y ") +
                              typeName(b));
            return ERR;
        }
        return a;
    }
    // Bits de enteros: band, bor, bxor, bnot y los desplazamientos shl, shr (aritmético)
    // y ushr (lógico). Sin operadores & | ^: son funciones, como min y max.
    if (n == "band" || n == "bor" || n == "bxor" || n == "bnot" || n == "shl" || n == "shr" || n == "ushr") {
        bool one = n == "bnot";
        if (!arity(one ? 1 : 2, one ? 1 : 2)) return ERR;
        Type a = ex(A[0].get());
        if (a.err()) return ERR;
        if (!a.isInt()) {
            diag.error(A[0]->loc, "'" + n + M("' necesita enteros, pero recibió ") + typeName(a));
            return ERR;
        }
        if (one) return a;
        bool shift = n == "shl" || n == "shr" || n == "ushr";
        Type b = ex(A[1].get(), &a);
        if (b.isInt() && a != b && !shift && retypeLiteral(A[0].get(), b)) a = b;
        if (b.err()) return ERR;
        if (!b.isInt() || (!shift && a != b)) {
            diag.error(l, "'" + n + M("' necesita dos enteros del mismo tipo, pero recibió ") + typeName(a) + M(" y ") +
                              typeName(b));
            return ERR;
        }
        return a;
    }
    if (n == "range") {
        if (!arity(1, 2)) return ERR;
        for (auto& a : A) {
            Type t = ex(a.get());
            if (!t.err() && t.k != TK::Int) diag.error(a->loc, M("range necesita int, pero recibió ") + typeName(t));
        }
        return Type::streamOf(INT);
    }
    if (n == "zip") {
        if (!arity(2, 2)) return ERR;
        Type a = valueOf(ex(A[0].get()));
        Type b = valueOf(ex(A[1].get()));
        if (a.err() || b.err()) return ERR;
        if (a.k != TK::Slice || b.k != TK::Slice) {
            diag.error(l, M("zip necesita dos slices, pero recibió ") + typeName(a) + M(" y ") + typeName(b));
            return ERR;
        }
        return Type::streamOf2(a.elem(0), b.elem(0));
    }
    // assert(condición) y assert(condición, "mensaje"): solo en un bloque test.
    if (n == "assert") {
        if (!inTest) diag.error(l, M("assert solo se usa dentro de un bloque test"), M("test \"nombre\" { assert(...) }"));
        if (!arity(1, 2)) return ERR;
        Type c = ex(A[0].get());
        if (!c.err() && c.k != TK::Bool) diag.error(A[0]->loc, M("assert necesita una condición bool, pero recibió ") + typeName(c));
        if (A.size() == 2) {
            Type m = ex(A[1].get());
            if (!m.err() && !m.isStr()) diag.error(A[1]->loc, M("el mensaje de assert debe ser string, pero es ") + typeName(m));
        }
        e->srcText = assertText(e->loc);
        return VOID;
    }
    // Ordenar y agrupar: sort(xs), sort(xs, f), sort_by(xs, f), sort_desc(xs[, f]),
    // unique(xs), group_by(xs, f), min_by(xs, f), max_by(xs, f) y sum_by(xs, f).
    if (n == "chunks") {  // chunks(xs, n): trozos de n elementos (el último, más corto), sin copiar
        if (!arity(2, 2)) return ERR;
        Type st = asStream(A[0].get(), n);
        Type k = ex(A[1].get(), &INT);
        if (st.err() || k.err()) return ERR;
        if (st.width != 1) {
            diag.error(A[0]->loc, std::string("'chunks") + M("' necesita un slice, pero recibió ") + typeName(st));
            return ERR;
        }
        if (!k.isInt() || k.k != TK::Int) {
            diag.error(A[1]->loc, M("el tamaño de los trozos debe ser int, pero es ") + typeName(k));
            return ERR;
        }
        return Type::sliceOf(Type::sliceOf(st.elem(0)));
    }
    if (n == "sort" || n == "sort_by" || n == "sort_desc" || n == "unique" || n == "group_by" || n == "min_by" ||
        n == "max_by" || n == "sum_by") {
        bool optKey = n == "sort" || n == "sort_desc", noKey = n == "unique";
        if (!arity(noKey ? 1 : optKey ? 1 : 2, noKey ? 1 : 2)) return ERR;
        if (n == "sum_by") {  // sum_by(xs, f) es sum(map(xs, f))
            auto m = std::make_unique<Expr>(EK::Call, l);
            m->s = "map";
            m->a = std::move(A);
            A.clear();
            A.push_back(std::move(m));
            e->s = "sum";
            return builtin(e);
        }
        Type s = asStream(A[0].get(), n);
        if (s.err()) return ERR;
        if (s.width != 1) {
            diag.error(A[0]->loc, "'" + n + M("' necesita un slice, pero recibió ") + typeName(s), M("usa map para combinar los pares de zip"));
            return ERR;
        }
        Type t = s.elem(0), k = t;
        if (A.size() == 2) {
            k = fnArg(A[1].get(), {t}, n);
            if (k.err()) return ERR;
        }
        if (n == "group_by" ? !keyType(k) : !sortable(k)) {
            std::string que = A.size() == 2 ? M("la clave de '") + n + M("' debe ser ") : "'" + n + M("' necesita elementos ");
            diag.error(A.size() == 2 ? A[1]->loc : A[0]->loc,
                       que + (n == "group_by" ? M("int, string o una tupla de ellos") : M("números, bool, string, o tuplas o slices de ellos")) +
                           M(", pero es ") + typeName(k),
                       A.size() == 2 ? "" : M("ordena por una clave: sort_by(xs, x => x.campo)"));
            return ERR;
        }
        e->keyTy = k;
        if (n == "min_by" || n == "max_by") return t;
        if (n == "group_by") return mapOf(k, Type::sliceOf(t));
        return Type::sliceOf(t);
    }
    if (n == "map" || n == "filter") {
        if (!arity(2, 2)) return ERR;
        Type s = asStream(A[0].get(), n);
        if (s.err()) return ERR;
        Type r = fnArg(A[1].get(), elems(s), n);
        if (r.err()) return ERR;
        if (n == "filter") {
            if (r.k != TK::Bool) {
                diag.error(A[1]->loc, M("la función de filter debe devolver bool, pero devuelve ") + typeName(r));
                return ERR;
            }
            return s;
        }
        if (!r.element()) {
            diag.error(A[1]->loc, M("la función de map debe producir un número, bool, string, un struct, un enum o un slice, pero produce ") +
                                      typeName(r));
            return ERR;
        }
        return Type::streamOf(r);
    }
    if (n == "sum") {
        if (!arity(1, 1)) return ERR;
        Type s = asStream(A[0].get(), n);
        if (s.err()) return ERR;
        if (s.width != 1 || !allNumeric(s.elem(0))) {
            diag.error(A[0]->loc, M("sum necesita números (o structs de números), pero recibió ") + typeName(s),
                       s.width == 2 ? M("usa map para combinar los pares de zip") : "");
            return ERR;
        }
        return s.elem(0);
    }
    if (n == "count") {
        if (!arity(1, 1)) return ERR;
        Type s = asStream(A[0].get(), n);
        return s.err() ? ERR : INT;
    }
    if (n == "fold") {
        if (!arity(3, 3)) return ERR;
        Type s = asStream(A[0].get(), n);
        Type init;
        if (pureEmpty(A[1].get())) {  // fold([], ...): el tipo sale del contexto o de la función
            bool isM = emptyIsMap(A[1].get());
            int errs = diag.errors;
            Type g = want && want->base().k == TK::Slice && isMap(want->base()) == isM ? want->base() : s.err() ? ERR : guessAcc(isM ? 1 : 0, A[2].get(), elems(s));
            if (g.err() && diag.errors > errs) return ERR;
            if (g.err() && !s.err()) {
                diag.error(A[1]->loc, isM ? M("no puedo saber de qué tipo es este diccionario vacío")
                                              : M("no puedo saber de qué tipo es este slice vacío"),
                           isM ? M("anota el tipo, por ejemplo: let m: [string: int] = [:]")
                                   : M("anota el tipo, por ejemplo: let xs: []int = []"));
                return ERR;
            }
            init = ex(A[1].get(), g.err() ? nullptr : &g);
        } else init = ex(A[1].get());
        if (speculating && init.err() && !s.err()) return guessAcc(2, A[2].get(), elems(s));  // fold(acc, ...) en la prueba
        if (s.err() || init.err()) return ERR;
        if (!init.element() && init.k != TK::Slice) {  // un slice o un diccionario también
            diag.error(A[1]->loc, M("el valor inicial de fold debe ser int, float, bool, string, un struct o un slice"));
            return ERR;
        }
        std::vector<Type> ps{init};
        for (auto& t : elems(s)) ps.push_back(t);
        Type r = fnArg(A[2].get(), ps, "fold", &init);
        if (r.err()) return ERR;
        if (r != init) {
            diag.error(A[2]->loc, M("la función de fold debe devolver ") + typeName(init) + M(" (el tipo del acumulador), pero devuelve ") + typeName(r));
            return ERR;
        }
        return init;
    }
    return ERR;
}

// fold([], (acc, x) => acc + [x]): revisa una copia de la función con acc como
// comodín (ERR) y los avisos callados. Sirve el tipo que da la función o el que el
// contexto le pide a acc (un parámetro, un let anotado...).
Type Sema::guessAcc(int kind, Expr* f, const std::vector<Type>& elemTs) {
    auto fits = [&](const Type& t) { return t.k == TK::Slice && (kind == 2 || isMap(t) == (kind == 1)); };
    if (f->k == EK::Name && f->qual.empty()) {  // fold([], junta) con junta un parámetro fn
        if (Param* fp = fnParam(f->s))
            return !fp->sigParams.empty() && fits(fp->sigParams[0]) ? fp->sigParams[0] : ERR;
    }
    if (f->k == EK::Name) {  // una fn con nombre: su primer parámetro
        auto it = fns.find(key(f->s, f->qual, f->loc));
        if (it == fns.end() || it->second->isGeneric() || it->second->params.empty()) return ERR;
        Type t = it->second->params[0].ty;
        return fits(t) ? t : ERR;
    }
    if (f->k != EK::Lambda || f->params.size() != elemTs.size() + 1 || ctxs.empty()) return ERR;
    ExprP body = cloneExpr(f->a[0].get());
    std::string savedName = holeName;
    int savedKind = holeKind;
    Type savedHint = holeHint;
    holeName = f->params[0];
    holeKind = kind;
    holeHint = ERR;
    std::vector<Diagnostics::Record> quiet;
    auto* savedSink = diag.sink;
    int errs = diag.errors, warns = diag.warnings;
    auto savedLoaded = initLoaded;
    diag.sink = &quiet;
    speculating++;
    C().scopes.emplace_back();
    C().scopes.back()[f->params[0]] = ERR;
    for (size_t i = 0; i < elemTs.size(); i++) C().scopes.back()[f->params[i + 1]] = elemTs[i];
    Type t = valueOf(ex(body.get()));
    C().scopes.pop_back();
    speculating--;
    diag.sink = savedSink;
    diag.errors = errs;
    diag.warnings = warns;
    initLoaded = savedLoaded;
    Type r = holeFits(t) ? t : holeHint;
    // Sin tipo, los errores de la prueba suelen ser los de verdad (acc + [x * 1.5]): se muestran.
    if (r.err())
        for (auto& q : quiet)
            if (q.isErr) diag.report(true, q.loc, q.msg, q.hint);
    holeName = savedName;
    holeKind = savedKind;
    holeHint = savedHint;
    return r;
}

// ---------------------------------------------------------------- instrucciones

void Sema::stmt(Stmt* s) {
    switch (s->k) {
        case SK::Let:
        case SK::Var: {
            bool isVar = s->k == SK::Var;
            if (isVar && C().k != CtxK::Proc)
                diag.error(s->loc, M("var solo se puede usar dentro de un proceso"),
                           M("fuera de los procesos los valores son inmutables: usa let"));
            Type want = s->ann.present ? resolve(s->ann) : ERR;
            if (s->ann.present) noFallible(want, s->ann, isVar ? M("una variable var") : M("una variable let"));
            Type t = ex(s->e.get(), s->ann.present ? &want : nullptr);
            Type final = t;
            if (t.isVoid()) {
                diag.error(s->e->loc, "'" + s->name + M("' no puede guardar algo que no produce un valor"));
                final = ERR;
            } else if (t.k == TK::Stream && t.width == 2) {
                diag.error(s->e->loc, M("no se puede guardar un zip directamente"), M("transfórmalo con map"));
                final = ERR;
            } else if (s->ann.present) {
                if (!assignable(t, want))
                    diag.error(s->e->loc, "'" + s->name + M("' es ") + typeName(want) + M(", pero recibe ") + typeName(t));
                final = want;
                s->declTy = want;
            } else {
                final = valueOf(t);
            }
            C().scopes.back()[s->name] = Local(final, isVar);
            break;
        }
        case SK::Assign: {
            if (!s->qual.empty() && !arenas.count(own(s->qual, s->loc)) && aliasMod(s->qual, s->loc) < 0) {
                diag.error(s->loc, M("no se puede asignar a un campo ('") + s->qual + "." + s->name + "')",
                           M("asigna un valor completo, por ejemplo: ") + s->qual + M(" = Tipo(") + s->name + ": ..., ...)");
                ex(s->e.get());
                break;
            }
            if (s->qual.empty() && local(s->name)) {
                Local* lv = nullptr;
                for (auto it = C().scopes.rbegin(); it != C().scopes.rend() && !lv; ++it) {
                    auto f = it->find(s->name);
                    if (f != it->end()) lv = &f->second;
                }
                if (!lv->isVar) {
                    diag.error(s->loc, M("las variables let no se pueden reasignar ('") + s->name + "')",
                               C().k == CtxK::Proc ? M("si necesitas cambiarla, declárala con var: var ") + s->name + " = ..."
                                                   : M("crea una nueva: let ") + s->name + "2 = ...");
                    ex(s->e.get());
                    break;
                }
                s->toVar = true;
                Type vt = lv->ty;
                Type t = ex(s->e.get(), &vt);
                if (!assignable(t, vt))
                    diag.error(s->e->loc, "'" + s->name + M("' es ") + typeName(vt) + M(", pero se le asigna ") + typeName(t));
                break;
            }
            Slot* sl = findSlot(s->name, s->qual, s->loc, true);
            if (!sl) {
                ex(s->e.get());
                break;
            }
            s->slot = sl;
            writeSlot(sl, s->loc);
            Type t = ex(s->e.get(), &sl->ty);
            if (!assignable(t, sl->ty))
                diag.error(s->e->loc, "'" + sl->name + M("' es ") + typeName(sl->ty) + M(", pero se le asigna ") + typeName(t));
            break;
        }
        case SK::Expr: ex(s->e.get()); break;
        case SK::Store: {
            Expr* tg = s->target.get();
            Type b = ex(tg->a[0].get());
            if (b.err()) break;
            if (b.k != TK::RawPtr) {
                diag.error(s->loc, M("solo se puede escribir con [i] = a través de un puntero"),
                           M("los slices no se modifican: crea uno nuevo con map, + o with"));
                break;
            }
            if (!inUnsafe()) diag.error(s->loc, M("escribir a través de un puntero requiere unsafe"));
            Type i = ex(tg->a[1].get());
            if (!i.err() && i.k != TK::Int) diag.error(tg->a[1]->loc, M("el índice debe ser int, pero es ") + typeName(i));
            Type el = b.elem(0);
            Type v = ex(s->e.get(), &el);
            if (!assignable(v, el)) diag.error(s->e->loc, M("el puntero apunta a ") + typeName(el) + M(", pero se escribe ") + typeName(v));
            break;
        }
        case SK::Load:
        case SK::Unload: {
            if (inTest)
                diag.error(s->loc, M("un test no carga arenas ni arranca procesos"),
                           M("prueba las fn y los valores; los procesos, con un programa y su salida esperada"));
            effects(s->loc, s->k == SK::Load ? "load" : "unload");
            std::string ak = key(s->name, s->qual, s->loc);
            if (!s->qual.empty() && ak.empty()) {
                noModule(s->qual, s->loc);
                break;
            }
            auto it = arenas.find(ak);
            if (it != arenas.end() && privateUse(it->second, (s->qual.empty() ? "" : s->qual + ".") + s->name, s->loc)) break;
            if (it == arenas.end()) {
                std::vector<std::string> c;
                for (auto& kv : arenas) c.push_back(kv.first);
                std::string sg = suggest(s->name, c);
                diag.error(s->loc, M("no existe la arena '") + s->name + "'", sg.empty() ? "" : M("¿quisiste decir '") + sg + "'?");
                break;
            }
            s->arena = it->second;
            if (s->arena->isSystem) {
                diag.error(s->loc, M("la arena System siempre está cargada; no se puede cargar ni descargar"));
                break;
            }
            if (C().k == CtxK::Proc) C().proc->loads.insert(s->arena);
            if (s->e) {
                Type t = ex(s->e.get());
                if (!t.err() && !t.isStr())
                    diag.error(s->e->loc, M("el nombre del archivo debe ser un string, pero es ") + typeName(t));
                if (s->k == SK::Unload && C().k == CtxK::Proc) {
                    Process* pr = C().proc;
                    std::string missing;
                    for (auto& sl : s->arena->slots) {
                        if (!pr->readable.count(sl.get()) && !pr->writable.count(sl.get()))
                            missing += (missing.empty() ? "" : ", ") + sl->name;
                        pr->usedRead.insert(sl.get());  // guardar la arena los lee todos
                    }
                    if (!missing.empty())
                        diag.error(s->loc, M("para guardar la arena ") + s->arena->name + ", '" + pr->name +
                                               M("' tiene que leer todos sus datos"),
                                   M("agrega: read ") + missing);
                }
                for (auto& sl : s->arena->slots)
                    if (sl->ty.fallible)
                        diag.error(sl->loc, M("no se puede guardar en un archivo un dato que puede ser un error"));
            }
            if (s->k == SK::Load) {
                loadedSomewhere.insert(s->arena);
                if (C().k == CtxK::Init) initLoaded.insert(s->arena);
            } else if (C().k == CtxK::Init) {
                initLoaded.erase(s->arena);
            }
            break;
        }
        case SK::Start:
        case SK::Stop: {
            if (inTest)
                diag.error(s->loc, M("un test no carga arenas ni arranca procesos"),
                           M("prueba las fn y los valores; los procesos, con un programa y su salida esperada"));
            effects(s->loc, s->k == SK::Start ? "start" : "stop");
            std::string pk = key(s->name, s->qual, s->loc);
            if (!s->qual.empty() && pk.empty()) {
                noModule(s->qual, s->loc);
                break;
            }
            auto it = procs.find(pk);
            if (it != procs.end() && privateUse(it->second, (s->qual.empty() ? "" : s->qual + ".") + s->name, s->loc)) break;
            if (it == procs.end()) {
                std::vector<std::string> c;
                for (auto& kv : procs) c.push_back(kv.first);
                std::string sg = suggest(s->name, c);
                diag.error(s->loc, M("no existe el proceso '") + s->name + "'", sg.empty() ? "" : M("¿quisiste decir '") + sg + "'?");
                break;
            }
            s->proc = it->second;
            if (s->k == SK::Start) s->proc->started = true;
            break;
        }
    }
}

// ---------------------------------------------------------------- declaraciones

void Sema::checkFn(FnDecl* f) {
    if (f->state != 0) return;
    if (f->isGeneric()) {  // plantilla: se revisa cada versión
        f->state = 2;
        return;
    }
    if (f->isExtern) {
        f->state = 2;
        for (auto& p : f->params)
            if (!p.ty.scalar() && p.ty.k != TK::RawPtr && !p.ty.err())
                diag.error(p.ann.loc, M("los parámetros de una función extern solo pueden ser números o bool"));
        if (f->retAnn.present && !f->ret.scalar() && f->ret.k != TK::RawPtr && !f->ret.err())
            diag.error(f->retAnn.loc, M("una función extern solo puede devolver int, float o bool"));
        if (!f->retAnn.present) f->ret = VOID;
        return;
    }
    f->state = 1;
    auto savedSubst = subst;
    subst = f->typeArgs.empty() ? nullptr : &f->typeArgs;
    pushCtx(CtxK::Fn, nullptr, f);
    for (auto& p : f->params)
        if (!p.isFn) C().scopes.back()[p.name] = p.ty;
    Type t = ex(f->body.get(), f->retAnn.present ? &f->ret : nullptr);
    if (f->retAnn.present) {
        if (!assignable(t, f->ret)) {
            if (f->isConst)
                diag.error(f->body->loc, M("la constante '") + f->name + M("' es ") + typeName(f->ret) + M(", pero su valor es ") +
                                             typeName(t));
            else
                diag.error(f->body->loc, M("la función '") + f->name + M("' debe devolver ") + typeName(f->ret) +
                                             M(", pero su cuerpo produce ") + typeName(t));
        }
    } else if (t.isVoid() && f->isConst) {
        diag.error(f->loc, M("la constante '") + f->name + M("' no tiene valor"));
        f->ret = ERR;
    } else if (t.isVoid()) {
        diag.error(f->loc, M("la función '") + f->name + M("' no produce ningún valor"),
                   M("las funciones fn calculan un resultado; los efectos van en procesos"));
        f->ret = ERR;
    } else if (t.k == TK::Stream && t.width == 2) {
        diag.error(f->body->loc, M("una función no puede devolver un zip directamente"), M("transfórmalo con map"));
        f->ret = ERR;
    } else {
        f->ret = valueOf(t);
    }
    ctxs.pop_back();
    if (f->isConst && !f->ret.err()) {
        if (f->ret.fallible) {
            if (f->retAnn.present) diag.error(f->retAnn.loc, M("una constante no puede ser un error"));
        } else if (f->ret.k == TK::Stream || f->ret.k == TK::Ptr || f->ret.k == TK::RawPtr)
            diag.error(f->body->loc, M("una constante no puede ser ") + typeName(f->ret));
    }
    if (f->isInline && !f->selfCalls.empty()) {
        markInlineTail(f->body.get(), f);
        for (Expr* c : f->selfCalls)
            if (!c->inlineTail)
                diag.error(c->loc, "'" + f->name + M("' recibe funciones, así que solo puede llamarse a sí misma como último paso"),
                           M("una llamada de cola se convierte en un bucle; las demás necesitarían expandirse sin fin"));
        f->loops = true;
    }
    subst = savedSubst;
    f->state = 2;
}

// Resuelve los tipos de los parámetros y del resultado de una fn (en una versión de
// una genérica, con subst puesto).
void Sema::declareParams(FnDecl* F) {
    std::set<std::string> seen;
    for (auto& p : F->params) {
        if (!seen.insert(p.name).second) diag.error(p.loc, M("el parámetro '") + p.name + M("' está repetido"));
        if (p.ann.fn) {
            if (F->isExtern) diag.error(p.ann.loc, M("una función extern no puede recibir funciones"));
            p.isFn = true;
            F->isInline = true;
            for (auto& a : p.ann.fn->params) {
                Type t = resolve(a);
                noFallible(t, a, M("un parámetro"));
                p.sigParams.push_back(t);
            }
            p.sigRet = resolve(p.ann.fn->ret);
            p.ty = VOID;
            continue;
        }
        p.ty = resolve(p.ann);
        noFallible(p.ty, p.ann, M("un parámetro"));
        if (p.ty.fallible) p.ty = ERR;
    }
    if (F->retAnn.present) F->ret = resolve(F->retAnn);
}

// La versión de la fn genérica g para los argumentos de la llamada e. Deduce cada
// tipo genérico de los argumentos que no son funciones (en orden: una vez deducido,
// los siguientes se revisan con ese tipo, así los literales se adaptan) y deja sus
// tipos en pre (checked[i] dice cuáles ya se revisaron). nullptr si no se pudo.
FnDecl* Sema::instantiate(FnDecl* g, Expr* e, std::vector<Type>& pre, std::vector<bool>& checked) {
    if (e->a.size() != g->params.size()) {
        diag.error(e->loc, "'" + g->name + M("' recibe ") + plural(g->params.size(), M("argumento"), M("argumentos")) +
                               M(", pero le pasaste ") + std::to_string(e->a.size()));
        return nullptr;
    }
    auto isTP = [&](const std::string& n) { return std::find(g->typeParams.begin(), g->typeParams.end(), n) != g->typeParams.end(); };
    std::map<std::string, Type> b;
    std::map<std::string, size_t> from;
    bool bad = false;
    for (size_t i = 0; i < e->a.size(); i++) {
        const TypeAnn& a = g->params[i].ann;
        // [] o [:] no dicen su tipo: se revisan después, con el de la versión.
        if (!a.fn && e->a[i]->k == EK::SliceLit && e->a[i]->a.empty() && mentions(a, isTP)) continue;
        if (!a.fn && !a.args.empty() && mentions(a, isTP)) {  // Par[T, int], []Opcion[T]...
            Type t = ex(e->a[i].get());
            pre[i] = t;
            checked[i] = true;
            if (t.err()) {
                bad = true;
                continue;
            }
            std::string err = unify(a, t, b, isTP);
            if (!err.empty()) {
                diag.error(e->a[i]->loc, "'" + g->name + "': " + err);
                bad = true;
            }
            for (auto& kv : b)
                if (!from.count(kv.first)) from[kv.first] = i + 1;
            continue;
        }
        if (a.fn || !a.qual.empty() || !isTP(a.name)) continue;
        Type t;
        if (b.count(a.name)) {
            Type want = a.slice ? Type::sliceOf(b[a.name]) : b[a.name];
            t = ex(e->a[i].get(), &want);
        } else {
            t = ex(e->a[i].get());
        }
        pre[i] = t;
        checked[i] = true;
        if (t.err()) {
            bad = true;
            continue;
        }
        Type v = valueOf(t).base();
        Type bound = v;
        if (a.slice) {
            if (v.k != TK::Slice) {
                diag.error(e->a[i]->loc, "'" + g->name + M("' espera un slice en el argumento ") + std::to_string(i + 1) +
                                             M(", pero recibió ") + typeName(t));
                bad = true;
                continue;
            }
            bound = v.elem(0);
        }
        if (bound.isVoid()) {
            diag.error(e->a[i]->loc, M("no puedo deducir ") + a.name + M(" de este argumento"));
            bad = true;
            continue;
        }
        if (!b.count(a.name)) {
            b[a.name] = bound;
            from[a.name] = i + 1;
        } else if (b[a.name] != bound) {
            diag.error(e->a[i]->loc, "'" + g->name + M("': por el argumento ") + std::to_string(from[a.name]) + " " + a.name +
                                         M(" es ") + typeName(b[a.name]) + M(", pero por el argumento ") + std::to_string(i + 1) +
                                         M(" sería ") + typeName(bound));
            bad = true;
        }
    }
    if (bad) return nullptr;
    std::string missing;
    for (auto& tp : g->typeParams)
        if (!b.count(tp)) missing += (missing.empty() ? "" : ", ") + tp;
    if (!missing.empty()) {
        diag.error(e->loc, M("no puedo deducir ") + missing + M(" al llamar a ") + "'" + g->name + "'" + M(": los argumentos no lo dicen"),
                   M("anota el tipo del slice vacío, por ejemplo: let xs: []int = []"));
        for (size_t i = 0; i < e->a.size(); i++)  // ese error ya los explica
            if (e->a[i]->k == EK::SliceLit && e->a[i]->a.empty()) checked[i] = true;
        return nullptr;
    }
    std::string key = g->name + "[", desc;
    for (size_t k = 0; k < g->typeParams.size(); k++) {
        const std::string& tp = g->typeParams[k];
        key += (k ? ", " : "") + typeName(b[tp]);
        desc += (k ? ", " : "") + tp + " = " + typeName(b[tp]);
    }
    key += "]";
    auto it = g->instances.find(key);
    if (it != g->instances.end()) return it->second;
    std::unique_ptr<FnDecl> inst = reparseFn(g->tokens);
    if (!inst) return nullptr;
    inst->name = key;
    inst->typeParams.clear();
    inst->typeArgs = b;
    inst->genericOf = g;
    FnDecl* r = inst.get();
    instances.push_back(std::move(inst));
    g->instances[key] = r;
    auto saved = subst;
    subst = &r->typeArgs;
    declareParams(r);
    subst = saved;
    int before = diag.errors;
    checkFn(r);
    if (diag.errors > before)
        diag.error(e->loc, "'" + g->name + M("' no funciona con ") + desc, M("los errores de arriba son de esa versión"));
    return r;
}

// Marca las llamadas de f a sí misma en posición de cola: el valor del cuerpo, o de
// una rama de un if (o del final de un bloque) que es ese valor.
void Sema::markInlineTail(Expr* e, FnDecl* f) {
    if (!e) return;
    if (e->k == EK::Call && e->fn == f && !e->callParam) e->inlineTail = true;
    if (e->k == EK::If && e->hasValue) {
        markInlineTail(e->a[1].get(), f);
        if (e->a.size() > 2) markInlineTail(e->a[2].get(), f);
    }
    if (e->k == EK::Block && e->hasValue && !e->stmts.empty() && e->stmts.back()->k == SK::Expr)
        markInlineTail(e->stmts.back()->e.get(), f);
}

// Las fn que reciben funciones se expanden en cada llamada: si se llaman entre sí en
// ciclo (a llama a b y b llama a a), la expansión no termina. Las llamadas de una a
// sí misma ya las revisó checkFn.
void Sema::inlineCycles() {
    std::map<FnDecl*, std::vector<Expr*>> calls;  // llamadas a otras fn que reciben funciones
    std::function<void(Expr*, FnDecl*)> walk = [&](Expr* e, FnDecl* from) {
        if (!e) return;
        if (e->k == EK::Call && e->fn && e->fn->isInline && e->fn != from) calls[from].push_back(e);
        for (auto& a : e->a) walk(a.get(), from);
        for (auto& st : e->stmts) walk(st->e.get(), from);
    };
    for (auto& F : P.fns)
        if (F->isInline) walk(F->body.get(), F.get());
    std::map<FnDecl*, int> color;  // 0 sin ver, 1 en el camino, 2 listo
    std::vector<FnDecl*> path;
    std::function<bool(FnDecl*)> dfs = [&](FnDecl* f) {
        color[f] = 1;
        path.push_back(f);
        for (Expr* c : calls[f]) {
            FnDecl* g = c->fn;
            if (color[g] == 1) {
                std::string chain;
                for (auto it = std::find(path.begin(), path.end(), g); it != path.end(); ++it) chain += (*it)->name + " → ";
                diag.error(c->loc, M("las fn que reciben funciones no pueden llamarse en ciclo: ") + chain + g->name,
                           M("las fn que reciben funciones se expanden en cada llamada"));
                return true;
            }
            if (color[g] == 0 && dfs(g)) return true;
        }
        path.pop_back();
        color[f] = 2;
        return false;
    };
    for (auto& F : P.fns)
        if (F->isInline && color[F.get()] == 0 && dfs(F.get())) return;
}

// Una constante no puede depender de sí misma, tampoco a través de funciones
// (const a = f() y fn f() int = a + 1): se calcularía sin fin.
void Sema::constCycles() {
    for (auto& C0 : P.fns) {
        FnDecl* c = C0.get();
        if (!c->isConst) continue;
        std::set<FnDecl*> seen;
        Expr* where = nullptr;
        std::function<bool(Expr*)> walk = [&](Expr* e) -> bool {
            if (!e) return false;
            if (e->k == EK::Call && e->fn && !e->fn->isExtern) {
                if (e->fn == c) {
                    where = e;
                    return true;
                }
                if (seen.insert(e->fn).second && walk(e->fn->body.get())) return true;
            }
            for (auto& a : e->a)
                if (walk(a.get())) return true;
            for (auto& st : e->stmts)
                if (walk(st->e.get())) return true;
            return false;
        };
        if (walk(c->body.get())) {
            diag.error(where->loc, M("la constante '") + c->name + M("' depende de sí misma"));
            return;
        }
    }
}

void Sema::checkProcess(Process* pr) {
    if (pr->isUnsafe) pr->exclusive = M("es unsafe");
    if (pr->isUnsafe && pr->background)
        diag.error(pr->bgLoc, M("un proceso de fondo no puede ser unsafe"),
                   M("no se puede saber qué toca el código de C desde otro hilo"));
    std::map<Slot*, std::string> seen;
    auto list = [&](std::vector<NameRef>& L, const char* kind) {
        for (auto& r : L) {
            if (r.qual.empty() && (r.name == "Time" || r.name == "Now")) {
                r.isTime = true;
                if (std::string(kind) != "read")
                    diag.error(r.loc, reloj(M("Time lo escribe el sistema; los procesos solo pueden leerlo"), r.name),
                               reloj(M("usa 'read Time'"), r.name));
                else (r.name == "Now" ? pr->readsNow : pr->readsTime) = true;
                continue;
            }
            r.slot = findSlot(r.name, r.qual, r.loc, true);
            if (!r.slot) continue;
            if (r.slot->arena->isSystem && !r.slot->sysOut && std::string(kind) != "read") {
                diag.error(r.loc, "'" + r.name + M("' lo escribe el sistema; los procesos solo pueden leerlo"),
                           M("usa 'read ") + r.name + "'");
                continue;
            }
            if (std::string(kind) != "read") r.slot->escrito = true;
            auto prev = seen.find(r.slot);
            if (prev != seen.end()) {
                if (prev->second == kind)
                    diag.warning(r.loc, "'" + r.name + M("' aparece dos veces en '") + kind + "'");
                else
                    diag.error(r.loc, "'" + r.name + M("' aparece en '") + prev->second + M("' y en '") + kind + "'",
                               M("para leer y reescribir un dato usa solo 'update ") + r.name + "'");
                continue;
            }
            seen[r.slot] = kind;
            std::string k = kind;
            if (k == "read" || k == "update") pr->readable.insert(r.slot);
            if (k == "write" || k == "update") pr->writable.insert(r.slot);
        }
    };
    list(pr->reads, "read");
    list(pr->writes, "write");
    list(pr->updates, "update");

    if (pr->triggers.empty())
        diag.error(pr->loc, M("el proceso '") + pr->name + M("' no tiene trigger"),
                   M("agrega 'on changed(Dato)', 'on each(Dato)', 'on when(condición)', 'on tick(100ms)', 'on start' u 'on next'"));
    for (auto& t : pr->triggers) {
        switch (t.k) {
            case TrigK::Changed:
                if (t.qual.empty() && (t.name == "Time" || t.name == "Now")) {
                    diag.error(t.loc, reloj(M("Time cambia continuamente y no puede ser un trigger"), t.name),
                               reloj(M("usa 'on tick(16ms)' y lee el tiempo con 'read Time'"), t.name));
                    break;
                }
                t.slot = findSlot(t.name, t.qual, t.loc, true);
                if (t.slot) pr->trigSlots.insert(t.slot);
                break;
            case TrigK::Each:
                if (t.qual.empty() && (t.name == "Time" || t.name == "Now")) {
                    diag.error(t.loc, reloj(M("Time cambia continuamente y no puede ser un trigger"), t.name),
                               reloj(M("usa 'on tick(16ms)' y lee el tiempo con 'read Time'"), t.name));
                    break;
                }
                t.slot = findSlot(t.name, t.qual, t.loc, true);
                if (!t.slot) break;
                if (t.slot->soa) {
                    diag.error(t.loc, M("each todavía no admite datos soa"), M("usa changed(") + t.name + ")");
                    break;
                }
                pr->trigSlots.insert(t.slot);
                pr->eachSlot = t.slot;
                t.slot->eachSubs.push_back(pr);
                if (pr->triggers.size() > 1)
                    diag.error(t.loc, M("each no se puede combinar con otros triggers"),
                               M("each corre una vez por cada valor publicado de '") + t.name + "'");
                break;
            case TrigK::When: {
                pushCtx(CtxK::Guard, pr);
                size_t before = pr->trigSlots.size();
                Type c = ex(t.cond.get());
                if (!c.err() && c.k != TK::Bool)
                    diag.error(t.cond->loc, M("la condición de when debe ser bool, pero es ") + typeName(c));
                else if (!c.err() && pr->trigSlots.size() == before)
                    // when se revisa cuando cambia un dato de su condición: sin datos, nunca.
                    diag.warning(t.loc, M("la condición de when no lee ningún dato, así que '") + pr->name +
                                                  M("' nunca se va a activar"),
                                 M("when se activa cuando cambia un dato de su condición; para correr seguido usa on tick(100ms)"));
                ctxs.pop_back();
                if (pr->triggers.size() > 1)
                    diag.error(t.loc, M("when no se puede combinar con otros triggers"),
                               M("when ya se activa cuando cambia cualquier dato de su condición"));
                break;
            }
            case TrigK::Tick:
                if (t.ms <= 0) diag.error(t.loc, M("el intervalo de tick debe ser mayor que cero"));
                if (pr->has(TrigK::After))
                    diag.error(t.loc, M("tick y after no se pueden combinar"), M("usa dos procesos"));
                break;
            case TrigK::After:
                if (t.ms <= 0) diag.error(t.loc, M("la espera de after debe ser mayor que cero"), M("para correr al arrancar usa on start"));
                break;
            case TrigK::Start: break;
            case TrigK::Next:
                if (pr->triggers.size() > 1)
                    diag.error(t.loc, M("next no se puede combinar con otros triggers"),
                               M("next ya corre todo el tiempo: al arrancar y apenas termina cada oleada suya"));
                break;
        }
    }
    for (Slot* s : pr->trigSlots) pr->readable.insert(s);

    pushCtx(CtxK::Proc, pr);
    const Type* want = pr->writable.size() == 1 ? &(*pr->writable.begin())->ty : nullptr;
    Type t = ex(pr->body.get(), want);
    if (!t.isVoid() && !t.err()) {
        if (pr->writable.size() == 1) {
            Slot* target = *pr->writable.begin();
            if (!assignable(t, target->ty))
                diag.error(pr->body->loc, M("el proceso produce ") + typeName(t) + M(", pero '") + target->name + M("' es ") +
                                              typeName(target->ty));
            pr->implicitTarget = target;
            pr->usedWrite.insert(target);
        } else if (pr->writable.empty()) {
            diag.error(pr->body->loc,
                       M("el cuerpo del proceso produce un valor (") + typeName(t) + M("), pero no declara dónde guardarlo"),
                       M("agrega 'write Dato' o 'update Dato' en la cabecera"));
        } else {
            diag.error(pr->body->loc, M("el proceso escribe varios datos: asigna cada uno explícitamente"),
                       M("usa un bloque: = { A = ...  B = ... }"));
        }
    }
    ctxs.pop_back();

    for (auto& r : pr->reads) {
        if (r.isTime && !(r.name == "Now" ? pr->usedNow : pr->usedTime))
            diag.warning(r.loc, M("el proceso '") + pr->name + reloj(M("' declara 'read Time' pero no lo usa"), r.name));
        if (r.slot && !pr->usedRead.count(r.slot) && !pr->trigSlots.count(r.slot))
            diag.warning(r.loc, M("el proceso '") + pr->name + M("' declara 'read ") + r.name + M("' pero no lo usa"));
    }
    for (auto* L : {&pr->writes, &pr->updates})
        for (auto& r : *L)
            if (r.slot && !pr->usedWrite.count(r.slot))
                diag.warning(r.loc, M("el proceso '") + pr->name + M("' declara que escribe '") + r.name +
                                        M("' pero nunca lo escribe"));
    for (auto& r : pr->updates)
        if (r.slot && pr->usedWrite.count(r.slot) && !pr->usedRead.count(r.slot) && !pr->trigSlots.count(r.slot))
            diag.warning(r.loc, M("el proceso '") + pr->name + M("' declara 'update ") + r.name + M("' pero no lo lee"),
                         M("usa 'write ") + r.name + "'");
}

// Orden topológico por niveles; ciclos (permitidos solo con unsafe).
//
// Un dato puede tener varios escritores: corren en orden fijo (el de declaración)
// y nunca en paralelo entre sí. Si uno de ellos se activa con ese dato (changed o
// each), debe correr después de los demás escritores, para ver lo que escribieron.
void Sema::graph() {
    for (auto& pr : P.procs)
        for (Slot* s : P.slots)
            if (pr->writable.count(s)) s->writers.push_back(pr.get());

    size_t n = P.procs.size();
    auto pr = [&](size_t i) { return P.procs[i].get(); };
    // why[i*n+j]: datos que i escribe y j usa  →  arista i → j (i corre antes)
    std::vector<std::vector<Slot*>> why(n * n);
    for (size_t i = 0; i < n; i++)
        for (size_t j = 0; j < n; j++) {
            if (i == j) continue;
            for (Slot* s : P.slots) {
                if (!pr(i)->writable.count(s)) continue;
                if (pr(j)->writable.count(s)) {
                    bool trigI = pr(i)->trigSlots.count(s), trigJ = pr(j)->trigSlots.count(s);
                    if (trigJ || (!trigI && i < j)) why[i * n + j].push_back(s);
                } else if (pr(j)->readable.count(s)) {
                    why[i * n + j].push_back(s);
                }
            }
        }
    auto edge = [&](size_t i, size_t j) { return !why[i * n + j].empty(); };

    // Alcanzabilidad (Floyd–Warshall booleano) para saber qué aristas están en un ciclo.
    std::vector<char> reach(n * n, 0);
    for (size_t i = 0; i < n; i++)
        for (size_t j = 0; j < n; j++) reach[i * n + j] = edge(i, j);
    for (size_t k = 0; k < n; k++)
        for (size_t i = 0; i < n; i++)
            if (reach[i * n + k])
                for (size_t j = 0; j < n; j++)
                    if (reach[k * n + j]) reach[i * n + j] = 1;
    // Un proceso unsafe rompe los ciclos que pasan por él: ignoramos las aristas
    // del ciclo que llegan a él (leerá el valor anterior y se reactivará después).
    for (size_t i = 0; i < n; i++)
        for (size_t j = 0; j < n; j++)
            if (edge(i, j) && pr(j)->isUnsafe && reach[j * n + i]) why[i * n + j].clear();

    std::vector<int> indeg(n, 0), level(n, 0);
    for (size_t i = 0; i < n; i++)
        for (size_t j = 0; j < n; j++)
            if (edge(i, j)) indeg[j]++;
    std::vector<bool> done(n, false);
    size_t ndone = 0;
    while (ndone < n) {
        size_t pick = n;
        for (size_t i = 0; i < n; i++)
            if (!done[i] && indeg[i] == 0) { pick = i; break; }
        if (pick == n) {
            // Ciclo sin unsafe: lo recorremos hacia atrás desde cualquier nodo restante.
            size_t u = 0;
            while (done[u]) u++;
            std::vector<size_t> path;
            std::vector<int> pos(n, -1);
            while (pos[u] < 0) {
                pos[u] = (int)path.size();
                path.push_back(u);
                for (size_t v = 0; v < n; v++)
                    if (!done[v] && edge(v, u)) { u = v; break; }
            }
            std::vector<size_t> cyc(path.begin() + pos[u], path.end());
            std::reverse(cyc.begin(), cyc.end());
            std::rotate(cyc.begin(), std::min_element(cyc.begin(), cyc.end()), cyc.end());
            std::string chain, detail;
            for (size_t k = 0; k < cyc.size(); k++) {
                size_t a = cyc[k], b = cyc[(k + 1) % cyc.size()];
                chain += pr(a)->name + " → ";
                if (!detail.empty()) detail += "; ";
                Slot* s = why[a * n + b][0];
                bool reads = pr(b)->trigSlots.count(s) || !pr(b)->writable.count(s);
                detail += pr(a)->name + M(" escribe ") + s->name + (reads ? M(" que lee ") : M(" antes que ")) + pr(b)->name;
            }
            chain += pr(cyc[0])->name;
            diag.error(pr(cyc[0])->loc, M("hay un ciclo entre procesos: ") + chain,
                       detail + M(". Si el ciclo es intencional, marca uno de ellos como 'unsafe process'"));
            for (size_t i = 0; i < n; i++)
                if (!done[i]) { done[i] = true; ndone++; }
            break;
        }
        done[pick] = true;
        ndone++;
        for (size_t j = 0; j < n; j++)
            if (edge(pick, j)) {
                indeg[j]--;
                level[j] = std::max(level[j], level[pick] + 1);
            }
    }
    for (size_t i = 0; i < n; i++) {
        pr(i)->level = level[i];
        P.order.push_back(pr(i));
    }
    std::stable_sort(P.order.begin(), P.order.end(),
                     [](Process* a, Process* b) { return a->level < b->level; });
    for (size_t i = 0; i < P.order.size(); i++) P.order[i]->order = (int)i;
}

// Agrega la arena Sistema (al final, para no cambiar los ids de las arenas del
// programa) y el struct MensajeRed.
static void addSystem(Program& P) {
    using Campos = std::vector<std::pair<const char*, const char*>>;
    // Los structs de los datos del sistema; el runtime los escribe con la misma forma.
    auto tipo = [&](const char* nombre, const Campos& campos) {
        auto m = std::make_unique<StructDecl>();
        m->name = nombre;
        m->isSystem = true;
        for (auto [n, t] : campos) {
            Field f;
            f.name = n;
            std::string ts = t;
            if (ts == "[string:string]") {  // las cabeceras de HTTP
                TypeAnn k;
                k.name = "string";
                k.present = true;
                f.ann.map = true;
                f.ann.args = {k, k};
                f.ann.present = true;
                m->fields.push_back(f);
                continue;
            }
            f.ann.slice = ts.rfind("[]", 0) == 0;
            f.ann.name = f.ann.slice ? ts.substr(2) : ts;
            f.ann.present = true;
            m->fields.push_back(f);
        }
        P.structs.insert(P.structs.begin(), std::move(m));
    };
    // Las tuplas: plantillas genéricas "(2)" a "(8)" con campos 0, 1... de tipos $0,
    // $1... Sus nombres no se pueden escribir: se usan con (a, b) y (int, string).
    for (int n = 8; n >= 2; n--) {
        auto t = std::make_unique<StructDecl>();
        t->name = "(" + std::to_string(n) + ")";
        t->isSystem = true;
        t->isTuple = true;
        for (int i = 0; i < n; i++) {
            t->typeParams.push_back("$" + std::to_string(i));
            Field f;
            f.name = std::to_string(i);
            f.ann.name = "$" + std::to_string(i);
            f.ann.present = true;
            t->fields.push_back(f);
        }
        P.structs.insert(P.structs.begin(), std::move(t));
    }
    tipo("NetMessage", {{"client", "int"}, {"text", "string"}});
    tipo("NetPacket", {{"client", "int"}, {"bytes", "[]u8"}});
    tipo("ExecOutput", {{"code", "int"}, {"stdout", "string"}, {"stderr", "string"}});
    tipo("FileInfo", {{"size", "int"}, {"modified", "float"}, {"is_dir", "bool"}});
    tipo("HttpRequest", {{"id", "int"},
                         {"method", "string"},
                         {"path", "string"},
                         {"query", "string"},
                         {"headers", "[string:string]"},
                         {"body", "string"}});
    tipo("HttpResponse", {{"status", "int"}, {"headers", "[string:string]"}, {"body", "string"}});
    tipo("FrameInfo", {{"number", "int"}, {"dt", "float"}});
    tipo("Touch", {{"id", "int"}, {"x", "float"}, {"y", "float"}});
    tipo("Pad", {{"id", "int"},
                 {"name", "string"},
                 {"left_x", "float"},
                 {"left_y", "float"},
                 {"right_x", "float"},
                 {"right_y", "float"},
                 {"left_trigger", "float"},
                 {"right_trigger", "float"},
                 {"buttons", "[]string"}});
    // El mezclador. Mix primero, por lo mismo que Canvas.
    tipo("Mix", {{"voices", "[]Voice"}, {"streams", "[]AudioStream"}});
    tipo("Voice", {{"id", "int"}, {"sound", "int"}, {"volume", "float"}, {"pan", "float"}, {"pitch", "float"}, {"loop", "bool"}});
    tipo("AudioStream", {{"id", "int"},
                         {"part", "int"},
                         {"volume", "float"},
                         {"pan", "float"},
                         {"samples", "[]f32"},
                         {"channels", "int"},
                         {"rate", "int"}});
    tipo("AudioClip", {{"samples", "[]f32"}, {"channels", "int"}, {"rate", "int"}});
    tipo("Playback", {{"id", "int"}, {"time", "float"}, {"remaining", "float"}, {"ended", "bool"}});
    tipo("MouseState", {{"x", "float"},
                         {"y", "float"},
                         {"dx", "float"},
                         {"dy", "float"},
                         {"left", "bool"},
                         {"right", "bool"},
                         {"middle", "bool"},
                         {"wheel", "int"}});
    // GPU (sandstorm). Lienzo primero: tipo() inserta al principio, y así cada
    // struct queda después de los que usa.
    tipo("Canvas", {{"background", "i32"}, {"draws", "[]Draw"}});
    tipo("Draw", {{"shader", "int"},
                   {"mesh", "int"},
                   {"textures", "[]int"},
                   {"values", "[]f32"},
                   {"blend", "int"},
                   {"instances", "[]f32"},
                   {"per_instance", "[]int"},
                   {"one_sided", "bool"}});
    tipo("GpuResources", {{"meshes", "[]Mesh"}, {"textures", "[]Texture"}, {"shaders", "[]Shader"}});
    tipo("Shader", {{"vertex", "string"}, {"fragment", "string"}, {"uniforms", "[]string"}});
    tipo("Texture", {{"width", "int"}, {"height", "int"}, {"px", "[]i32"}, {"smooth", "bool"}});
    tipo("Mesh", {{"vertices", "[]f32"}, {"attributes", "[]int"}, {"indices", "[]i32"}});
    auto a = std::make_unique<Arena>();
    a->name = "System";
    a->isSystem = true;
    for (int i = 0; i < N_SYS; i++) {
        auto s = std::make_unique<Slot>();
        s->name = SYS_SLOTS[i];
        std::string t = SYS_TYPES[i];
        s->ann.present = true;
        s->ann.slice = t.rfind("[]", 0) == 0;
        s->ann.name = s->ann.slice ? t.substr(2) : t;
        if (t == "[string: string]") {  // Env
            TypeAnn str;
            str.present = true;
            str.name = "string";
            s->ann.name.clear();
            s->ann.map = true;
            s->ann.args = {str, str};
        }
        s->arena = a.get();
        s->sysOut = i == SYS_PANTALLA || i == SYS_GPU || i == SYS_DIBUJO || i == SYS_SONIDOS || i == SYS_MEZCLA;
        a->slots.push_back(std::move(s));
    }
    P.arenas.push_back(std::move(a));
}

// Un proceso de fondo publica en otra oleada lo que calculó con los valores de cuando
// se lanzó. Si otro proceso escribiera los mismos datos en el medio, esa escritura se
// perdería: por eso tiene que ser el único que los escribe.
void Sema::checkBackground() {
    for (auto& pr : P.procs) {
        if (!pr->background) continue;
        for (auto* L : {&pr->reads, &pr->writes, &pr->updates})
            for (auto& r : *L)
                if (r.slot && r.slot->soa)
                    diag.error(r.loc, M("un proceso de fondo todavía no admite datos soa"),
                               M("lee o escribe una copia que no sea soa"));
        for (auto* L : {&pr->writes, &pr->updates})
            for (auto& r : *L) {
                if (!r.slot) continue;
                if (r.slot->arena->isSystem) {
                    diag.error(r.loc, M("un proceso de fondo no puede escribir '") + r.name + "'",
                               M("los datos del sistema los publica el hilo principal; escribe un dato propio y "
                                 "dibújalo desde otro proceso"));
                    continue;
                }
                for (auto& q : P.procs)
                    if (q.get() != pr.get() && q->writable.count(r.slot))
                        diag.error(r.loc, "'" + r.name + M("' también lo escribe el proceso '") + q->name + "'",
                                   M("un proceso de fondo tiene que ser el único que escribe sus datos"));
            }
    }
}

void Sema::run() {
    addSystem(P);
    // Registro de nombres
    for (auto& S : P.structs) {
        if (SCALARS.count(S->name)) diag.error(S->loc, "'" + S->name + M("' ya es un tipo básico"));
        else if (structs.count(S->name)) diag.error(S->loc, M("ya existe un tipo llamado '") + S->name + "'");
        structs[S->name] = S.get();
        for (size_t i = 0; i < S->variants.size(); i++) {
            StructDecl* V = S->variants[i].get();
            V->parent = S.get();
            V->tag = (int)i;
            if (variants.count(V->name) || SCALARS.count(V->name))
                diag.error(V->loc, M("ya existe un tipo o una variante llamada '") + V->name + "'");
            variants[V->name] = V;
        }
    }
    for (auto& [n, V] : variants)
        if (structs.count(n)) diag.error(V->loc, M("ya existe un tipo llamado '") + n + "'");
    for (auto& S : P.structs) {
        std::set<std::string> tps;
        for (auto& tp : S->typeParams)
            if (!tps.insert(tp).second) diag.error(S->loc, M("el tipo genérico '") + tp + M("' está repetido"));
            else if (structs.count(tp) || SCALARS.count(tp))
                diag.error(S->loc, "'" + tp + M("' ya es un tipo"), M("los tipos genéricos suelen llamarse T, U..."));
        if (!S->isGeneric()) resolveStruct(S.get());  // una plantilla se resuelve en cada versión
    }
    // El runtime anota las arenas cargadas en una máscara de 64 bits: el bit 0
    // es la arena temporal y otro la arena Sistema, así que quedan 62.
    constexpr int kMaxArenas = 62;
    int propias = 0;
    for (auto& A : P.arenas) {
        if (arenas.count(A->name)) diag.error(A->loc, M("ya existe una arena llamada '") + A->name + "'");
        if (!A->isSystem && ++propias == kMaxArenas + 1)
            diag.error(A->loc,
                       M("demasiadas arenas: el máximo es ") + std::to_string(kMaxArenas) + M(", y '") + A->name +
                           M("' es la número ") + std::to_string(propias),
                       M("una arena agrupa datos con el mismo tiempo de vida; las entidades van en slices dentro de una arena, y los niveles pueden recargar una misma arena con load ... from"));
        arenas[A->name] = A.get();
        A->id = (int)arenas.size();
        if (A->isSystem) {
            initLoaded.insert(A.get());
            loadedSomewhere.insert(A.get());
        }
        for (auto& S : A->slots) {
            if (A->isPrivate) S->isPrivate = true;
            if (S->name == "Time" || S->name == "Now")
                diag.error(S->loc, reloj(M("'Time' es un dato del sistema"), S->name), M("elige otro nombre"));
            auto prev = slots.find(S->name);
            bool clash = prev != slots.end() && A->isSystem;
            if (clash)
                diag.error(prev->second->loc, "'" + S->name + M("' es un dato del sistema"), M("elige otro nombre"));
            else if (prev != slots.end())
                diag.error(S->loc, M("ya existe un dato '") + S->name + M("' (en la arena '") + prev->second->arena->name + "')",
                           M("los nombres de datos son únicos en todo el programa"));
            if (!clash) slots[S->name] = S.get();  // si choca, el nombre sigue siendo del programa
            TypeAnn ann = S->ann;
            ann.soa = false;
            S->ty = resolve(ann);
            if (S->ann.soa && !S->ty.err()) {
                if (S->ty.k != TK::Slice || S->ty.e1 != TK::Struct || isMap(S->ty) || !soaLeaves(S->ty.s))
                    diag.error(S->ann.loc, M("soa necesita un slice de structs cuyos campos sean números o bool"),
                               M("por ejemplo: type P { pos: Vec2, masa: float } y data Ps: soa []P = []"));
                else
                    S->soa = true;
            }
            if (S->ty.k == TK::RawPtr) {
                diag.error(S->ann.loc, M("un dato no puede ser un puntero"), M("los punteros solo viven en variables y parámetros"));
                S->ty = ERR;
            }
            noFallible(S->ty, S->ann, M("un dato"));
            if (S->ty.fallible) S->ty = ERR;
            S->id = (int)P.slots.size();
            P.slots.push_back(S.get());
        }
    }
    for (auto& F : P.fns) {
        std::string plain = F->name.substr(own("", F->loc).size());
        // En un módulo sí se puede (path.join): desde afuera se llama con prefijo, y
        // dentro del módulo el nombre sin prefijo sigue siendo la función incluida.
        if (BUILTINS.count(plain) && F->name == plain && !F->isExtern)
            diag.error(F->loc, "'" + F->name + M("' ya es una función de la biblioteca estándar"), M("elige otro nombre"));
        else if (structs.count(F->name))
            diag.error(F->loc, "'" + F->name + M("' ya es un tipo"), M("elige otro nombre para la función"));
        else if (fns.count(F->name))
            diag.error(F->loc, (fns[F->name]->isConst ? M("ya existe una constante llamada '") : M("ya existe una función llamada '")) +
                                   F->name + "'");
        std::string sym = F->cname.empty() ? F->name : F->cname;
        if (F->isExtern && (sym.rfind("duna_", 0) == 0 || sym == "main"))
            diag.error(F->loc, "'" + F->name + M("' está reservado por el runtime de Duna"));
        if (F->isConst)
            for (Slot* s : P.slots)
                if (s->name == F->name) diag.error(F->loc, M("ya existe un dato llamado '") + F->name + "'", M("elige otro nombre para la constante"));
        fns[F->name] = F.get();
        if (F->isGeneric()) {
            // Plantilla: los tipos se resuelven en cada versión. Cada tipo genérico
            // tiene que aparecer en un parámetro que no sea función, para deducirlo.
            std::set<std::string> tseen;
            for (auto& tp : F->typeParams) {
                if (!tseen.insert(tp).second) diag.error(F->loc, M("el tipo genérico '") + tp + M("' está repetido"));
                else if (structs.count(tp) || SCALARS.count(tp))
                    diag.error(F->loc, "'" + tp + M("' ya es un tipo"), M("los tipos genéricos suelen llamarse T, U..."));
                bool used = false;
                for (auto& p : F->params)
                    if (mentions(p.ann, [&](const std::string& n) { return n == tp; })) used = true;
                if (!used)
                    diag.error(F->loc, M("el tipo genérico '") + tp + M("' de '") + F->name + M("' no aparece en ningún parámetro"),
                               M("se deduce de los argumentos: usa ") + tp + M(" o []") + tp + M(" en un parámetro que no sea función"));
            }
            continue;
        }
        declareParams(F.get());
    }
    for (size_t i = 0; i < P.procs.size(); i++) {
        Process* pr = P.procs[i].get();
        if (procs.count(pr->name)) diag.error(pr->loc, M("ya existe un proceso llamado '") + pr->name + "'");
        procs[pr->name] = pr;
        pr->declIdx = (int)i;
    }

    // Valores iniciales de los datos
    for (Slot* s : P.slots) {
        if (!s->init) {
            if (!s->ty.err() && !s->arena->isSystem)
                diag.error(s->loc, M("el dato '") + s->name + M("' necesita un valor inicial"),
                           M("por ejemplo: data ") + s->name + ": " + typeName(s->ty) + " = " + zeroText(s->ty));
            continue;
        }
        pushCtx(CtxK::DataInit);
        Type t = ex(s->init.get(), &s->ty);
        if (!assignable(t, s->ty))
            diag.error(s->init->loc, "'" + s->name + M("' es ") + typeName(s->ty) + M(", pero su valor inicial es ") +
                                         typeName(t));
        ctxs.pop_back();
    }

    for (auto& F : P.fns) checkFn(F.get());
    for (auto& pr : P.procs) checkProcess(pr.get());
    // Un proceso que llama (también de forma indirecta) a una fn con unsafe o extern
    // corre solo, como si tuviera el unsafe adentro: el código de C no se llama desde
    // dos hilos a la vez. Un proceso de fondo no puede llamarla.
    {
        std::map<const FnDecl*, int> estado;  // 0 sin ver, 1 viendo, 2 no usa, 3 usa
        std::function<bool(const FnDecl*)> usaC;
        std::function<const FnDecl*(const Expr*)> buscar = [&](const Expr* e) -> const FnDecl* {
            if (!e) return nullptr;
            if (e->k == EK::Block && e->isUnsafe) return nullptr;  // lo marca quien lo contiene
            if (e->fn && usaC(e->fn)) return e->fn;
            for (auto& x : e->a)
                if (auto f = buscar(x.get())) return f;
            for (auto& s : e->stmts) {
                if (auto f = buscar(s->e.get())) return f;
                if (auto f = buscar(s->target.get())) return f;
            }
            for (auto& pt : e->pats)
                if (auto f = buscar(pt.lit.get())) return f;
            return nullptr;
        };
        std::function<bool(const Expr*)> tieneUnsafe = [&](const Expr* e) {
            if (!e) return false;
            if (e->k == EK::Block && e->isUnsafe) return true;
            for (auto& x : e->a)
                if (tieneUnsafe(x.get())) return true;
            for (auto& s : e->stmts)
                if (tieneUnsafe(s->e.get()) || tieneUnsafe(s->target.get())) return true;
            return false;
        };
        usaC = [&](const FnDecl* f) {
            int& st = estado[f];
            if (st == 1) return false;  // recursión: lo decide la primera llamada
            if (st >= 2) return st == 3;
            st = 1;
            bool usa = f->isExtern || tieneUnsafe(f->body.get()) || buscar(f->body.get()) != nullptr;
            estado[f] = usa ? 3 : 2;
            return usa;
        };
        for (auto& pr : P.procs) {
            const FnDecl* f = buscar(pr->body.get());
            for (auto& tr : pr->triggers)
                if (!f) f = buscar(tr.cond.get());
            if (!f) continue;
            std::string nombre = f->genericOf ? f->genericOf->name : f->name;
            if (pr->background)
                diag.error(pr->bgLoc, M("un proceso de fondo no puede llamar a '") + nombre + M("', que usa unsafe"),
                           M("no se puede saber qué toca el código de C desde otro hilo"));
            else if (pr->exclusive.empty())
                pr->exclusive = M("llama a '") + nombre + M("', que usa unsafe");
        }
    }
    checkBackground();

    if (P.init) {
        pushCtx(CtxK::Init);
        ex(P.init.get());
        ctxs.pop_back();
    } else if (!P.testMode && P.tests.empty()) {
        diag.warning(Loc{}, M("no hay bloque init: el programa no hará nada"),
                     M("agrega init { load MiArena  start miProceso }"));
    }
    // Los tests: como init, pero sin procesos y con assert.
    std::set<std::string> testNames;
    for (auto& t : P.tests) {
        if (!testNames.insert(t.name).second) diag.error(t.loc, M("ya hay un test llamado \"") + t.name + "\"");
        pushCtx(CtxK::Init);
        inTest = true;
        ex(t.body.get());
        inTest = false;
        ctxs.pop_back();
    }

    // Las versiones de las fn genéricas se generan como cualquier otra fn.
    for (auto& f : instances) P.fns.push_back(std::move(f));
    instances.clear();
    for (auto& s : structInsts) P.structs.push_back(std::move(s));
    structInsts.clear();
    inlineCycles();
    constCycles();

    graph();

    // Linea y Tecla leen la misma entrada estándar de formas distintas.
    {
        Slot *linea = P.arenas.back()->slots[1].get(), *tecla = P.arenas.back()->slots[3].get();
        Process *usaL = nullptr, *usaT = nullptr;
        for (auto& pr : P.procs) {
            if (pr->readable.count(linea) && !usaL) usaL = pr.get();
            if (pr->readable.count(tecla) && !usaT) usaT = pr.get();
        }
        if (usaL && usaT && linea->arena->isSystem && tecla->arena->isSystem)
            diag.error(usaT->loc, M("un programa no puede leer Line y Key a la vez"),
                       M("Line lee la entrada línea por línea; Key, tecla por tecla ('") + usaL->name + M("' usa Line)"));
    }

    if (P.init && !P.testMode)
        for (auto& pr : P.procs) {
            if (!pr->started) {
                diag.warning(pr->loc, M("el proceso '") + pr->name + M("' nunca se inicia"),
                             hidden(pr.get(), P.initLoc)
                                 ? M("es private: arráncalo con start desde un proceso de su módulo, o quita private")
                                 : M("agrega 'start ") + pr->name + M("' en el bloque init"));
                continue;
            }
            // Un proceso solo corre con sus arenas cargadas: si una nunca se carga, nunca corre.
            std::set<Arena*> used;
            for (auto* S : {&pr->readable, &pr->writable})
                for (Slot* s : *S) used.insert(s->arena);
            for (Arena* a : used)
                if (!loadedSomewhere.count(a))
                    diag.error(pr->loc, M("el proceso '") + pr->name + M("' usa datos de la arena '") + a->name +
                                            M("', pero esa arena nunca se carga, así que el proceso nunca correría"),
                               M("agrega 'load ") + a->name + M("' en el bloque init"));
        }
}

}  // namespace

void analyze(Program& P) {
    Sema s(P);
    s.run();
}
