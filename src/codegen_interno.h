// Por dentro de la generación de código: lo que comparten codegen.cpp,
// codegen_expr.cpp, codegen_tuberias.cpp y codegen_builtin.cpp. La interfaz de
// afuera es codegen.h.
#pragma once

#include "codegen.h"
#include "sema.h"

#include <filesystem>
#include <tuple>

#include <cstring>
#include <algorithm>
#include <functional>
#include <set>


// El nombre de una declaración sin el prefijo de su módulo (geo.Puntos → Puntos):
// así lo escriben los archivos de unload, que no dependen del nombre del módulo.
inline std::string bare(const std::string& n) {
    size_t p = n.rfind('.');
    return p == std::string::npos ? n : n.substr(p + 1);
}


namespace cg_i {


struct Val {
    std::string r;  // referencia LLVM: %t3, 42, true, 0x..., zeroinitializer
    Type ty;
    bool ref = false;  // r es un puntero a la variable (var), no el valor
};

inline const Type T_INT = Type::of(TK::Int);
inline const Type T_BOOL = Type::of(TK::Bool);
inline const Type T_PTR = Type::of(TK::Ptr);
inline const Type T_STR = Type::of(TK::Str);
inline const Type T_FLOAT = Type::of(TK::Float);

inline std::string lty(const Type& t) {
    if (t.fallible) return "{ " + lty(t.base()) + ", ptr }";
    switch (t.k) {
        case TK::Int: return "i64";
        case TK::Float: return "double";
        case TK::I32: return "i32";
        case TK::U8: return "i8";
        case TK::F32: return "float";
        case TK::Bool: return "i1";
        case TK::Struct:  // una variante lleva el nombre de su enum: Opcion[int].Algo y Opcion[float].Algo son distintas
            return "%\"struct." + (t.s->parent ? t.s->parent->name + "::" : std::string()) + t.s->name + "\"";
        case TK::Enum: return "%\"enum." + t.s->name + "\"";
        case TK::Slice:
        case TK::Str: return "{ ptr, i64 }";
        case TK::Ptr:
        case TK::RawPtr: return "ptr";
        default: return "void";
    }
}

inline std::string fconst(double d) {
    uint64_t b;
    memcpy(&b, &d, 8);
    char buf[32];
    snprintf(buf, sizeof buf, "0x%016llX", (unsigned long long)b);
    return buf;
}

// Nombre global entre comillas: admite identificadores con acentos o ñ.
inline std::string g(const std::string& prefix, const std::string& name) { return "@\"" + prefix + name + "\""; }

// Sufijo de los intrínsecos de LLVM: llvm.smax.i32, llvm.sqrt.f32...
inline std::string isuf(const Type& t) {
    switch (t.k) {
        case TK::I32: return "i32";
        case TK::U8: return "i8";
        case TK::F32: return "f32";
        case TK::Float: return "f64";
        default: return "i64";
    }
}

inline Val zeroOf(const Type& t) {
    switch (t.k) {
        case TK::Int:
        case TK::I32:
        case TK::U8: return {"0", t};
        case TK::Float:
        case TK::F32: return {fconst(0), t};
        case TK::Bool: return {"false", t};
        case TK::RawPtr: return {"null", t};
        default: return {"zeroinitializer", t};
    }
}

using Body = std::function<void(std::vector<Val>&, const std::string& cont)>;
using Bound = std::function<void(const Val& n)>;

std::string desc(const Type& t);

class CG {
public:
    CG(Program& p) : P(p) {}
    void enableDebug() {
        debug = true;
        metaAdd("");  // !0: la unidad de compilación (se completa al final)
        metaAdd("!{i32 2, !\"Debug Info Version\", i32 3}");
        metaAdd("!DISubroutineType(types: !{})");
        metaAdd("!{i32 7, !\"Dwarf Version\", i32 5}");
    }
    std::string run(const std::string& src);

private:
    Program& P;
    std::string globals, funcs;
    std::string body, allocas, curBlk;
    int tmpN = 0, blkN = 0, strN = 0;
    int unsafeDepth = 0;  // dentro de unsafe { } no se comprueban rangos ni divisiones
    std::map<std::string, std::string> strCache;
    std::vector<std::map<std::string, Val>> scopes;
    // Parámetros función de las fn expandidas en línea: a qué función se refieren y
    // en qué entorno (variables y parámetros función) se escribió esa función.
    struct Binding;
    using BindMap = std::map<std::string, std::shared_ptr<Binding>>;
    struct Binding {
        Expr* f;
        std::vector<std::map<std::string, Val>> scopes;
        BindMap binds;
    };
    BindMap binds;
    static bool parSafe(Expr* e, const BindMap& binds);
    Val applyBinding(const Binding& b, std::vector<Val> args) {
        if (b.f->k != EK::Lambda) return callFn(b.f->fn, args);
        auto savedScopes = std::move(scopes);
        auto savedBinds = std::move(binds);
        scopes = b.scopes;
        binds = b.binds;
        Val v = apply(b.f, args);
        scopes = std::move(savedScopes);
        binds = std::move(savedBinds);
        return v;
    }
    // Expansiones en curso de fn que se llaman a sí mismas en posición de cola: sus
    // parámetros viven en variables y la llamada de cola vuelve al principio.
    struct InlineLoop {
        FnDecl* fd;
        std::vector<std::string> slots;  // uno por parámetro ("" para los parámetros función)
        std::string start;
    };
    std::vector<InlineLoop> inlineLoops;
    std::set<std::string> externsDeclared;
    Val inlineTailCall(Expr* e) {
        FnDecl* fd = e->fn;
        std::vector<Val> args(e->a.size());
        for (size_t i = 0; i < e->a.size(); i++)  // todos antes de guardar: leen los parámetros actuales
            if (!fd->params[i].isFn) args[i] = coerce(expr(e->a[i].get()), fd->params[i].ty);
        // Después de los argumentos: evaluarlos puede expandir otros bucles (y mover el vector).
        const InlineLoop& L = inlineLoops.back();
        for (size_t i = 0; i < e->a.size(); i++)
            if (!fd->params[i].isFn) emit("store " + lty(fd->params[i].ty) + " " + args[i].r + ", ptr " + L.slots[i]);
        br(L.start);
        label(blk("tras_cola"));  // bloque inalcanzable: el valor no se usa
        return fd->ret.isVoid() ? Val{"", fd->ret} : Val{"poison", fd->ret};
    }
    Val inlineCall(Expr* e) {
        FnDecl* fd = e->fn;
        std::map<std::string, Val> params;
        BindMap nb;
        InlineLoop loop{fd, std::vector<std::string>(e->a.size()), ""};
        for (size_t i = 0; i < e->a.size(); i++) {
            Expr* a = e->a[i].get();
            if (!fd->params[i].isFn) {
                Val v = coerce(expr(a), fd->params[i].ty);
                if (fd->loops) {
                    std::string slot = reservaLocal(lty(fd->params[i].ty));
                    emit("store " + lty(v.ty) + " " + v.r + ", ptr " + slot);
                    loop.slots[i] = slot;
                    v = Val{slot, fd->params[i].ty, true};
                }
                params[fd->params[i].name] = v;
                continue;
            }
            if (a->k == EK::Name && !a->fn && binds.count(a->s)) nb[fd->params[i].name] = binds[a->s];  // reenvío
            else nb[fd->params[i].name] = std::make_shared<Binding>(Binding{a, scopes, binds});
        }
        auto savedScopes = std::move(scopes);
        auto savedBinds = std::move(binds);
        scopes = {params};
        binds = nb;
        if (fd->loops) {
            loop.start = blk("bucle_expandido");
            br(loop.start);
            label(loop.start);
            inlineLoops.push_back(loop);
        }
        Val v = coerce(expr(fd->body.get()), fd->ret);
        if (fd->loops) inlineLoops.pop_back();
        scopes = std::move(savedScopes);
        binds = std::move(savedBinds);
        return v;
    }
    int errN = 0;

    // Contexto de la función que se está generando.
    FnDecl* curFn = nullptr;      // función fn (try y error devuelven el error)
    Process* curProc = nullptr;   // cuerpo de un proceso (escribe en copias locales)
    struct Work {
        std::string val, dirty;   // allocas: valor local y "se escribió"
        bool direct = false;      // se asigna una sola vez: tubería directo al buffer de trabajo
        std::string appendFrom;   // slice: desde dónde se agregó en el lugar (-1: no se agregó así)
    };
    std::map<Slot*, Work> work;
    // Proceso de fondo: los datos que lee están en el registro copiado al lanzarlo.
    std::map<Slot*, std::string> bgSnap;

    std::string t() { return "%t" + std::to_string(tmpN++); }
    std::string blk(const char* hint) { return std::string(hint) + std::to_string(blkN++); }
    void emit(const std::string& s) {
        body += "  " + s;
        if (dbgSP >= 0 && dbgLoc.line > 0) body += ", !dbg !" + std::to_string(dbgLocId());
        body += "\n";
    }

    // Información de depuración (DWARF, con -g): un DISubprogram por fn, proceso e
    // init, y la línea de origen en cada instrucción.
    bool debug = false;
    int dbgSP = -1;  // metadato del subprograma actual (-1: sin información)
    int dbgFileIdx = 0;
    Loc dbgLoc;
    std::vector<std::string> meta;  // metadatos numerados: !i = meta[i]
    std::map<int, int> dbgFiles;
    std::map<std::tuple<int, int, int>, int> dbgLocs;
    int metaAdd(const std::string& m) {
        meta.push_back(m);
        return (int)meta.size() - 1;
    }
    static std::string quoted(const std::string& s) {
        std::string r = "\"";
        for (unsigned char c : s) {
            if (c == '"' || c == '\\' || c < 32) {
                char b[4];
                snprintf(b, sizeof b, "\\%02X", c);
                r += b;
            } else {
                r += (char)c;
            }
        }
        return r + "\"";
    }
    int dbgFile(int f) {
        auto it = dbgFiles.find(f);
        if (it != dbgFiles.end()) return it->second;
        std::string path = f < (int)diag.files.size() ? diag.files[f] : "?";
        std::error_code ec;
        std::filesystem::path abs = std::filesystem::absolute(path, ec);
        if (ec) abs = path;
        return dbgFiles[f] = metaAdd("!DIFile(filename: " + quoted(abs.filename().string()) +
                                     ", directory: " + quoted(abs.parent_path().string()) + ")");
    }
    int dbgLocId() {
        auto key = std::make_tuple(dbgSP, dbgLoc.line, dbgLoc.col);
        auto it = dbgLocs.find(key);
        if (it != dbgLocs.end()) return it->second;
        return dbgLocs[key] = metaAdd("!DILocation(line: " + std::to_string(dbgLoc.line) + ", column: " +
                                      std::to_string(dbgLoc.col) + ", scope: !" + std::to_string(dbgSP) + ")");
    }
    void dbgBegin(const std::string& name, const std::string& linkage, Loc l) {
        if (!debug) return;
        int f = dbgFile(l.file);
        dbgFileIdx = l.file;
        dbgLoc = l;
        std::string line = std::to_string(l.line);
        dbgSP = metaAdd("distinct !DISubprogram(name: " + quoted(name) + ", linkageName: " + quoted(linkage) +
                        ", scope: !" + std::to_string(f) + ", file: !" + std::to_string(f) + ", line: " + line +
                        ", type: !2, scopeLine: " + line +
                        ", spFlags: DISPFlagDefinition | DISPFlagOptimized, unit: !0)");
    }
    void dbgAt(Loc l) {
        if (dbgSP >= 0 && l.line > 0 && l.file == dbgFileIdx) dbgLoc = l;
    }
    void label(const std::string& b) {
        body += b + ":\n";
        curBlk = b;
    }
    void br(const std::string& b) { emit("br label %" + b); }
    void condBr(const std::string& c, const std::string& a, const std::string& b) {
        emit("br i1 " + c + ", label %" + a + ", label %" + b);
    }
    // xs + [a, b]: el literal de la derecha va en la pila, no en la memoria temporal.
    // Así xs sigue siendo lo último reservado y duna_slice_concat puede agrandarlo en
    // su lugar (un fold con acc + [x] queda lineal). La copia lo saca de la pila.
    bool literalEnPila = false;

    // m with [...] que un fold puede hacer en su lugar (ver foldEnLugar): para cada
    // uno, las variables con el buffer del fold y su capacidad.
    std::map<const Expr*, std::string> withEnLugar;    // m with [...] en un fold en su lugar → su estado
    std::map<const Expr*, std::string> lecturaEnLugar;  // m[k] y contains(m, k) ahí mismo → su estado
    std::set<const Expr*> withSliceEnLugar;             // acc with [i: x] de un slice que el fold ya copió

    std::string reservaLocal(const std::string& ty) {
        std::string r = "%v" + std::to_string(tmpN++);
        allocas += "  " + r + " = alloca " + ty + "\n";
        return r;
    }
    void beginFn() {
        body.clear();
        allocas.clear();
        curBlk = "entry";
        scopes.clear();
        scopes.emplace_back();
        unsafeDepth = 0;
        curFn = nullptr;
        curProc = nullptr;
        work.clear();
        bgSnap.clear();
        dbgSP = -1;
        dbgLoc = Loc{};
    }
    void endFn(const std::string& header) {
        funcs += header + (dbgSP >= 0 ? " !dbg !" + std::to_string(dbgSP) : "") + " {\nentry:\n" + allocas + body + "}\n\n";
        dbgSP = -1;
    }

    // ---- Tipos recursivos (Nodo { hijos: []Nodo }, un enum con []Json): sus recorridos
    // (imprimir, comparar, copiar a una arena) no se pueden expandir en línea, porque no
    // terminarían. Cada uno va en una función aparte, una por operación y tipo, que
    // expande un nivel en línea y se llama a sí misma donde el tipo se repite.
    std::map<std::pair<std::string, const StructDecl*>, std::string> recFns;
    const StructDecl* recInline = nullptr;  // el nivel que la función aparte expande en línea
    int recN = 0;
    // ¿Hay que llamar a la función aparte para un valor de tipo t? (Dentro de ella, el
    // primer nivel va en línea.)
    bool recCall(const Type& t) {
        if (!recursive(t)) return false;
        if (recInline == t.s) {
            recInline = nullptr;
            return false;
        }
        return true;
    }
    // La función de la operación opn para el tipo t: la genera la primera vez, con
    // params (registro, tipo LLVM) y el cuerpo que emite gen. Devuelve su nombre.
    std::string recFn(const std::string& opn, const Type& t, const std::string& ret,
                      const std::vector<std::pair<std::string, std::string>>& params, const std::function<void()>& gen) {
        auto key = std::make_pair(opn, t.s);
        if (auto it = recFns.find(key); it != recFns.end()) return it->second;
        std::string name = "@\"rec." + opn + "." + std::to_string(recN++) + "\"";
        recFns[key] = name;  // antes de generarla: el cuerpo se llama a sí mismo
        auto sBody = std::move(body), sAllocas = std::move(allocas), sBlk = curBlk;
        auto sScopes = std::move(scopes);
        auto sWork = std::move(work);
        auto sSnap = std::move(bgSnap);
        auto sBinds = std::move(binds);
        auto sLoops = std::move(inlineLoops);
        int sUnsafe = unsafeDepth, sSP = dbgSP, sFileIdx = dbgFileIdx;
        FnDecl* sFn = curFn;
        Process* sProc = curProc;
        Loc sLoc = dbgLoc;
        const StructDecl* sRec = recInline;
        beginFn();
        binds.clear();
        inlineLoops.clear();
        recInline = t.s;
        gen();
        std::string ps;
        for (size_t i = 0; i < params.size(); i++) ps += (i ? ", " : "") + params[i].second + " " + params[i].first;
        endFn("define internal " + ret + " " + name + "(" + ps + ")");
        body = std::move(sBody);
        allocas = std::move(sAllocas);
        curBlk = sBlk;
        scopes = std::move(sScopes);
        work = std::move(sWork);
        bgSnap = std::move(sSnap);
        binds = std::move(sBinds);
        inlineLoops = std::move(sLoops);
        unsafeDepth = sUnsafe;
        dbgSP = sSP;
        dbgFileIdx = sFileIdx;
        dbgLoc = sLoc;
        curFn = sFn;
        curProc = sProc;
        recInline = sRec;
        return name;
    }

    std::string str(const std::string& s);
    Val op(const std::string& ins, const Type& ty) {
        std::string r = t();
        emit(r + " = " + ins);
        return {r, ty};
    }
    Val intV(int64_t v) { return {std::to_string(v), T_INT}; }
    Val extract(const Val& s, int idx) {
        Type ft = s.ty.k == TK::Struct ? s.ty.s->fields[idx].ty : (idx == 0 ? T_PTR : T_INT);
        return op("extractvalue " + lty(s.ty) + " " + s.r + ", " + std::to_string(idx), ft);
    }
    Val insert(const Val& agg, const Val& v, int idx) {
        return op("insertvalue " + lty(agg.ty) + " " + agg.r + ", " + lty(v.ty) + " " + v.r + ", " +
                      std::to_string(idx),
                  agg.ty);
    }
    Val makeSlice(const std::string& ptr, const std::string& len, const Type& elem) {
        Val s{"poison", Type::sliceOf(elem)};
        s = insert(s, {ptr, T_PTR}, 0);
        return insert(s, {len, T_INT}, 1);
    }
    Val elemPtr(const Type& et, const std::string& base, const std::string& idx) {
        return op("getelementptr " + lty(et) + ", ptr " + base + ", i64 " + idx, T_PTR);
    }
    // Diccionarios: los argumentos comunes de duna_map_* y la clave en memoria.
    std::string mapArgs(const Val& m) {
        Val p = extract(m, 0), n = extract(m, 1);
        return "ptr " + p.r + ", i64 " + n.r + ", i64 " + std::to_string(sizeOf(m.ty.elem(0))) + ", " +
               keyDesc(m.ty.s);
    }
    // La descripción de la clave de las entradas de un diccionario (i, s o una tupla),
    // con la que el runtime las compara.
    std::string keyDesc(const StructDecl* entry) { return "ptr " + str(desc(entry->fields[0].ty)); }
    std::string keyPtr(const Val& k) {
        std::string o = reservaLocal(lty(k.ty));
        emit("store " + lty(k.ty) + " " + k.r + ", ptr " + o);
        return o;
    }
    void panicIf(const std::string& cond, const std::string& call) {
        std::string bad = blk("panic"), ok = blk("ok");
        condBr(cond, bad, ok);
        label(bad);
        emit(call);
        emit("unreachable");
        label(ok);
    }

    Val expr(Expr* e) {
        Loc saved = dbgLoc;
        dbgAt(e->loc);
        Val v = expr0(e);
        dbgLoc = saved;
        return v;
    }
    Val expr0(Expr* e);
    Val name(Expr* e);
    Val binary(Expr* e);
    Val arith(const std::string& o, const Val& l, const Val& r, int line);
    Val neg(const Val& v);
    Val equal(const Val& a, const Val& b);
    Val block(Expr* e);
    Val ifE(Expr* e);
    Val matchE(Expr* e);
    // Enums: crear una variante, leer la etiqueta y los datos de la variante activa.
    std::string enumMem(const Val& v) {
        std::string m = reservaLocal(lty(v.ty));
        emit("store " + lty(v.ty) + " " + v.r + ", ptr " + m);
        return m;
    }
    Val enumTag(const std::string& m, const Type& et) {
        Val p = op("getelementptr " + lty(et) + ", ptr " + m + ", i32 0, i32 0", T_PTR);
        return op("load i64, ptr " + p.r, T_INT);
    }
    Val enumData(const std::string& m, const Type& et, const StructDecl* v) {
        Val p = op("getelementptr " + lty(et) + ", ptr " + m + ", i32 0, i32 1", T_PTR);
        Type vt = Type::structOf(v);
        return op("load " + lty(vt) + ", ptr " + p.r, vt);
    }
    Val makeVariant(const StructDecl* v, const Val& data) {
        Type et = Type::enumOf(v->parent);
        std::string m = reservaLocal(lty(et));
        emit("store " + lty(et) + " zeroinitializer, ptr " + m);
        Val tp = op("getelementptr " + lty(et) + ", ptr " + m + ", i32 0, i32 0", T_PTR);
        emit("store i64 " + std::to_string(v->tag) + ", ptr " + tp.r);
        Val dp = op("getelementptr " + lty(et) + ", ptr " + m + ", i32 0, i32 1", T_PTR);
        emit("store " + lty(data.ty) + " " + data.r + ", ptr " + dp.r);
        return op("load " + lty(et) + ", ptr " + m, et);
    }
    // Aplica f a los datos de la variante activa (solo a las que tienen strings).
    // Con bytes, f devuelve un i64 y se devuelve ese número (0 si no aplica); si no,
    // f devuelve los datos cambiados y se devuelve el enum con ellos.
    Val eachVariant(const Val& v, const std::function<Val(const Val&)>& f, bool bytes) {
        std::string m = enumMem(v);
        std::string acc = reservaLocal("i64");
        emit("store i64 0, ptr " + acc);
        Val tag = enumTag(m, v.ty);
        for (auto& var : v.ty.s->variants) {
            if (!hasStr(Type::structOf(var.get()))) continue;
            std::string yes = blk("variante"), no = blk("otra");
            Val c = op("icmp eq i64 " + tag.r + ", " + std::to_string(var->tag), T_BOOL);
            condBr(c.r, yes, no);
            label(yes);
            Val r = f(enumData(m, v.ty, var.get()));
            if (bytes) {
                emit("store i64 " + r.r + ", ptr " + acc);
            } else {
                Val dp = op("getelementptr " + lty(v.ty) + ", ptr " + m + ", i32 0, i32 1", T_PTR);
                emit("store " + lty(r.ty) + " " + r.r + ", ptr " + dp.r);
            }
            br(no);
            label(no);
        }
        if (bytes) return op("load i64, ptr " + acc, T_INT);
        return op("load " + lty(v.ty) + ", ptr " + m, v.ty);
    }
    Val call(Expr* e);
    Val builtin(Expr* e);
    Val apply(Expr* f, std::vector<Val> args);
    Val callFn(FnDecl* f, const std::vector<Val>& args);
    // Una constante slice o diccionario se calcula una vez (al empezar el programa) y
    // se guarda en memoria fija: cada uso lee esa copia en vez de rearmarla.
    static bool constFija(const FnDecl* f) { return f->isConst && f->ret.k == TK::Slice; }
    void genConstFija(FnDecl* f);
    void initConstsFijas();
    Val collect(Expr* e);
    Val reduce(Expr* src, const Val& init, const std::function<Val(const Val& acc, std::vector<Val>& el)>& step);
    bool foldEnLugar(Expr* f, std::set<const Expr*>& withs, std::set<const Expr*>* lecturas = nullptr);
    void stream(Expr* s, const Bound& onBound, const Body& body);
    void loop(const Val& lo, const Val& hi, const std::function<std::vector<Val>(const Val&)>& gen, const Body& b);
    void stmt(Stmt* s) {
        dbgAt(s->loc);
        stmt0(s);
    }
    void stmt0(Stmt* s);
    void printVal(const Val& v, bool quoted = false);
    Val convert(const Val& v, const Type& to);
    int parN = 0;
    Val parallelMap(Expr* e, Slot* s, bool soaOut = false);
    void parallelFor(const std::vector<Val>& extra, const Val& n, const std::function<void(const std::vector<Val>&)>& cuerpo,
                     int flags = 0);
    static bool pesado(const Expr* e, const BindMap& binds);
    Val parallelReduce(Expr* e, const std::string& n, const Type& T, const Val* init = nullptr);
    int parDepth = 0;  // > 0 mientras se genera una función de tramo
    std::vector<std::string> tailParams;
    std::string tailStart;
    // Bucle de cola que libera la memoria temporal de cada vuelta (ver duna_scratch_keep):
    // la marca, y por cada parámetro texto o slice, su variable y los bytes por elemento.
    std::string tailMarca;
    std::vector<std::pair<std::string, int>> tailGuardar;
    static void markTail(Expr* e) {
        if (!e) return;
        if (e->k == EK::Call) e->tail = true;
        if (e->k == EK::If && e->hasValue) {
            markTail(e->a[1].get());
            if (e->a.size() > 2) markTail(e->a[2].get());
        }
        if (e->k == EK::Block && e->hasValue && !e->stmts.empty()) markTail(e->stmts.back()->e.get());
    }
    void genLoad(Arena* a, bool fromFile);
    Val strLit(const std::string& s) {
        return {"{ ptr " + str(s) + ", i64 " + std::to_string(s.size()) + " }", T_STR};
    }
    std::string strArgs(const Val& s) {
        Val p = extract(s, 0), n = extract(s, 1);
        return "ptr " + p.r + ", i64 " + n.r;
    }
    // Llama a una función del runtime que deja su resultado en *out.
    Val outCall(const std::string& fn, const std::string& args, const Type& ty) {
        std::string o = reservaLocal(lty(ty));
        emit("call void @" + fn + "(ptr " + o + (args.empty() ? "" : ", " + args) + ")");
        return op("load " + lty(ty) + ", ptr " + o, ty);
    }
    Val strBytes(const Val& v);
    // Eventos de each: un valor se serializa en un registro autocontenido (los
    // punteros a sus strings y elementos se guardan como posiciones relativas al
    // registro) y al sacarlo de la cola se corrigen los punteros.
    Val extraBytes(const Val& v);
    Val serialize(const Val& v, const std::string& cursor, const std::string& base);
    Val fixup(const Val& v, const std::string& base);
    Val relPtr(const std::string& p, const std::string& base) {
        Val a = op("ptrtoint ptr " + p + " to i64", T_INT), b = op("ptrtoint ptr " + base + " to i64", T_INT);
        Val d = op("sub i64 " + a.r + ", " + b.r, T_INT);
        return op("inttoptr i64 " + d.r + " to ptr", T_PTR);
    }
    Val absPtr(const std::string& off, const std::string& base) {
        Val d = op("ptrtoint ptr " + off + " to i64", T_INT);
        return op("getelementptr i8, ptr " + base + ", i64 " + d.r, T_PTR);
    }
    Val bump(const std::string& cursor, const std::string& n, bool align8) {
        Val c = op("load ptr, ptr " + cursor, T_PTR);
        if (align8) {
            Val ci = op("ptrtoint ptr " + c.r + " to i64", T_INT);
            Val a = op("add i64 " + ci.r + ", 7", T_INT);
            Val m = op("and i64 " + a.r + ", -8", T_INT);
            c = op("inttoptr i64 " + m.r + " to ptr", T_PTR);
        }
        Val nx = op("getelementptr i8, ptr " + c.r + ", i64 " + n, T_PTR);
        emit("store ptr " + nx.r + ", ptr " + cursor);
        return c;
    }
    Val relocate(const Val& v, const std::string& cursor);
    Val stringBuiltin(Expr* e);
    Val loadSlot(Slot* s);
    void assignSlot(Slot* s, Expr* value);
    void publish(Slot* s, const Val& v, bool always, const std::string& appendFrom = "");
    // ---- soa []Struct: cada campo escalar (aplanado) en su propia columna. Las
    // columnas van una tras otra, de las de 8 bytes a las de 1 (así quedan alineadas),
    // y cada una tiene tantos elementos como el slice: el elemento i del campo k
    // está en base + n * col_k + i * tam_k.
    struct Leaf {
        std::vector<int> path;
        Type t;
        int size, col;
    };
    std::vector<Leaf> leaves(const Type& st) {
        std::vector<Leaf> out;
        std::function<void(const StructDecl*, std::vector<int>)> walk = [&](const StructDecl* d, std::vector<int> pre) {
            for (size_t i = 0; i < d->fields.size(); i++) {
                std::vector<int> p = pre;
                p.push_back((int)i);
                if (d->fields[i].ty.isStruct()) walk(d->fields[i].ty.s, p);
                else out.push_back({p, d->fields[i].ty, sizeOf(d->fields[i].ty), 0});
            }
        };
        walk(st.s, {});
        std::stable_sort(out.begin(), out.end(), [](const Leaf& a, const Leaf& b) { return a.size > b.size; });
        int c = 0;
        for (auto& l : out) {
            l.col = c;
            c += l.size;
        }
        return out;
    }
    int soaSize(const Type& st) {
        int n = 0;
        for (auto& l : leaves(st)) n += l.size;
        return n;
    }
    static std::string idxs(const std::vector<int>& p) {
        std::string s;
        for (int i : p) s += ", " + std::to_string(i);
        return s;
    }
    Val soaColPtr(const Leaf& l, const std::string& base, const std::string& n, const std::string& i) {
        Val off = op("mul i64 " + n + ", " + std::to_string(l.col), T_INT);
        Val col = op("getelementptr i8, ptr " + base + ", i64 " + off.r, T_PTR);
        return op("getelementptr " + lty(l.t) + ", ptr " + col.r + ", i64 " + i, T_PTR);
    }
    Val soaLoad(const Type& st, const std::string& base, const std::string& n, const std::string& i) {
        Val acc{"zeroinitializer", st};
        for (auto& l : leaves(st)) {
            Val v = op("load " + lty(l.t) + ", ptr " + soaColPtr(l, base, n, i).r, l.t);
            acc = op("insertvalue " + lty(st) + " " + acc.r + ", " + lty(l.t) + " " + v.r + idxs(l.path), st);
        }
        return acc;
    }
    void soaStore(const Val& v, const std::string& base, const std::string& n, const std::string& i) {
        for (auto& l : leaves(v.ty)) {
            Val x = op("extractvalue " + lty(v.ty) + " " + v.r + idxs(l.path), l.t);
            emit("store " + lty(l.t) + " " + x.r + ", ptr " + soaColPtr(l, base, n, i).r);
        }
    }
    // AoS → soa (en la arena temporal) y al revés.
    Val toSoa(const Val& v) {
        Type et = v.ty.elem(0);
        Val p = extract(v, 0), n = extract(v, 1);
        Val bytes = op("mul i64 " + n.r + ", " + std::to_string(soaSize(et)), T_INT);
        Val buf = op("call ptr @duna_alloc_n(i64 0, i64 " + n.r + ", i64 " + std::to_string(soaSize(et)) + ")", T_PTR);
        loop(intV(0), n, [&](const Val& i) { return std::vector<Val>{i}; },
             [&](std::vector<Val>& el, const std::string&) {
                 Val e = op("load " + lty(et) + ", ptr " + elemPtr(et, p.r, el[0].r).r, et);
                 soaStore(e, buf.r, n.r, el[0].r);
             });
        return makeSlice(buf.r, n.r, et);
    }
    Val fromSoa(const Val& v) {
        Type et = v.ty.elem(0);
        Val p = extract(v, 0), n = extract(v, 1);
        Val bytes = op("mul i64 " + n.r + ", " + std::to_string(sizeOf(et)), T_INT);
        Val buf = op("call ptr @duna_alloc_n(i64 0, i64 " + n.r + ", i64 " + std::to_string(sizeOf(et)) + ")", T_PTR);
        loop(intV(0), n, [&](const Val& i) { return std::vector<Val>{i}; },
             [&](std::vector<Val>& el, const std::string&) {
                 Val e = soaLoad(et, p.r, n.r, el[0].r);
                 emit("store " + lty(et) + " " + e.r + ", ptr " + elemPtr(et, buf.r, el[0].r).r);
             });
        return makeSlice(buf.r, n.r, et);
    }
    // Una tubería escrita directamente en columnas (en s, si el proceso lo asigna una
    // sola vez, o en la arena temporal). Si filter deja menos elementos que el
    // máximo, las columnas se acercan al final para que su largo sea el del slice.
    Val collectSoa(Expr* e, Slot* s) {
        if (Val v = parallelMap(e, s, true); !v.ty.isVoid()) return v;
        Type et = e->ty.elem(0);
        int ssz = soaSize(et);
        std::string outLen = reservaLocal("i64"), cap = reservaLocal("i64");
        std::string buf;
        stream(
            e,
            [&](const Val& n) {
                if (s)
                    buf = op("call ptr @duna_slot_reserve(ptr " + g("wbuf.", s->name) + ", ptr " + g("wcap.", s->name) +
                                 ", i64 " + std::to_string(s->arena->id) + ", i64 " + n.r + ", i64 " + std::to_string(ssz) + ")",
                             T_PTR).r;
                else
                    buf = op("call ptr @duna_alloc_n(i64 0, i64 " + n.r + ", i64 " + std::to_string(ssz) + ")",
                             T_PTR).r;
                emit("store i64 0, ptr " + outLen);
                emit("store i64 " + n.r + ", ptr " + cap);
            },
            [&](std::vector<Val>& el, const std::string&) {
                Val l = op("load i64, ptr " + outLen, T_INT);
                Val c = op("load i64, ptr " + cap, T_INT);
                soaStore(el[0], buf, c.r, l.r);
                emit("store i64 " + op("add i64 " + l.r + ", 1", T_INT).r + ", ptr " + outLen);
            });
        Val n = op("load i64, ptr " + outLen, T_INT), c = op("load i64, ptr " + cap, T_INT);
        for (auto& l : leaves(et)) {
            if (l.col == 0) continue;
            Val from = op("getelementptr i8, ptr " + buf + ", i64 " + op("mul i64 " + c.r + ", " + std::to_string(l.col), T_INT).r, T_PTR);
            Val to = op("getelementptr i8, ptr " + buf + ", i64 " + op("mul i64 " + n.r + ", " + std::to_string(l.col), T_INT).r, T_PTR);
            Val bytes = op("mul i64 " + n.r + ", " + std::to_string(l.size), T_INT);
            emit("call void @llvm.memmove.p0.p0.i64(ptr " + to.r + ", ptr " + from.r + ", i64 " + bytes.r + ", i1 false)");
        }
        return makeSlice(buf, n.r, et);
    }
    Val loadSlotRaw(Slot* s);
    void publishValue(Slot* s, const Val& v, bool always) { publish(s, s->soa ? toSoa(v) : v, always); }
    void publishEvent(Slot* s);
    void syncWork(Arena* a, bool reload);
    Val coerce(const Val& v, const Type& to);
    Val errPart(const Val& v) { return op("extractvalue " + lty(v.ty) + " " + v.r + ", 1", T_PTR); }
    Val okPart(const Val& v) { return op("extractvalue " + lty(v.ty) + " " + v.r + ", 0", v.ty.base()); }
    std::string errConst(const std::string& msg, int line);
    void raise(const std::string& errPtr);
    Val collectInto(Expr* e, Slot* s);
    Val minmax(const std::string& n, const Val& a, const Val& b);

    void genFn(FnDecl* f);
    void genProcess(Process* pr);
    void genBackground(Process* pr);
    void genLoad(Arena* a);
    void genTables();
};

}  // namespace cg_i
