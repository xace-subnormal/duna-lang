// Generación de LLVM IR textual.
//
// Modelo de memoria del código generado:
//   - Cada dato (slot) es una variable global con su valor publicado. Un slice es
//     { ptr, i64 } (datos, largo); su buffer vive en la arena del dato, que además
//     guarda un segundo buffer "de trabajo" (wbuf), con sus capacidades.
//   - Un proceso trabaja sobre copias locales de los datos que escribe y los
//     publica todos juntos al terminar. Si falla (error o pánico), no publica nada.
//   - Si un proceso asigna un slice una sola vez desde una tubería, el resultado se
//     escribe directamente en el buffer de trabajo y publicar es intercambiar los
//     dos buffers, sin copiar.
//   - !T es { T, ptr }: el puntero es null si no hay error, o apunta a { mensaje, bytes, línea }.
//   - Un string es { ptr, i64 } (bytes UTF-8, cantidad de bytes). Los intermedios
//     viven en la arena temporal; al publicar un dato que contiene strings, sus bytes
//     se copian a un buffer de texto del dato (también doble: publicado y de trabajo).
//   - Un struct es un tipo con nombre de LLVM (%"struct.Vec2") y se maneja por valor.
//     Los slices de structs guardan los elementos uno tras otro (AoS).
//   - Los slices temporales viven en la arena temporal del hilo, que el runtime
//     vacía después de cada ejecución de un proceso.
//   - Las tuberías (map, filter, zip, range + sum, count, fold, ...) se fusionan en
//     un único bucle: no se crean slices intermedios.
//
// Los valores locales se emiten en SSA; los acumuladores usan alloca en el bloque
// de entrada y LLVM los convierte en registros (mem2reg).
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
static std::string bare(const std::string& n) {
    size_t p = n.rfind('.');
    return p == std::string::npos ? n : n.substr(p + 1);
}


namespace {

struct Val {
    std::string r;  // referencia LLVM: %t3, 42, true, 0x..., zeroinitializer
    Type ty;
    bool ref = false;  // r es un puntero a la variable (var), no el valor
};

const Type T_INT = Type::of(TK::Int);
const Type T_BOOL = Type::of(TK::Bool);
const Type T_PTR = Type::of(TK::Ptr);
const Type T_STR = Type::of(TK::Str);
const Type T_FLOAT = Type::of(TK::Float);

std::string lty(const Type& t) {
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

std::string fconst(double d) {
    uint64_t b;
    memcpy(&b, &d, 8);
    char buf[32];
    snprintf(buf, sizeof buf, "0x%016llX", (unsigned long long)b);
    return buf;
}

// Nombre global entre comillas: admite identificadores con acentos o ñ.
std::string g(const std::string& prefix, const std::string& name) { return "@\"" + prefix + name + "\""; }

// Sufijo de los intrínsecos de LLVM: llvm.smax.i32, llvm.sqrt.f32...
std::string isuf(const Type& t) {
    switch (t.k) {
        case TK::I32: return "i32";
        case TK::U8: return "i8";
        case TK::F32: return "f32";
        case TK::Float: return "f64";
        default: return "i64";
    }
}

Val zeroOf(const Type& t) {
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

static std::string desc(const Type& t);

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
    void parallelFor(const std::vector<Val>& extra, const Val& n, const std::function<void(const std::vector<Val>&)>& cuerpo);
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

std::string CG::str(const std::string& s) {
    auto it = strCache.find(s);
    if (it != strCache.end()) return it->second;
    std::string name = "@.str." + std::to_string(strN++);
    std::string enc;
    for (unsigned char c : s) {
        if (c >= 32 && c < 127 && c != '"' && c != '\\') enc += (char)c;
        else {
            char buf[8];
            snprintf(buf, sizeof buf, "\\%02X", c);
            enc += buf;
        }
    }
    globals += name + " = private unnamed_addr constant [" + std::to_string(s.size() + 1) + " x i8] c\"" + enc +
               "\\00\"\n";
    strCache[s] = name;
    return name;
}

// ---------------------------------------------------------------- datos

// Lectura de un dato: dentro de un proceso, los que escribe se leen de su copia
// local; con on each(Dato), el dato es el valor del evento que se está procesando.
Val CG::loadSlot(Slot* s) {
    Val v = loadSlotRaw(s);
    return s->soa ? fromSoa(v) : v;
}

// El valor tal como está guardado (en un dato soa, las columnas).
Val CG::loadSlotRaw(Slot* s) {
    if (curProc) {
        auto w = work.find(s);
        if (w != work.end()) return op("load " + lty(s->ty) + ", ptr " + w->second.val, s->ty);
        auto b = bgSnap.find(s);
        if (b != bgSnap.end()) return op("load " + lty(s->ty) + ", ptr " + b->second, s->ty);
        if (curProc->eachSlot == s)  // ya corregido en el prólogo del proceso
            return op("load " + lty(s->ty) + ", ptr " + g("each." + curProc->name + ".", s->name), s->ty);
    }
    return op("load " + lty(s->ty) + ", ptr " + g("slot.", s->name), s->ty);
}

void CG::assignSlot(Slot* s, Expr* value) {
    if (!curProc) {  // init y valores iniciales: se publica en el momento
        publishValue(s, expr(value), false);
        return;
    }
    Work& w = work.at(s);
    Val v;
    // Dato = Dato + ys: se agrega en el lugar si se puede (duna_slot_append).
    Expr* L = value->k == EK::Binary && value->s == "+" ? value->a[0].get() : nullptr;
    if (!w.appendFrom.empty() && L && L->k == EK::Name && L->slot == s && value->a[1]->ty.k == TK::Slice) {
        Val cur = op("load " + lty(s->ty) + ", ptr " + w.val, s->ty);
        Val ys = expr(value->a[1].get());
        Val cp = extract(cur, 0), cn = extract(cur, 1), yp = extract(ys, 0), yn = extract(ys, 1);
        std::string o = reservaLocal(lty(s->ty));
        Val from = op("call i64 @duna_slot_append(ptr " + o + ", ptr " + g("slot.", s->name) + ", ptr " + g("cap.", s->name) +
                          ", ptr " + cp.r + ", i64 " + cn.r + ", ptr " + yp.r + ", i64 " + yn.r + ", i64 " +
                          std::to_string(sizeOf(s->ty.elem(0))) + ")",
                      T_INT);
        v = op("load " + lty(s->ty) + ", ptr " + o, s->ty);
        emit("store " + lty(s->ty) + " " + v.r + ", ptr " + w.val);
        emit("store i1 true, ptr " + w.dirty);
        emit("store i64 " + from.r + ", ptr " + w.appendFrom);
        return;
    }
    if (s->soa) v = value->ty.k == TK::Stream ? collectSoa(value, w.direct ? s : nullptr) : toSoa(expr(value));
    else v = w.direct && value->ty.k == TK::Stream ? collectInto(value, s) : expr(value);
    emit("store " + lty(s->ty) + " " + v.r + ", ptr " + w.val);
    emit("store i1 true, ptr " + w.dirty);
    if (!w.appendFrom.empty()) emit("store i64 -1, ptr " + w.appendFrom);
}

// Publica un valor: lo guarda en el dato y avisa a los procesos que dependen de él.
void CG::publish(Slot* s, const Val& v0, bool always, const std::string& appendFrom) {
    std::string gp = g("slot.", s->name);
    std::string id = std::to_string(s->id);
    if (s->ty.k == TK::Slice) {
        Val p = extract(v0, 0), n = extract(v0, 1);
        int esz = s->soa ? soaSize(s->ty.elem(0)) : sizeOf(s->ty.elem(0));
        emit("call void @duna_slot_commit(ptr " + gp + ", ptr " + g("cap.", s->name) + ", ptr " + g("wbuf.", s->name) +
             ", ptr " + g("wcap.", s->name) + ", i64 " + std::to_string(s->arena->id) + ", ptr " + p.r + ", i64 " +
             n.r + ", i64 " + std::to_string(esz) + ")");
        Type et = s->ty.elem(0);
        if (outOfLine(et)) {
            Val cur = op("load { ptr, i64 }, ptr " + gp, s->ty);
            Val ep0 = extract(cur, 0), en = extract(cur, 1);
            auto elems = [&](const Val& i) {
                Val ep = elemPtr(et, ep0.r, i.r);
                return std::vector<Val>{ep, op("load " + lty(et) + ", ptr " + ep.r, et)};
            };
            // Bytes de los strings de los elementos [desde, en).
            auto bytesFrom = [&](const Val& from) {
                std::string acc = reservaLocal("i64");
                emit("store i64 0, ptr " + acc);
                loop(from, en, elems, [&](std::vector<Val>& el, const std::string&) {
                    Val a = op("load i64, ptr " + acc, T_INT);
                    Val b = strBytes(el[1]);
                    emit("store i64 " + op("add i64 " + a.r + ", " + b.r, T_INT).r + ", ptr " + acc);
                });
                return op("load i64, ptr " + acc, T_INT);
            };
            auto relocateFrom = [&](const Val& from, const std::string& cursor) {
                loop(from, en, elems, [&](std::vector<Val>& el, const std::string&) {
                    Val nv = relocate(el[1], cursor);
                    emit("store " + lty(et) + " " + nv.r + ", ptr " + el[0].r);
                });
            };
            std::string full = blk("texto_todo"), done = blk("texto_listo");
            if (!appendFrom.empty()) {
                // Se agregó en el lugar: si los bytes nuevos caben después de los usados
                // en el buffer de texto publicado, se copian solo esos.
                Val af = op("load i64, ptr " + appendFrom, T_INT);
                std::string tail = blk("texto_cola"), fits = blk("texto_cabe");
                condBr(op("icmp sge i64 " + af.r + ", 0", T_BOOL).r, tail, full);
                label(tail);
                Val add = bytesFrom(af);
                Val used = op("load i64, ptr " + g("sused.", s->name), T_INT);
                Val capv = op("load i64, ptr " + g("scap.", s->name), T_INT);
                Val end = op("add i64 " + used.r + ", " + add.r, T_INT);
                condBr(op("icmp sle i64 " + end.r + ", " + capv.r, T_BOOL).r, fits, full);
                label(fits);
                Val base = op("load ptr, ptr " + g("sbuf.", s->name), T_PTR);
                std::string cursor = reservaLocal("ptr");
                emit("store ptr " + op("getelementptr i8, ptr " + base.r + ", i64 " + used.r, T_PTR).r + ", ptr " + cursor);
                relocateFrom(af, cursor);
                emit("store i64 " + end.r + ", ptr " + g("sused.", s->name));
                br(done);
            } else {
                br(full);
            }
            // Todos: copia los bytes de sus strings al buffer de texto de trabajo, apunta
            // los elementos ahí y lo publica.
            label(full);
            Val total = bytesFrom(intV(0));
            Val dst = op("call ptr @duna_slot_reserve(ptr " + g("wsbuf.", s->name) + ", ptr " + g("wscap.", s->name) +
                             ", i64 " + std::to_string(s->arena->id) + ", i64 " + total.r + ", i64 1)",
                         T_PTR);
            std::string cursor = reservaLocal("ptr");
            emit("store ptr " + dst.r + ", ptr " + cursor);
            relocateFrom(intV(0), cursor);
            emit("call void @duna_bufs_swap(ptr " + g("sbuf.", s->name) + ", ptr " + g("scap.", s->name) + ", ptr " +
                 g("wsbuf.", s->name) + ", ptr " + g("wscap.", s->name) + ")");
            emit("store i64 " + total.r + ", ptr " + g("sused.", s->name));
            br(done);
            label(done);
        }
        emit("call void @duna_changed(i64 " + id + ")");
        publishEvent(s);
        return;
    }
    std::string ty = lty(s->ty);
    Val v = v0;
    if (hasStr(s->ty)) {
        // Copia los bytes de sus strings al buffer de texto de trabajo del dato y lo publica.
        Val total = strBytes(v);
        Val dst = op("call ptr @duna_slot_reserve(ptr " + g("wsbuf.", s->name) + ", ptr " + g("wscap.", s->name) +
                         ", i64 " + std::to_string(s->arena->id) + ", i64 " + total.r + ", i64 1)",
                     T_PTR);
        std::string cur = reservaLocal("ptr");
        emit("store ptr " + dst.r + ", ptr " + cur);
        v = relocate(v, cur);
        emit("call void @duna_bufs_swap(ptr " + g("sbuf.", s->name) + ", ptr " + g("scap.", s->name) + ", ptr " +
             g("wsbuf.", s->name) + ", ptr " + g("wscap.", s->name) + ")");
    }
    if (always) {
        emit("store " + ty + " " + v.r + ", ptr " + gp);
        emit("call void @duna_changed(i64 " + id + ")");
    } else {
        // changed solo se activa si el valor realmente cambió.
        Val old = op("load " + ty + ", ptr " + gp, s->ty);
        emit("store " + ty + " " + v.r + ", ptr " + gp);
        Val same = equal(old, v);
        std::string mk = blk("changed"), done = blk("same");
        condBr(same.r, done, mk);
        label(mk);
        emit("call void @duna_changed(i64 " + id + ")");
        br(done);
        label(done);
    }
    publishEvent(s);
}

// each recibe todos los valores publicados, aunque se repitan: el valor recién
// publicado se copia a las colas (como registro autocontenido si tiene punteros).
void CG::publishEvent(Slot* s) {
    if (s->eachSubs.empty()) return;
    std::string gp = g("slot.", s->name), id = std::to_string(s->id), ty = lty(s->ty);
    if (!hasStr(s->ty) && s->ty.k != TK::Slice) {
            emit("call void @duna_publish(i64 " + id + ", ptr " + gp + ", i64 " + std::to_string(sizeOf(s->ty)) + ")");
        } else {
            Val val = op("load " + ty + ", ptr " + gp, s->ty);
            Val extra = extraBytes(val);
            Val total = op("add i64 " + extra.r + ", " + std::to_string(sizeOf(s->ty)), T_INT);
            Val rec = op("call ptr @duna_alloc(i64 0, i64 " + total.r + ")", T_PTR);
            std::string cursor = reservaLocal("ptr");
            Val start = op("getelementptr i8, ptr " + rec.r + ", i64 " + std::to_string(sizeOf(s->ty)), T_PTR);
            emit("store ptr " + start.r + ", ptr " + cursor);
            Val ser = serialize(val, cursor, rec.r);
            emit("store " + ty + " " + ser.r + ", ptr " + rec.r);
            emit("call void @duna_publish(i64 " + id + ", ptr " + rec.r + ", i64 " + total.r + ")");
        }
}

// Bytes que un valor necesita fuera de sí mismo en un registro de evento.
Val CG::extraBytes(const Val& v) {
    if (v.ty.isStr()) return extract(v, 1);
    if (v.ty.isStruct() || v.ty.k == TK::Enum) return strBytes(v);
    if (v.ty.k != TK::Slice) return intV(0);
    Type et = v.ty.elem(0);
    Val p = extract(v, 0), n = extract(v, 1);
    Val elems = op("mul i64 " + n.r + ", " + std::to_string(sizeOf(et)), T_INT);
    Val acc = op("add i64 " + elems.r + ", 8", T_INT);  // margen para alinear los elementos
    if (!outOfLine(et)) return acc;
    std::string a = reservaLocal("i64");
    emit("store i64 " + acc.r + ", ptr " + a);
    loop(intV(0), n,
         [&](const Val& i) {
             Val ep = elemPtr(et, p.r, i.r);
             return std::vector<Val>{op("load " + lty(et) + ", ptr " + ep.r, et)};
         },
         [&](std::vector<Val>& el, const std::string&) {
             Val x = op("load i64, ptr " + a, T_INT);
             Val b = strBytes(el[0]);
             emit("store i64 " + op("add i64 " + x.r + ", " + b.r, T_INT).r + ", ptr " + a);
         });
    return op("load i64, ptr " + a, T_INT);
}

Val CG::serialize(const Val& v, const std::string& cursor, const std::string& base) {
    if (recCall(v.ty)) {
        std::string T = lty(v.ty);
        std::string f = recFn("serializar", v.ty, T, {{"%v", T}, {"%cursor", "ptr"}, {"%base", "ptr"}}, [&] {
            emit("ret " + T + " " + serialize({"%v", v.ty}, "%cursor", "%base").r);
        });
        return op("call " + T + " " + f + "(" + T + " " + v.r + ", ptr " + cursor + ", ptr " + base + ")", v.ty);
    }
    if (v.ty.k == TK::Enum && hasStr(v.ty))
        return eachVariant(v, [&](const Val& d) { return serialize(d, cursor, base); }, false);
    if (v.ty.isStr()) {
        Val p = extract(v, 0), n = extract(v, 1);
        Val dst = bump(cursor, n.r, false);
        emit("call void @llvm.memcpy.p0.p0.i64(ptr " + dst.r + ", ptr " + p.r + ", i64 " + n.r + ", i1 false)");
        return insert(insert({"poison", T_STR}, relPtr(dst.r, base), 0), n, 1);
    }
    if (v.ty.isStruct()) {
        Val acc = v;
        for (size_t i = 0; i < v.ty.s->fields.size(); i++)
            if (outOfLine(v.ty.s->fields[i].ty)) acc = insert(acc, serialize(extract(v, (int)i), cursor, base), (int)i);
        return acc;
    }
    if (v.ty.k != TK::Slice) return v;
    Type et = v.ty.elem(0);
    Val p = extract(v, 0), n = extract(v, 1);
    Val bytes = op("mul i64 " + n.r + ", " + std::to_string(sizeOf(et)), T_INT);
    Val dst = bump(cursor, bytes.r, true);
    emit("call void @llvm.memcpy.p0.p0.i64(ptr " + dst.r + ", ptr " + p.r + ", i64 " + bytes.r + ", i1 false)");
    if (outOfLine(et))
        loop(intV(0), n,
             [&](const Val& i) {
                 Val ep = elemPtr(et, dst.r, i.r);
                 return std::vector<Val>{ep, op("load " + lty(et) + ", ptr " + ep.r, et)};
             },
             [&](std::vector<Val>& el, const std::string&) {
                 emit("store " + lty(et) + " " + serialize(el[1], cursor, base).r + ", ptr " + el[0].r);
             });
    return makeSlice(relPtr(dst.r, base).r, n.r, et);
}

Val CG::fixup(const Val& v, const std::string& base) {
    if (recCall(v.ty)) {
        std::string T = lty(v.ty);
        std::string f = recFn("corregir", v.ty, T, {{"%v", T}, {"%base", "ptr"}}, [&] {
            emit("ret " + T + " " + fixup({"%v", v.ty}, "%base").r);
        });
        return op("call " + T + " " + f + "(" + T + " " + v.r + ", ptr " + base + ")", v.ty);
    }
    if (v.ty.k == TK::Enum && hasStr(v.ty))
        return eachVariant(v, [&](const Val& d) { return fixup(d, base); }, false);
    if (v.ty.isStr()) return insert(v, absPtr(extract(v, 0).r, base), 0);
    if (v.ty.isStruct()) {
        Val acc = v;
        for (size_t i = 0; i < v.ty.s->fields.size(); i++)
            if (outOfLine(v.ty.s->fields[i].ty)) acc = insert(acc, fixup(extract(v, (int)i), base), (int)i);
        return acc;
    }
    if (v.ty.k != TK::Slice) return v;
    Type et = v.ty.elem(0);
    Val p = absPtr(extract(v, 0).r, base), n = extract(v, 1);
    if (outOfLine(et))
        loop(intV(0), n,
             [&](const Val& i) {
                 Val ep = elemPtr(et, p.r, i.r);
                 return std::vector<Val>{ep, op("load " + lty(et) + ", ptr " + ep.r, et)};
             },
             [&](std::vector<Val>& el, const std::string&) {
                 emit("store " + lty(et) + " " + fixup(el[1], base).r + ", ptr " + el[0].r);
             });
    return insert(v, p, 0);
}

// Bytes de todos los strings de un valor (escalar o struct).
Val CG::strBytes(const Val& v) {
    if (recCall(v.ty)) {
        std::string T = lty(v.ty);
        std::string f = recFn("bytes", v.ty, "i64", {{"%v", T}}, [&] { emit("ret i64 " + strBytes({"%v", v.ty}).r); });
        return op("call i64 " + f + "(" + T + " " + v.r + ")", T_INT);
    }
    if (v.ty.isStr()) return extract(v, 1);
    if (v.ty.k == TK::Slice) return extraBytes(v);  // campo slice: elementos (alineados) y lo suyo
    if (v.ty.k == TK::Enum) return eachVariant(v, [&](const Val& d) { return strBytes(d); }, true);
    Val acc = intV(0);
    if (v.ty.isStruct())
        for (size_t i = 0; i < v.ty.s->fields.size(); i++)
            if (outOfLine(v.ty.s->fields[i].ty)) {
                Val b = strBytes(extract(v, (int)i));
                acc = op("add i64 " + acc.r + ", " + b.r, T_INT);
            }
    return acc;
}

// Copia los bytes de los strings de un valor a partir de *cursor y devuelve el
// valor apuntando a la copia.
Val CG::relocate(const Val& v, const std::string& cursor) {
    if (recCall(v.ty)) {
        std::string T = lty(v.ty);
        std::string f = recFn("copiar", v.ty, T, {{"%v", T}, {"%cursor", "ptr"}}, [&] {
            emit("ret " + T + " " + relocate({"%v", v.ty}, "%cursor").r);
        });
        return op("call " + T + " " + f + "(" + T + " " + v.r + ", ptr " + cursor + ")", v.ty);
    }
    if (v.ty.k == TK::Slice) {  // campo slice: copia los elementos (alineados a 8) y lo que contengan
        Type et = v.ty.elem(0);
        Val p = extract(v, 0), n = extract(v, 1);
        Val bytes = op("mul i64 " + n.r + ", " + std::to_string(sizeOf(et)), T_INT);
        Val dst = bump(cursor, bytes.r, true);
        emit("call void @llvm.memcpy.p0.p0.i64(ptr " + dst.r + ", ptr " + p.r + ", i64 " + bytes.r + ", i1 false)");
        if (outOfLine(et))
            loop(intV(0), n,
                 [&](const Val& i) {
                     Val ep = elemPtr(et, dst.r, i.r);
                     return std::vector<Val>{ep, op("load " + lty(et) + ", ptr " + ep.r, et)};
                 },
                 [&](std::vector<Val>& el, const std::string&) {
                     emit("store " + lty(et) + " " + relocate(el[1], cursor).r + ", ptr " + el[0].r);
                 });
        return makeSlice(dst.r, n.r, et);
    }
    if (v.ty.k == TK::Enum && hasStr(v.ty))
        return eachVariant(v, [&](const Val& d) { return relocate(d, cursor); }, false);
    if (v.ty.isStr()) {
        Val p = extract(v, 0), n = extract(v, 1);
        Val dst = op("load ptr, ptr " + cursor, T_PTR);
        emit("call void @llvm.memcpy.p0.p0.i64(ptr " + dst.r + ", ptr " + p.r + ", i64 " + n.r + ", i1 false)");
        Val next = op("getelementptr i8, ptr " + dst.r + ", i64 " + n.r, T_PTR);
        emit("store ptr " + next.r + ", ptr " + cursor);
        return insert(insert({"poison", T_STR}, dst, 0), n, 1);
    }
    Val acc = v;
    if (v.ty.isStruct())
        for (size_t i = 0; i < v.ty.s->fields.size(); i++)
            if (outOfLine(v.ty.s->fields[i].ty)) acc = insert(acc, relocate(extract(v, (int)i), cursor), (int)i);
    return acc;
}

// Después de load/unload dentro de un proceso, las copias locales de los datos de
// esa arena quedan obsoletas: se vuelven a leer (load) o se descartan (unload).
void CG::syncWork(Arena* a, bool reload) {
    for (auto& [s, w] : work) {
        if (s->arena != a) continue;
        if (reload) {
            Val v = op("load " + lty(s->ty) + ", ptr " + g("slot.", s->name), s->ty);
            emit("store " + lty(s->ty) + " " + v.r + ", ptr " + w.val);
        }
        emit("store i1 false, ptr " + w.dirty);
    }
}

// Convierte un valor al tipo esperado: T en !T (sin error), o el "valor" de una
// expresión que no termina (error(...)) en poison.
Val CG::coerce(const Val& v, const Type& to) {
    if (to.isVoid() || v.ty == to) return v;
    if (to.k == TK::RawPtr && v.ty.k == TK::RawPtr) return {v.r, to};
    if (v.ty.isVoid() || v.r == "poison") return {"poison", to};
    if (to.fallible && !v.ty.fallible) {
        Val r = op("insertvalue " + lty(to) + " poison, " + lty(v.ty) + " " + v.r + ", 0", to);
        return op("insertvalue " + lty(to) + " " + r.r + ", ptr null, 1", to);
    }
    return v;
}

std::string CG::errConst(const std::string& msg, int line) {
    std::string name = "@.err." + std::to_string(errN++);
    globals += name + " = private unnamed_addr constant { ptr, i64, i64 } { ptr " + str(msg) + ", i64 " +
               std::to_string(msg.size()) + ", i64 " + std::to_string(line) + " }\n";
    return name;
}

// Sale con un error: una fn lo devuelve; un proceso falla (el runtime lo atrapa).
void CG::raise(const std::string& errPtr) {
    if (curFn) {
        Val r = op("insertvalue " + lty(curFn->ret) + " poison, ptr " + errPtr + ", 1", curFn->ret);
        emit("ret " + lty(curFn->ret) + " " + r.r);
    } else {
        emit("call void @duna_fail(ptr " + errPtr + ")");
        emit("unreachable");
    }
    label(blk("tras_error"));
}

// ---------------------------------------------------------------- expresiones

Val CG::expr0(Expr* e) {
    if (e->ty.k == TK::Stream) return collect(e);
    switch (e->k) {
        case EK::Int: return {std::to_string(e->ival), e->ty.isInt() ? Type::of(e->ty.k) : T_INT};
        case EK::Float:  // una constante float de LLVM tiene que ser exacta en f32
            if (e->ty.k == TK::F32) return {fconst((double)(float)e->fval), e->ty};
            return {fconst(e->fval), T_FLOAT};
        case EK::Bool: return {e->bval ? "true" : "false", T_BOOL};
        case EK::Str: return strLit(e->s);
        case EK::Name: return name(e);
        case EK::Field: return extract(expr(e->a[0].get()), e->field);
        case EK::Unary: {
            Val v = expr(e->a[0].get());
            if (e->s == "not") return op("xor i1 " + v.r + ", true", v.ty);
            if (e->s == "try") {
                Val err = errPart(v);
                Val bad = op("icmp ne ptr " + err.r + ", null", T_BOOL);
                std::string fail = blk("falla"), ok = blk("ok");
                condBr(bad.r, fail, ok);
                label(fail);
                raise(err.r);
                br(ok);
                label(ok);
                return okPart(v);
            }
            return neg(v);
        }
        case EK::Binary: return binary(e);
        case EK::Index: {
            Expr* base = e->a[0].get();
            if (!e->range && base->k == EK::Name && base->slot && base->slot->soa) {
                // Un elemento de un dato soa: se lee de las columnas, sin copiar el resto.
                Val raw = loadSlotRaw(base->slot);
                Val i = expr(e->a[1].get());
                Val n = extract(raw, 1);
                if (unsafeDepth == 0) {
                    Val bad = op("icmp uge i64 " + i.r + ", " + n.r, T_BOOL);
                    panicIf(bad.r, "call void @duna_panic_index(i64 " + std::to_string(e->loc.line) + ", i64 " + i.r +
                                       ", i64 " + n.r + ")");
                }
                return soaLoad(e->ty, extract(raw, 0).r, n.r, i.r);
            }
            Val s = expr(e->a[0].get());
            std::string line = std::to_string(e->loc.line);
            if (isMap(s.ty)) {  // m[k]: !V
                Val k = expr(e->a[1].get());
                std::string kp = keyPtr(k);
                auto en = lecturaEnLugar.find(e);
                Val i = en != lecturaEnLugar.end()
                            ? op("call i64 @duna_map_owned_find(ptr " + en->second + ", " + mapArgs(s) + ", ptr " + kp + ")", T_INT)
                            : op("call i64 @duna_map_find(" + mapArgs(s) + ", ptr " + kp + ")", T_INT);
                Type vt = e->ty.base(), et = s.ty.elem(0);
                std::string out = reservaLocal(lty(e->ty));
                std::string yes = blk("hay"), no = blk("no_hay"), end = blk("fin_clave");
                Val found = op("icmp sge i64 " + i.r + ", 0", T_BOOL);
                condBr(found.r, yes, no);
                label(yes);
                Val ep = elemPtr(et, extract(s, 0).r, i.r);
                Val vp = op("getelementptr " + lty(et) + ", ptr " + ep.r + ", i32 0, i32 1", T_PTR);
                Val v = op("load " + lty(vt) + ", ptr " + vp.r, vt);
                Val ok = op("insertvalue " + lty(e->ty) + " zeroinitializer, " + lty(vt) + " " + v.r + ", 0", e->ty);
                emit("store " + lty(e->ty) + " " + ok.r + ", ptr " + out);
                br(end);
                label(no);
                Val err = op("call ptr @duna_map_missing(ptr " + kp + ", " + keyDesc(s.ty.s) + ", i64 " + line + ")",
                             T_PTR);
                Val bad = op("insertvalue " + lty(e->ty) + " zeroinitializer, ptr " + err.r + ", 1", e->ty);
                emit("store " + lty(e->ty) + " " + bad.r + ", ptr " + out);
                br(end);
                label(end);
                return op("load " + lty(e->ty) + ", ptr " + out, e->ty);
            }
            if (s.ty.k == TK::RawPtr) {  // sin comprobaciones: es unsafe
                Type et = s.ty.elem(0);
                Val p = elemPtr(et, s.r, expr(e->a[1].get()).r);
                return op("load " + lty(et) + ", ptr " + p.r, et);
            }
            if (s.ty.isStr()) {  // posiciones en caracteres
                Val lo = e->a[1] ? expr(e->a[1].get()) : intV(0);
                Val hi = e->range ? (e->a[2] ? expr(e->a[2].get()) : intV(0))
                                  : op("add i64 " + lo.r + ", 1", T_INT);
                bool toEnd = e->range && !e->a[2];
                return outCall("duna_str_slice", strArgs(s) + ", i64 " + lo.r + ", i64 " + hi.r + ", i1 " +
                                                     (toEnd ? "true" : "false") + ", i64 " + line,
                               T_STR);
            }
            if (e->range) {
                Val n = extract(s, 1);
                Val lo = e->a[1] ? expr(e->a[1].get()) : intV(0);
                Val hi = e->a[2] ? expr(e->a[2].get()) : n;
                if (unsafeDepth == 0) {
                    Val b1 = op("icmp ugt i64 " + hi.r + ", " + n.r, T_BOOL);
                    Val b2 = op("icmp ugt i64 " + lo.r + ", " + hi.r, T_BOOL);
                    Val bad = op("or i1 " + b1.r + ", " + b2.r, T_BOOL);
                    panicIf(bad.r, "call void @duna_panic_slice(i64 " + line + ", i64 " + lo.r + ", i64 " + hi.r +
                                       ", i64 " + n.r + ")");
                }
                Val p = elemPtr(s.ty.elem(0), extract(s, 0).r, lo.r);
                Val len = op("sub i64 " + hi.r + ", " + lo.r, T_INT);
                return makeSlice(p.r, len.r, s.ty.elem(0));
            }
            Val i = expr(e->a[1].get());
            if (unsafeDepth == 0) {
                Val n = extract(s, 1);
                Val bad = op("icmp uge i64 " + i.r + ", " + n.r, T_BOOL);
                panicIf(bad.r, "call void @duna_panic_index(i64 " + std::to_string(e->loc.line) + ", i64 " + i.r +
                                   ", i64 " + n.r + ")");
            }
            Val p = extract(s, 0);
            Val ep = elemPtr(e->ty, p.r, i.r);
            return op("load " + lty(e->ty) + ", ptr " + ep.r, e->ty);
        }
        case EK::SliceLit: {
            Type el = e->ty.elem(0);
            size_t n = e->a.size();
            if (n == 0) return makeSlice("null", "0", el);
            bool enPila = literalEnPila && !e->isMap;
            literalEnPila = false;  // solo este literal, no los que tenga adentro
            Val buf = enPila ? Val{reservaLocal("[" + std::to_string(n) + " x " + lty(el) + "]"), T_PTR}
                             : op("call ptr @duna_alloc(i64 0, i64 " + std::to_string(n * sizeOf(el)) + ")", T_PTR);
            for (size_t i = 0; i < n; i++) {
                Val v = expr(e->a[i].get());
                Val ep = elemPtr(el, buf.r, std::to_string(i));
                emit("store " + lty(el) + " " + v.r + ", ptr " + ep.r);
            }
            Val s = makeSlice(buf.r, std::to_string(n), el);
            if (!e->isMap || n < 2) return s;
            // Un diccionario: ordenado por clave, sin repetidas (gana la última).
            std::string o = reservaLocal(lty(s.ty));
            emit("store " + lty(s.ty) + " " + s.r + ", ptr " + o);
            emit("call void @duna_map_sort(ptr " + o + ", i64 " + std::to_string(sizeOf(el)) + ", " + keyDesc(el.s) +
                 ")");
            return op("load " + lty(s.ty) + ", ptr " + o, s.ty);
        }
        case EK::Block: {
            if (e->isUnsafe) unsafeDepth++;
            Val v = block(e);
            if (e->isUnsafe) unsafeDepth--;
            return v;
        }
        case EK::If: return ifE(e);
        case EK::Match: return matchE(e);
        case EK::With: {
            Val v = expr(e->a[0].get());
            if (e->isMap && !isMap(v.ty)) {  // xs with [i: x]: una copia con esas posiciones cambiadas
                // Primero todos los índices y valores (leen el xs de antes: xs with [0: xs[1], 1: xs[0]]).
                Type et = v.ty.elem(0);
                Val p = extract(v, 0), n = extract(v, 1);
                std::vector<std::pair<Val, Val>> cambios;
                for (size_t k = 1; k + 1 < e->a.size(); k += 2) {
                    Val i = expr(e->a[k].get());
                    if (unsafeDepth == 0) {
                        Val bad = op("icmp uge i64 " + i.r + ", " + n.r, T_BOOL);
                        panicIf(bad.r, "call void @duna_panic_index(i64 " + std::to_string(e->a[k]->loc.line) + ", i64 " +
                                           i.r + ", i64 " + n.r + ")");
                    }
                    cambios.push_back({i, expr(e->a[k + 1].get())});
                }
                std::string buf = p.r;  // en un fold que es dueño del acumulador, se cambia en su lugar
                if (!withSliceEnLugar.count(e)) {
                    Val bytes = op("mul i64 " + n.r + ", " + std::to_string(sizeOf(et)), T_INT);
                    buf = op("call ptr @duna_alloc_n(i64 0, i64 " + n.r + ", i64 " + std::to_string(sizeOf(et)) + ")", T_PTR).r;
                    emit("call void @llvm.memcpy.p0.p0.i64(ptr " + buf + ", ptr " + p.r + ", i64 " + bytes.r + ", i1 false)");
                }
                for (auto& [i, x] : cambios) emit("store " + lty(et) + " " + x.r + ", ptr " + elemPtr(et, buf, i.r).r);
                return makeSlice(buf, n.r, et);
            }
            if (e->isMap) {
                Val c = expr(e->a[1].get());
                Val cp = extract(c, 0), cn = extract(c, 1);
                Val vp = extract(v, 0), vn = extract(v, 1);
                auto en = withEnLugar.find(e);
                if (en != withEnLugar.end())
                    return outCall("duna_map_merge_owned",
                                   "ptr " + vp.r + ", i64 " + vn.r + ", ptr " + cp.r + ", i64 " + cn.r + ", i64 " +
                                       std::to_string(sizeOf(v.ty.elem(0))) + ", " + keyDesc(v.ty.s) + ", ptr " +
                                       en->second,
                                   v.ty);
                return outCall("duna_map_merge",
                               "ptr " + vp.r + ", i64 " + vn.r + ", ptr " + cp.r + ", i64 " + cn.r + ", i64 " +
                                   std::to_string(sizeOf(v.ty.elem(0))) + ", " + keyDesc(v.ty.s),
                               v.ty);
            }
            for (size_t k = 1; k < e->a.size(); k++) v = insert(v, expr(e->a[k].get()), e->fieldOf[k - 1]);
            return v;
        }
        case EK::Call: return call(e);
        case EK::Lambda: break;
    }
    return {"", Type::of(TK::Void)};
}

Val CG::name(Expr* e) {
    if (e->isTime) return op(std::string("call double @duna_") + (e->s == "Now" ? "now" : "time") + "()", T_FLOAT);
    if (e->st) return makeVariant(e->st, {"zeroinitializer", Type::structOf(e->st)});
    if (e->slot) return loadSlot(e->slot);
    for (auto it = scopes.rbegin(); it != scopes.rend(); ++it) {
        auto f = it->find(e->s);
        if (f == it->end()) continue;
        if (f->second.ref) return op("load " + lty(f->second.ty) + ", ptr " + f->second.r, f->second.ty);
        return f->second;
    }
    return {"poison", e->ty};
}

// Aritmética escalar o campo a campo (struct op struct, struct op número).
Val CG::arith(const std::string& o, const Val& l, const Val& r, int line) {
    if (l.ty.isStruct() || r.ty.isStruct()) {
        Type st = l.ty.isStruct() ? l.ty : r.ty;
        Val acc{"zeroinitializer", st};
        for (size_t i = 0; i < st.s->fields.size(); i++) {
            Val a = l.ty.isStruct() ? extract(l, (int)i) : l;
            Val b = r.ty.isStruct() ? extract(r, (int)i) : r;
            acc = insert(acc, arith(o, a, b, line), (int)i);
        }
        return acc;
    }
    std::string args = lty(l.ty) + " " + l.r + ", " + r.r;
    if (l.ty.isFloat()) {
        static const std::map<std::string, std::string> fop = {
            {"+", "fadd"}, {"-", "fsub"}, {"*", "fmul"}, {"/", "fdiv"}, {"%", "frem"}};
        return op(fop.at(o) + " " + args, l.ty);
    }
    if ((o == "/" || o == "%") && unsafeDepth == 0) {
        Val z = op("icmp eq " + lty(r.ty) + " " + r.r + ", 0", T_BOOL);
        panicIf(z.r, "call void @duna_panic_div(i64 " + std::to_string(line) + ")");
    }
    static const std::map<std::string, std::string> iop = {
        {"+", "add"}, {"-", "sub"}, {"*", "mul"}, {"/", "sdiv"}, {"%", "srem"}};
    std::string in = iop.at(o);
    if (l.ty.k == TK::U8 && (o == "/" || o == "%")) in = o == "/" ? "udiv" : "urem";
    if (in == "sdiv" || in == "srem") {
        // MIN / -1 desborda: sdiv y srem lo dejan indefinido (en x86, SIGFPE).
        // Con divisor -1 se divide entre 1 y se niega (con vuelta): MIN / -1 es
        // MIN, y x % -1 es 0. Sale a coste casi nulo: dos select.
        std::string t = lty(r.ty);
        Val m1 = op("icmp eq " + t + " " + r.r + ", -1", T_BOOL);
        Val d = op("select i1 " + m1.r + ", " + t + " 1, " + t + " " + r.r, r.ty);
        Val q = op(in + " " + t + " " + l.r + ", " + d.r, l.ty);
        if (in == "srem") return q;
        Val n = op("sub " + t + " 0, " + q.r, l.ty);
        return op("select i1 " + m1.r + ", " + t + " " + n.r + ", " + t + " " + q.r, l.ty);
    }
    return op(in + " " + args, l.ty);
}

Val CG::neg(const Val& v) {
    if (v.ty.isStruct()) {
        Val acc{"zeroinitializer", v.ty};
        for (size_t i = 0; i < v.ty.s->fields.size(); i++) acc = insert(acc, neg(extract(v, (int)i)), (int)i);
        return acc;
    }
    if (v.ty.isFloat()) return op("fneg " + lty(v.ty) + " " + v.r, v.ty);
    return op("sub " + lty(v.ty) + " 0, " + v.r, v.ty);
}

Val CG::equal(const Val& a, const Val& b) {
    if (recCall(a.ty)) {
        std::string T = lty(a.ty);
        std::string f = recFn("igual", a.ty, "i1", {{"%a", T}, {"%b", T}}, [&] {
            emit("ret i1 " + equal({"%a", a.ty}, {"%b", a.ty}).r);
        });
        return op("call i1 " + f + "(" + T + " " + a.r + ", " + T + " " + b.r + ")", T_BOOL);
    }
    if (a.ty.k == TK::Slice) {  // mismo largo y elementos iguales
        Type et = a.ty.elem(0);
        Val pa = extract(a, 0), na = extract(a, 1), pb = extract(b, 0), nb = extract(b, 1);
        std::string res = reservaLocal("i1"), cmp = blk("cmp_elems"), end = blk("fin_igual");
        Val same = op("icmp eq i64 " + na.r + ", " + nb.r, T_BOOL);
        emit("store i1 " + same.r + ", ptr " + res);
        condBr(same.r, cmp, end);
        label(cmp);
        loop(intV(0), na,
             [&](const Val& i) {
                 Val x = op("load " + lty(et) + ", ptr " + elemPtr(et, pa.r, i.r).r, et);
                 Val y = op("load " + lty(et) + ", ptr " + elemPtr(et, pb.r, i.r).r, et);
                 return std::vector<Val>{x, y};
             },
             [&](std::vector<Val>& el, const std::string&) {
                 Val e = equal(el[0], el[1]);
                 Val r = op("load i1, ptr " + res, T_BOOL);
                 emit("store i1 " + op("and i1 " + r.r + ", " + e.r, T_BOOL).r + ", ptr " + res);
             });
        br(end);
        label(end);
        return op("load i1, ptr " + res, T_BOOL);
    }
    if (a.ty.k == TK::Enum) {  // misma variante y mismos datos
        std::string ma = enumMem(a), mb = enumMem(b), res = reservaLocal("i1"), end = blk("fin_igual");
        emit("store i1 false, ptr " + res);
        Val ta = enumTag(ma, a.ty), tb = enumTag(mb, b.ty);
        for (auto& var : a.ty.s->variants) {
            std::string yes = blk("igual_var"), no = blk("otra");
            Val c1 = op("icmp eq i64 " + ta.r + ", " + std::to_string(var->tag), T_BOOL);
            Val c2 = op("icmp eq i64 " + tb.r + ", " + std::to_string(var->tag), T_BOOL);
            Val c = op("and i1 " + c1.r + ", " + c2.r, T_BOOL);
            condBr(c.r, yes, no);
            label(yes);
            Val eq = var->fields.empty() ? Val{"true", T_BOOL}
                                         : equal(enumData(ma, a.ty, var.get()), enumData(mb, b.ty, var.get()));
            emit("store i1 " + eq.r + ", ptr " + res);
            br(end);
            label(no);
        }
        br(end);
        label(end);
        return op("load i1, ptr " + res, T_BOOL);
    }
    if (a.ty.isStruct()) {
        Val acc{"true", T_BOOL};
        for (size_t i = 0; i < a.ty.s->fields.size(); i++) {
            Val e = equal(extract(a, (int)i), extract(b, (int)i));
            acc = op("and i1 " + acc.r + ", " + e.r, T_BOOL);
        }
        return acc;
    }
    if (a.ty.isFloat()) return op("fcmp oeq " + lty(a.ty) + " " + a.r + ", " + b.r, T_BOOL);
    if (a.ty.isStr()) return op("call zeroext i1 @duna_str_eq(" + strArgs(a) + ", " + strArgs(b) + ")", T_BOOL);
    return op("icmp eq " + lty(a.ty) + " " + a.r + ", " + b.r, T_BOOL);
}

Val CG::binary(Expr* e) {
    const std::string& o = e->s;
    if (o == "else") {
        Val v = expr(e->a[0].get());
        Val err = errPart(v);
        Val bad = op("icmp ne ptr " + err.r + ", null", T_BOOL);
        std::string alt = blk("alternativa"), okb = blk("ok"), end = blk("fin_else");
        condBr(bad.r, alt, okb);
        label(okb);
        Val ok = e->ty.fallible ? v : okPart(v);
        std::string okEnd = curBlk;
        br(end);
        label(alt);
        Val r = coerce(expr(e->a[1].get()), e->ty);
        std::string altEnd = curBlk;
        br(end);
        label(end);
        return op("phi " + lty(e->ty) + " [ " + ok.r + ", %" + okEnd + " ], [ " + r.r + ", %" + altEnd + " ]", e->ty);
    }
    if (o == "and" || o == "or") {
        Val l = expr(e->a[0].get());
        std::string lb = curBlk, rhs = blk("rhs"), end = blk("logic");
        if (o == "and") condBr(l.r, rhs, end);
        else condBr(l.r, end, rhs);
        label(rhs);
        Val r = expr(e->a[1].get());
        std::string rb = curBlk;
        br(end);
        label(end);
        return op("phi i1 [ " + std::string(o == "and" ? "false" : "true") + ", %" + lb + " ], [ " + r.r + ", %" +
                      rb + " ]",
                  e->ty);
    }
    Val l = expr(e->a[0].get());
    literalEnPila = o == "+" && l.ty.k == TK::Slice && e->a[1]->k == EK::SliceLit;
    Val r = expr(e->a[1].get());
    literalEnPila = false;
    if (l.ty.k == TK::RawPtr && (o == "+" || o == "-")) {
        Type et = l.ty.elem(0);
        if (r.ty.k == TK::RawPtr) {  // distancia en elementos
            Val a = op("ptrtoint ptr " + l.r + " to i64", T_INT), b = op("ptrtoint ptr " + r.r + " to i64", T_INT);
            Val d = op("sub i64 " + a.r + ", " + b.r, T_INT);
            return op("sdiv exact i64 " + d.r + ", " + std::to_string(sizeOf(et)), T_INT);
        }
        Val n = o == "+" ? r : op("sub i64 0, " + r.r, T_INT);
        return op("getelementptr " + lty(et) + ", ptr " + l.r + ", i64 " + n.r, l.ty);
    }
    if (l.ty.k == TK::Slice && o == "+") {
        Val lp = extract(l, 0), ln = extract(l, 1), rp = extract(r, 0), rn = extract(r, 1);
        return outCall("duna_slice_concat",
                       "ptr " + lp.r + ", i64 " + ln.r + ", ptr " + rp.r + ", i64 " + rn.r + ", i64 " +
                           std::to_string(sizeOf(l.ty.elem(0))),
                       l.ty);
    }
    if (l.ty.isStr()) {
        if (o == "+") return outCall("duna_str_concat", strArgs(l) + ", " + strArgs(r), T_STR);
        if (o == "==" || o == "!=") {
            Val eq = equal(l, r);
            return o == "==" ? eq : op("xor i1 " + eq.r + ", true", T_BOOL);
        }
        static const std::map<std::string, std::string> cmp = {
            {"<", "slt"}, {"<=", "sle"}, {">", "sgt"}, {">=", "sge"}};
        Val c = op("call i64 @duna_str_cmp(" + strArgs(l) + ", " + strArgs(r) + ")", T_INT);
        return op("icmp " + cmp.at(o) + " i64 " + c.r + ", 0", T_BOOL);
    }
    if (o == "+" || o == "-" || o == "*" || o == "/" || o == "%") return arith(o, l, r, e->loc.line);
    if (o == "==") return equal(l, r);
    if (o == "!=") {
        Val eq = equal(l, r);
        return op("xor i1 " + eq.r + ", true", T_BOOL);
    }
    std::string args = lty(l.ty) + " " + l.r + ", " + r.r;
    static const std::map<std::string, std::string> fop = {
        {"<", "fcmp olt"}, {"<=", "fcmp ole"}, {">", "fcmp ogt"}, {">=", "fcmp oge"}};
    static const std::map<std::string, std::string> iop = {
        {"<", "icmp slt"}, {"<=", "icmp sle"}, {">", "icmp sgt"}, {">=", "icmp sge"}};
    static const std::map<std::string, std::string> uop = {
        {"<", "icmp ult"}, {"<=", "icmp ule"}, {">", "icmp ugt"}, {">=", "icmp uge"}};
    return op((l.ty.isFloat() ? fop : l.ty.k == TK::U8 ? uop : iop).at(o) + " " + args, T_BOOL);
}

Val CG::block(Expr* e) {
    scopes.emplace_back();
    Val v{"", Type::of(TK::Void)};
    for (size_t i = 0; i < e->stmts.size(); i++) {
        Stmt* s = e->stmts[i].get();
        if (i + 1 == e->stmts.size() && e->hasValue) v = expr(s->e.get());
        else stmt(s);
    }
    scopes.pop_back();
    return v;
}

Val CG::matchE(Expr* e) {
    Val v = expr(e->a[0].get());
    bool isEnum = v.ty.k == TK::Enum;
    std::string m;
    Val tag, errP;
    if (isEnum) {
        m = enumMem(v);
        tag = enumTag(m, v.ty);
    }
    if (e->matchErr) errP = errPart(v);  // nulo si salió bien
    std::string end = blk("fin_match");
    std::vector<std::pair<std::string, std::string>> in;  // valor, bloque
    for (size_t i = 0; i < e->pats.size(); i++) {
        Pattern& pt = e->pats[i];
        std::string body = blk("caso"), next = blk("sig_caso");
        if (pt.k == Pattern::Else) {
            br(body);
        } else if (e->matchErr) {
            Val c = op(std::string("icmp ") + (pt.name == "ok" ? "eq" : "ne") + " ptr " + errP.r + ", null", T_BOOL);
            condBr(c.r, body, next);
        } else {
            Val c = pt.k == Pattern::Variant ? op("icmp eq i64 " + tag.r + ", " + std::to_string(pt.variant->tag), T_BOOL)
                                             : equal(v, expr(pt.lit.get()));
            condBr(c.r, body, next);
        }
        label(body);
        scopes.emplace_back();
        if (e->matchErr) {
            // DunaErr empieza con el mensaje como un string { ptr, i64 }.
            if (!pt.binds.empty() && pt.binds[0] != "_")
                scopes.back()[pt.binds[0]] = pt.name == "ok" ? okPart(v) : op("load { ptr, i64 }, ptr " + errP.r, T_STR);
        } else if (pt.k == Pattern::Variant && !pt.binds.empty()) {
            Val d = enumData(m, v.ty, pt.variant);
            for (size_t k = 0; k < pt.binds.size(); k++)
                if (pt.binds[k] != "_") scopes.back()[pt.binds[k]] = extract(d, (int)k);
        }
        Val r = expr(e->a[i + 1].get());
        scopes.pop_back();
        // Como en ifE: una rama que nunca produce valor (error(...), o un if con
        // error en las dos ramas) puede tener otro tipo, y su valor no se usa.
        if (e->hasValue) in.push_back({isNever(e->a[i + 1].get()) ? "poison" : coerce(r, e->ty).r, curBlk});
        br(end);
        label(next);
    }
    emit("unreachable");  // los casos cubren todo (lo verifica sema)
    label(end);
    if (!e->hasValue) return {"", Type::of(TK::Void)};
    std::string phi = "phi " + lty(e->ty) + " ";
    for (size_t i = 0; i < in.size(); i++) phi += (i ? ", " : "") + std::string("[ ") + in[i].first + ", %" + in[i].second + " ]";
    return op(phi, e->ty);
}

Val CG::ifE(Expr* e) {
    Val c = expr(e->a[0].get());
    std::string th = blk("then"), el = blk("else"), end = blk("endif");
    bool hasElse = e->a.size() > 2;
    condBr(c.r, th, hasElse ? el : end);
    label(th);
    // Una rama que nunca produce valor (error(...), o un if con error en las dos
    // ramas) puede tener otro tipo: su valor no se usa.
    auto rama = [&](Expr* x) {
        Val v = expr(x);
        if (!e->hasValue) return v;
        return isNever(x) ? Val{"poison", e->ty} : coerce(v, e->ty);
    };
    Val a = rama(e->a[1].get());
    std::string ab = curBlk;
    br(end);
    Val b;
    std::string bb;
    if (hasElse) {
        label(el);
        b = rama(e->a[2].get());
        bb = curBlk;
        br(end);
    }
    label(end);
    if (!e->hasValue) return {"", Type::of(TK::Void)};
    return op("phi " + lty(e->ty) + " [ " + a.r + ", %" + ab + " ], [ " + b.r + ", %" + bb + " ]", e->ty);
}

Val CG::callFn(FnDecl* f, const std::vector<Val>& args) {
    std::string al;
    for (size_t i = 0; i < args.size(); i++) {
        if (i) al += ", ";
        al += lty(f->params[i].ty) + " " + args[i].r;
    }
    std::string callee = f->isExtern ? "@\"" + (f->cname.empty() ? f->name : f->cname) + "\""
                         : constFija(f)  ? g("constget.", f->name)
                                         : g("fn.", f->name);
    std::string ins = "call " + lty(f->ret) + " " + callee + "(" + al + ")";
    if (f->ret.isVoid()) {
        emit(ins);
        return {"", f->ret};
    }
    return op(ins, f->ret);
}

Val CG::call(Expr* e) {
    if (e->st) {
        Val acc{"zeroinitializer", Type::structOf(e->st)};
        for (size_t i = 0; i < e->a.size(); i++) acc = insert(acc, expr(e->a[i].get()), e->fieldOf[i]);
        return e->st->parent ? makeVariant(e->st, acc) : acc;
    }
    if (!e->fn && e->s == "error") {
        if (e->a[0]->k == EK::Str) {
            raise(errConst(e->a[0]->s, e->loc.line));
        } else {
            Val m = expr(e->a[0].get());
            raise(op("call ptr @duna_make_err(" + strArgs(m) + ", i64 " + std::to_string(e->loc.line) + ")", T_PTR).r);
        }
        return e->ty.isVoid() ? Val{"", e->ty} : Val{"poison", e->ty};
    }
    if (e->callParam) {
        std::vector<Val> args;
        for (auto& a : e->a) args.push_back(expr(a.get()));
        return coerce(applyBinding(*binds.at(e->s), args), e->ty);
    }
    if (!e->fn) return builtin(e);
    if (e->inlineTail) return inlineTailCall(e);
    if (e->fn->isInline) return inlineCall(e);
    std::vector<Val> args;
    for (auto& a : e->a) args.push_back(expr(a.get()));
    if (e->tail && e->fn == curFn) {
        for (size_t i = 0; i < args.size(); i++)
            emit("store " + lty(e->fn->params[i].ty) + " " + coerce(args[i], e->fn->params[i].ty).r + ", ptr " +
                 tailParams[i]);
        if (!tailMarca.empty()) {
            std::string ty = "[" + std::to_string(tailGuardar.size()) + " x { ptr, i64 }]", lista = reservaLocal(ty);
            for (size_t i = 0; i < tailGuardar.size(); i++) {
                Val gv = op("getelementptr " + ty + ", ptr " + lista + ", i32 0, i32 " + std::to_string(i) + ", i32 0", T_PTR);
                Val ge = op("getelementptr " + ty + ", ptr " + lista + ", i32 0, i32 " + std::to_string(i) + ", i32 1", T_PTR);
                emit("store ptr " + tailGuardar[i].first + ", ptr " + gv.r);
                emit("store i64 " + std::to_string(tailGuardar[i].second) + ", ptr " + ge.r);
            }
            emit("call void @duna_scratch_keep(ptr " + tailMarca + ", ptr " + lista + ", i64 " +
                 std::to_string(tailGuardar.size()) + ")");
        }
        br(tailStart);
        label(blk("tras_cola"));  // bloque inalcanzable: el valor no se usa
        return e->fn->ret.isVoid() ? Val{"", e->fn->ret} : Val{"poison", e->fn->ret};
    }
    return callFn(e->fn, args);
}

// Aplica una función (anónima, que se expande en línea, o con nombre) a valores.
Val CG::apply(Expr* f, std::vector<Val> args) {
    if (f->k == EK::Name && !f->fn && binds.count(f->s)) return applyBinding(*binds[f->s], args);
    if (f->k == EK::Lambda) {
        scopes.emplace_back();
        for (size_t i = 0; i < args.size(); i++) scopes.back()[f->params[i]] = args[i];
        Val v = expr(f->a[0].get());
        scopes.pop_back();
        return v;
    }
    return callFn(f->fn, args);
}

// ---------------------------------------------------------------- tuberías fusionadas

void CG::loop(const Val& lo, const Val& hi, const std::function<std::vector<Val>(const Val&)>& gen, const Body& b) {
    std::string iv = reservaLocal("i64");
    emit("store i64 " + lo.r + ", ptr " + iv);
    std::string hdr = blk("loop"), bd = blk("body"), latch = blk("next"), ex = blk("done");
    br(hdr);
    label(hdr);
    Val i = op("load i64, ptr " + iv, T_INT);
    Val c = op("icmp slt i64 " + i.r + ", " + hi.r, T_BOOL);
    condBr(c.r, bd, ex);
    label(bd);
    std::vector<Val> el = gen(i);
    b(el, latch);
    br(latch);
    label(latch);
    Val n = op("add i64 " + i.r + ", 1", T_INT);
    emit("store i64 " + n.r + ", ptr " + iv);
    br(hdr);
    label(ex);
}

void CG::stream(Expr* s, const Bound& onBound, const Body& body) {
    if (s->k == EK::Call && !s->fn && !s->st) {
        const std::string& n = s->s;
        if (n == "map") {
            Expr* f = s->a[1].get();
            stream(s->a[0].get(), onBound, [&](std::vector<Val>& el, const std::string& cont) {
                std::vector<Val> v{apply(f, el)};
                body(v, cont);
            });
            return;
        }
        if (n == "filter") {
            Expr* f = s->a[1].get();
            stream(s->a[0].get(), onBound, [&](std::vector<Val>& el, const std::string& cont) {
                Val c = apply(f, el);
                std::string pass = blk("keep");
                condBr(c.r, pass, cont);
                label(pass);
                body(el, cont);
            });
            return;
        }
        if (n == "range") {
            Val lo = s->a.size() == 1 ? intV(0) : expr(s->a[0].get());
            Val hi = expr(s->a[s->a.size() == 1 ? 0 : 1].get());
            Val d = op("sub i64 " + hi.r + ", " + lo.r, T_INT);
            onBound(op("call i64 @llvm.smax.i64(i64 " + d.r + ", i64 0)", T_INT));
            loop(lo, hi, [](const Val& i) { return std::vector<Val>{i}; }, body);
            return;
        }
        if (n == "zip") {
            Val a = expr(s->a[0].get()), b = expr(s->a[1].get());
            Val pa = extract(a, 0), la = extract(a, 1), pb = extract(b, 0), lb = extract(b, 1);
            Val len = op("call i64 @llvm.smin.i64(i64 " + la.r + ", i64 " + lb.r + ")", T_INT);
            onBound(len);
            Type ta = a.ty.elem(0), tb = b.ty.elem(0);
            loop(intV(0), len,
                 [&](const Val& i) {
                     Val ea = elemPtr(ta, pa.r, i.r);
                     Val va = op("load " + lty(ta) + ", ptr " + ea.r, ta);
                     Val eb = elemPtr(tb, pb.r, i.r);
                     Val vb = op("load " + lty(tb) + ", ptr " + eb.r, tb);
                     return std::vector<Val>{va, vb};
                 },
                 body);
            return;
        }
    }
    // Fuente: un dato soa, leído por columnas (las que no se usan, el optimizador las descarta).
    if (s->k == EK::Name && s->slot && s->slot->soa) {
        Val v = loadSlotRaw(s->slot);
        Type et = v.ty.elem(0);
        Val p = extract(v, 0), len = extract(v, 1);
        onBound(len);
        loop(intV(0), len, [&](const Val& i) { return std::vector<Val>{soaLoad(et, p.r, len.r, i.r)}; }, body);
        return;
    }
    // Fuente: un slice cualquiera.
    Val v = expr(s);
    Type et = v.ty.elem(0);
    Val p = extract(v, 0), len = extract(v, 1);
    onBound(len);
    loop(intV(0), len,
         [&](const Val& i) {
             Val ep = elemPtr(et, p.r, i.r);
             return std::vector<Val>{op("load " + lty(et) + ", ptr " + ep.r, et)};
         },
         body);
}

// Materializa un flujo como slice en la arena temporal (reserva una sola vez).
Val CG::collect(Expr* e) { return collectInto(e, nullptr); }

// Con un dato: escribe el flujo directamente en su buffer de trabajo, en su arena.
// ¿Se puede calcular esta expresión en otro hilo? Sin efectos ni fallos posibles
// que dependan del orden (los fallos de índice se vuelven a lanzar al terminar).
// resolver da la lambda a la que está ligado un parámetro función (o null si es
// una fn con nombre, que siempre es pura).
// ¿Se puede llamar a esta fn desde otro hilo? No, si es extern, si tiene un bloque
// unsafe (C puede tener estado o no ser seguro entre hilos) o si llama a otra que
// no se puede. Una fn que se está revisando (recursión) se da por buena: lo decide
// el resto de su cuerpo. Adentro de una fn, try y error solo devuelven su error.
static bool fnParSafe(const FnDecl* f, std::set<const FnDecl*>& visto) {
    if (f->isExtern) return false;
    if (!visto.insert(f).second) return true;
    std::function<bool(const Expr*)> bien = [&](const Expr* e) {
        if (!e) return true;
        if (e->isUnsafe) return false;
        if (e->fn && !fnParSafe(e->fn, visto)) return false;
        for (auto& a : e->a)
            if (!bien(a.get())) return false;
        for (auto& st : e->stmts)
            if (!bien(st->e.get()) || !bien(st->target.get())) return false;
        for (auto& pt : e->pats)
            if (!bien(pt.lit.get())) return false;
        return true;
    };
    return bien(f->body.get());
}

static bool parSafe(Expr* e, const std::function<Expr*(const std::string&)>& resolver) {
    if (!e) return true;
    if (e->isUnsafe) return false;
    if (e->fn) {  // una llamada a fn, o una fn pasada por nombre (map(f))
        std::set<const FnDecl*> visto;
        if (!fnParSafe(e->fn, visto)) return false;
    }
    if (e->callParam) {
        Expr* f = resolver(e->s);
        if (f && f->k == EK::Lambda && !parSafe(f->a[0].get(), [](const std::string&) { return nullptr; })) return false;
    }
    if (e->k == EK::Call && !e->fn && !e->st) {
        static const std::set<std::string> bad = {
            "print",      "exit",        "error",       "listen",     "send",          "broadcast",
            "read_file",  "read_bytes",  "write_file",  "write_bytes", "append_file",  "file_exists",
            "list_dir",   "make_dir",    "play_sound",  "stop_sounds", "load_sound", "rumble", "listen_public", "connect", "connect_tls", "disconnect",
            "exec",       "remove_file", "rename",      "file_info",   "http_listen", "http_listen_public",
            "respond",    "http_get",    "http_post",   "http_request", "listen_binary", "listen_binary_public",
            "connect_binary", "send_bytes", "broadcast_bytes", "listen_stream", "listen_stream_public", "connect_stream"};
        if (bad.count(e->s)) return false;
    }
    if (e->k == EK::Unary && e->s == "try") return false;
    for (auto& a : e->a)
        if (!parSafe(a.get(), resolver)) return false;
    for (auto& st : e->stmts) {
        if (st->k != SK::Let && st->k != SK::Expr) return false;
        if (!parSafe(st->e.get(), resolver)) return false;
    }
    for (auto& pt : e->pats)
        if (!parSafe(pt.lit.get(), resolver)) return false;
    return true;
}

// Reparte [0, n) entre hilos: genera una función de tramo (ctx, lo, hi) que ve las
// variables visibles (y las ligaduras y copias de trabajo) más los valores extra, y la
// llama con duna_parallel_for. cuerpo genera, dentro de esa función, el trabajo de un
// tramo [%lo, %hi), con los valores extra ya cargados del contexto.
void CG::parallelFor(const std::vector<Val>& extra, const Val& n, const std::function<void(const std::vector<Val>&)>& cuerpo) {
    // Contexto: las variables visibles, las copias de trabajo del proceso y los valores extra.
    std::map<std::string, Val> vars;
    for (auto& sc : scopes)
        for (auto& [k, v] : sc)
            if (!v.ty.isVoid() && !v.r.empty()) vars[k] = v;
    std::vector<std::pair<std::string, Type>> fields;  // valor, tipo
    auto add = [&](const std::string& r, const Type& t) {
        fields.push_back({r, t});
        return (int)fields.size() - 1;
    };
    std::map<std::string, int> varIdx;
    for (auto& [k, v] : vars) varIdx[k] = add(v.r, v.ref ? T_PTR : v.ty);
    // Los parámetros función ligados guardan el entorno donde se escribió cada lambda:
    // sus valores también pasan por el contexto (cada registro, una vez).
    std::vector<Binding*> allB;
    std::function<void(const BindMap&)> collectB = [&](const BindMap& bm) {
        for (auto& [k, b] : bm)
            if (std::find(allB.begin(), allB.end(), b.get()) == allB.end()) {
                allB.push_back(b.get());
                collectB(b->binds);
            }
    };
    collectB(binds);
    std::map<std::string, int> regIdx;  // registro (o valor) + tipo → campo
    auto regKey = [](const Val& v) { return v.r + "|" + lty(v.ref ? T_PTR : v.ty) + (v.ref ? "&" : ""); };
    for (Binding* b : allB)
        for (auto& sc : b->scopes)
            for (auto& [k, v] : sc)
                if (!v.ty.isVoid() && !v.r.empty() && !regIdx.count(regKey(v))) regIdx[regKey(v)] = add(v.r, v.ref ? T_PTR : v.ty);
    std::map<Slot*, std::pair<int, int>> workIdx;
    for (auto& [sl, w] : work) workIdx[sl] = {add(w.val, T_PTR), add(w.dirty, T_PTR)};
    std::vector<int> iExtra;
    for (const Val& v : extra) iExtra.push_back(add(v.r, v.ty));
    std::string cty = "{ ";
    for (size_t i = 0; i < fields.size(); i++) cty += (i ? ", " : "") + lty(fields[i].second);
    cty += " }";
    std::string ctx = reservaLocal(cty);
    for (size_t i = 0; i < fields.size(); i++) {
        Val fp = op("getelementptr " + cty + ", ptr " + ctx + ", i32 0, i32 " + std::to_string(i), T_PTR);
        emit("store " + lty(fields[i].second) + " " + fields[i].first + ", ptr " + fp.r);
    }

    // La función del tramo (se genera aparte y se vuelve al estado actual).
    std::string name = "@\"par." + std::to_string(parN++) + "\"";
    auto sBody = body, sAllocas = allocas, sBlk = curBlk;
    auto sScopes = std::move(scopes);  // con move: las referencias a sus nodos siguen valiendo
    auto sWork = std::move(work);
    int sUnsafe = unsafeDepth;
    FnDecl* sFn = curFn;
    Process* sProc = curProc;
    int sSP = dbgSP, sFileIdx = dbgFileIdx;
    Loc sLoc = dbgLoc;
    beginFn();
    curProc = sProc;
    unsafeDepth = sUnsafe;
    // Una constante (como el 0 de range(n)) no pasa por el contexto: así el optimizador
    // la sigue viendo en la función del tramo.
    auto constante = [](const std::string& r) {
        return !r.empty() && (isdigit((unsigned char)r[0]) || (r[0] == '-' && r.size() > 1) || r == "true" || r == "false");
    };
    auto ld = [&](int i) {
        if (constante(fields[i].first)) return Val{fields[i].first, fields[i].second};
        Val fp = op("getelementptr " + cty + ", ptr %ctx, i32 0, i32 " + std::to_string(i), T_PTR);
        return op("load " + lty(fields[i].second) + ", ptr " + fp.r, fields[i].second);
    };
    for (auto& [k, v] : vars) {
        Val x = ld(varIdx[k]);
        scopes.back()[k] = {x.r, v.ty, v.ref};
    }
    for (auto& [sl, ix] : workIdx) {
        Work w = sWork.at(sl);
        w.val = ld(ix.first).r;
        w.dirty = ld(ix.second).r;
        work[sl] = w;
    }
    // Las ligaduras, con sus entornos apuntando a los valores cargados del contexto.
    std::map<std::string, std::string> regNew;
    for (auto& [k, i] : regIdx) regNew[k] = ld(i).r;
    std::map<Binding*, std::shared_ptr<Binding>> clones;
    std::function<std::shared_ptr<Binding>(const std::shared_ptr<Binding>&)> clone =
        [&](const std::shared_ptr<Binding>& b) -> std::shared_ptr<Binding> {
        if (auto it = clones.find(b.get()); it != clones.end()) return it->second;
        auto nb = std::make_shared<Binding>(*b);
        clones[b.get()] = nb;
        for (auto& sc : nb->scopes)
            for (auto& [k, v] : sc)
                if (!v.ty.isVoid() && !v.r.empty()) v.r = regNew.at(regKey(v));
        nb->binds.clear();
        for (auto& [k, bb] : b->binds) nb->binds[k] = clone(bb);
        return nb;
    };
    BindMap sBinds = binds;
    BindMap pBinds;
    for (auto& [k, b] : sBinds) pBinds[k] = clone(b);
    binds = pBinds;
    // Los tramos son partes de [0, n): lo nunca es negativo.
    emit("call void @llvm.assume(i1 " + op("icmp sge i64 %lo, 0", T_BOOL).r + ")");
    std::vector<Val> xs;
    for (int i : iExtra) xs.push_back(ld(i));
    parDepth++;
    cuerpo(xs);
    parDepth--;
    emit("ret void");
    endFn("define internal void " + name + "(ptr %ctx, i64 %lo, i64 %hi)");
    binds = sBinds;
    body = sBody;
    allocas = sAllocas;
    curBlk = sBlk;
    scopes = std::move(sScopes);
    work = std::move(sWork);
    dbgSP = sSP;
    dbgFileIdx = sFileIdx;
    dbgLoc = sLoc;
    unsafeDepth = sUnsafe;
    curFn = sFn;
    curProc = sProc;

    emit("call void @duna_parallel_for(ptr " + name + ", ptr " + ctx + ", i64 " + n.r + ")");
}

// Una reducción de enteros sobre una tubería de map y filter, repartida entre hilos:
// sum, count, min, max, y los fold de la forma (acc, x) => acc ⊕ g(x) (o g(x) ⊕ acc)
// con ⊕ en +, *, min o max y g sin acc. Cada tramo reduce lo suyo desde el neutro de ⊕
// y lo combina con una operación atómica. En enteros ⊕ es asociativo y conmutativo,
// también al desbordar, así que el resultado es el mismo que en orden, con cualquier
// reparto. En float no (cambia el redondeo): esas reducciones siguen en orden.
// Devuelve void si no se puede (y entonces no emitió nada).
Val CG::parallelReduce(Expr* e, const std::string& n, const Type& T, const Val* init) {
    const Val none{"", Type::of(TK::Void)};
    if (parDepth > 0 || !T.isInt() || T.fallible) return none;
    bool unbound = false;
    auto resolver = [&](const std::string& nm) -> Expr* {
        auto it = binds.find(nm);
        if (it == binds.end()) {
            unbound = true;
            return nullptr;
        }
        return it->second->f;
    };
    auto puro = [&](Expr* f) {
        if (!(f->k == EK::Lambda || (f->k == EK::Name && f->fn && !f->fn->isInline))) return false;
        return parSafe(f->k == EK::Lambda ? f->a[0].get() : f, resolver) && !unbound;
    };
    // ⊕ y g. Para fold: la forma de la lambda; si no calza, va en orden.
    std::string opr = n == "count" ? "+" : n == "sum" ? "+" : n;  // +, *, min, max
    Expr* g = nullptr;
    std::string xName;
    if (n == "fold") {
        Expr* f = e->a[2].get();
        if (f->k != EK::Lambda || f->params.size() != 2) return none;
        const std::string acc = f->params[0];
        xName = f->params[1];
        if (acc == xName) return none;
        Expr* b = f->a[0].get();
        auto esAcc = [&](const Expr* x) { return x->k == EK::Name && x->s == acc && !x->slot && !x->st && !x->fn; };
        std::function<bool(const Expr*)> usa = [&](const Expr* x) {
            if (!x) return false;
            if (x->k == EK::Name && x->s == acc) return true;
            for (auto& a : x->a)
                if (usa(a.get())) return true;
            for (auto& s : x->stmts)
                if (usa(s->e.get()) || usa(s->target.get())) return true;
            for (auto& pt : x->pats)
                if (usa(pt.lit.get())) return true;
            return false;
        };
        Expr *l = nullptr, *r = nullptr;
        if (b->k == EK::Binary && (b->s == "+" || b->s == "*")) opr = b->s;
        else if (b->k == EK::Call && !b->fn && !b->st && !b->callParam && (b->s == "min" || b->s == "max") && b->a.size() == 2) opr = b->s;
        else return none;
        l = b->a[0].get(), r = b->a[1].get();
        if (b->ty.k != T.k || l->ty.k != T.k || r->ty.k != T.k) return none;
        if (esAcc(l) && !usa(r)) g = r;
        else if (esAcc(r) && !usa(l)) g = l;
        else return none;
        if (!parSafe(g, resolver) || unbound) return none;
    }
    // Las etapas (de adentro hacia afuera) y la fuente.
    std::vector<std::pair<bool, Expr*>> etapas;  // (es filter, función)
    Expr* src = e->a[0].get();
    while (src->k == EK::Call && !src->fn && !src->st && (src->s == "map" || src->s == "filter")) {
        if (!puro(src->a[1].get())) return none;
        etapas.insert(etapas.begin(), {src->s == "filter", src->a[1].get()});
        src = src->a[0].get();
    }
    bool isRange = src->k == EK::Call && !src->fn && !src->st && src->s == "range";
    bool isSoa = src->k == EK::Name && src->slot && src->slot->soa;
    if (!isRange && !isSoa && (src->ty.k != TK::Slice || outOfLine(src->ty.elem(0)))) return none;
    if (src->k == EK::Call && !isRange && !src->fn && !src->st && src->s == "zip") return none;
    if (n == "sum" || n == "min" || n == "max") {
        // El tipo de los elementos que llegan al final de la tubería es el del resultado.
        Type el = etapas.empty() ? (isRange ? T_INT : src->ty.elem(0)) : Type::of(TK::Void);
        for (auto it = etapas.rbegin(); it != etapas.rend(); ++it)
            if (!it->first) {
                el = it->second->k == EK::Lambda ? it->second->a[0]->ty : it->second->fn->ret;
                break;
            }
        if (el.k == TK::Void) el = isRange ? T_INT : src->ty.elem(0);
        if (el.k != T.k) return none;
    }

    // Desde aquí se emite. La fuente y el tamaño, en el hilo que llama.
    Val sv, rlo, rhi, cnt;
    Type st;
    if (isRange) {
        rlo = src->a.size() == 1 ? intV(0) : expr(src->a[0].get());
        Val hi = rhi = expr(src->a[src->a.size() == 1 ? 0 : 1].get());
        Val d = op("sub i64 " + hi.r + ", " + rlo.r, T_INT);
        cnt = op("call i64 @llvm.smax.i64(i64 " + d.r + ", i64 0)", T_INT);
    } else {
        sv = isSoa ? loadSlotRaw(src->slot) : expr(src);
        st = sv.ty.elem(0);
        cnt = extract(sv, 1);
    }
    std::string ty = lty(T);
    bool u = T.k == TK::U8;
    int bits = sizeOf(T) * 8;
    std::string neutro = opr == "+" ? "0" : opr == "*" ? "1" : "";
    if (opr == "min") neutro = u ? "-1" : bits == 64 ? "9223372036854775807" : "2147483647";
    if (opr == "max") neutro = u ? "0" : bits == 64 ? "-9223372036854775808" : "-2147483648";
    auto combinar = [&](const Val& a, const Val& b) {
        if (opr == "+") return op("add " + ty + " " + a.r + ", " + b.r, T);
        if (opr == "*") return op("mul " + ty + " " + a.r + ", " + b.r, T);
        return minmax(opr, a, b);
    };
    // Un elemento de la fuente, y el paso de la reducción sobre él (en pacc y pvisto).
    auto elemento = [&](const Val& i, const Val& fuente, const Val& largo) {
        if (isRange) return op("add i64 " + fuente.r + ", " + i.r, T_INT);
        if (isSoa) return soaLoad(st, extract(fuente, 0).r, largo.r, i.r);
        return op("load " + lty(st) + ", ptr " + elemPtr(st, extract(fuente, 0).r, i.r).r, st);
    };
    bool cuenta = n == "count" || n == "min" || n == "max";  // los demás no necesitan saber cuántos pasaron
    auto paso = [&](Val x, const std::string& cont, const std::string& pacc, const std::string& pvisto) {
        for (auto& [esFiltro, f] : etapas) {
            if (!esFiltro) {
                x = apply(f, {x});
                continue;
            }
            Val c = apply(f, {x});
            std::string pasa = blk("keep");
            condBr(c.r, pasa, cont);
            label(pasa);
        }
        if (cuenta) {
            Val v1 = op("load i64, ptr " + pvisto, T_INT);
            emit("store i64 " + op("add i64 " + v1.r + ", 1", T_INT).r + ", ptr " + pvisto);
        }
        if (n == "count") return;  // la cuenta es visto
        if (g) {
            scopes.emplace_back();
            scopes.back()[xName] = x;
            x = expr(g);
            scopes.pop_back();
        }
        Val a = op("load " + ty + ", ptr " + pacc, T);
        emit("store " + ty + " " + combinar(a, x).r + ", ptr " + pacc);
    };
    std::string acc = reservaLocal(ty), visto = reservaLocal("i64");
    emit("store " + ty + " " + neutro + ", ptr " + acc);
    emit("store i64 0, ptr " + visto);
    // Si no conviene repartir (pocos elementos, un solo hilo, ya dentro de un tramo),
    // en orden y aquí mismo, como cualquier reducción.
    std::string bPar = blk("par"), bSeq = blk("seq"), bFin = blk("reducido");
    condBr(op("call zeroext i1 @duna_par_vale(i64 " + cnt.r + ")", T_BOOL).r, bPar, bSeq);
    label(bSeq);
    Val src0 = isRange ? rlo : sv;
    {
        // Con variables propias (acc y visto pasan por el contexto: el optimizador no
        // podría tenerlas en registros).
        std::string sacc = reservaLocal(ty), svisto = reservaLocal("i64");
        emit("store " + ty + " " + neutro + ", ptr " + sacc);
        emit("store i64 0, ptr " + svisto);
        // Un range se recorre directo, de lo a hi, como en una tubería cualquiera.
        if (isRange)
            loop(rlo, rhi, [&](const Val& i) { return std::vector<Val>{i}; },
                 [&](std::vector<Val>& el, const std::string& cont) { paso(el[0], cont, sacc, svisto); });
        else
            loop(intV(0), cnt, [&](const Val& i) { return std::vector<Val>{elemento(i, src0, cnt)}; },
                 [&](std::vector<Val>& el, const std::string& cont) { paso(el[0], cont, sacc, svisto); });
        emit("store " + ty + " " + op("load " + ty + ", ptr " + sacc, T).r + ", ptr " + acc);
        emit("store i64 " + op("load i64, ptr " + svisto, T_INT).r + ", ptr " + visto);
    }
    br(bFin);
    label(bPar);
    parallelFor({{acc, T_PTR}, {visto, T_PTR}, cnt, src0}, cnt, [&](const std::vector<Val>& xv) {
        const Val &pacc = xv[0], &pvisto = xv[1], &on = xv[2], &osrc = xv[3];
        std::string lacc = reservaLocal(ty), lvisto = reservaLocal("i64");
        emit("store " + ty + " " + neutro + ", ptr " + lacc);
        emit("store i64 0, ptr " + lvisto);
        loop({"%lo", T_INT}, {"%hi", T_INT}, [&](const Val& i) { return std::vector<Val>{elemento(i, osrc, on)}; },
             [&](std::vector<Val>& el, const std::string& cont) { paso(el[0], cont, lacc, lvisto); });
        // Lo del tramo se suma a lo de todos.
        Val a = op("load " + ty + ", ptr " + lacc, T);
        if (cuenta) {
            Val k = op("load i64, ptr " + lvisto, T_INT);
            emit("atomicrmw add ptr " + pvisto.r + ", i64 " + k.r + " seq_cst");
        }
        if (n == "count") return;
        if (opr == "*") {
            // No hay atomicrmw mul: compare-and-swap hasta que nadie se cruce.
            std::string rep = blk("cas"), fin = blk("cas_ok"), visto0 = reservaLocal(ty);
            Val viejo0 = op("load atomic " + ty + ", ptr " + pacc.r + " seq_cst, align " + std::to_string(sizeOf(T)), T);
            emit("store " + ty + " " + viejo0.r + ", ptr " + visto0);
            br(rep);
            label(rep);
            Val viejo = op("load " + ty + ", ptr " + visto0, T);
            Val nuevo = op("mul " + ty + " " + viejo.r + ", " + a.r, T);
            Val par = op("cmpxchg ptr " + pacc.r + ", " + ty + " " + viejo.r + ", " + ty + " " + nuevo.r + " seq_cst seq_cst", T_INT);
            Val leido = op("extractvalue { " + ty + ", i1 } " + par.r + ", 0", T);
            Val ok = op("extractvalue { " + ty + ", i1 } " + par.r + ", 1", T_BOOL);
            emit("store " + ty + " " + leido.r + ", ptr " + visto0);
            condBr(ok.r, fin, rep);
            label(fin);
        } else {
            std::string rmw = opr == "+" ? "add" : (u ? "u" : "") + opr;
            emit("atomicrmw " + rmw + " ptr " + pacc.r + ", " + ty + " " + a.r + " seq_cst");
        }
    });
    br(bFin);
    label(bFin);
    Val r = op("load " + ty + ", ptr " + (n == "count" ? visto : acc), T);
    if (n == "min" || n == "max") {
        Val k = op("load i64, ptr " + visto, T_INT);
        Val vacio = op("icmp eq i64 " + k.r + ", 0", T_BOOL);
        panicIf(vacio.r, "call void @duna_panic_empty(i64 " + std::to_string(e->loc.line) + ", ptr " + str(n) + ")");
    }
    if (init) r = combinar(*init, r);
    return r;
}

// Una tubería de map sobre un slice, range o dato soa: se compila el cuerpo en una
// función que calcula un tramo [lo, hi) y el runtime reparte los tramos entre hilos.
// Con soaOut, el resultado se escribe por columnas (para un dato soa o un temporal soa).
Val CG::parallelMap(Expr* e, Slot* s, bool soaOut) {
    const Val none{"", Type::of(TK::Void)};
    if (s && s->soa != soaOut) return none;
    // Una lambda ligada a un parámetro función de una fn expandida: sin efectos, por
    // lo mismo que el cuerpo del map. (Si no tiene ligadura, no sabemos: no se reparte.)
    bool unbound = false;
    auto resolver = [&](const std::string& n) -> Expr* {
        auto it = binds.find(n);
        if (it == binds.end()) {
            unbound = true;
            return nullptr;
        }
        return it->second->f;
    };
    std::vector<Expr*> maps;
    Expr* src = e;
    while (src->k == EK::Call && !src->fn && !src->st && src->s == "map") {
        Expr* f = src->a[1].get();
        if (!(f->k == EK::Lambda || (f->k == EK::Name && f->fn && !f->fn->isInline))) return none;
        if (!parSafe(f->k == EK::Lambda ? f->a[0].get() : f, resolver) || unbound) return none;
        maps.insert(maps.begin(), f);
        src = src->a[0].get();
    }
    if (maps.empty()) return none;
    Type et = e->ty.elem(0);
    if (outOfLine(et) || et.k == TK::Enum) return none;
    bool isRange = src->k == EK::Call && !src->fn && !src->st && src->s == "range";
    bool isSoa = src->k == EK::Name && src->slot && src->slot->soa;
    if (!isRange && !isSoa && (src->ty.k != TK::Slice || outOfLine(src->ty.elem(0)))) return none;
    if (src->k == EK::Call && !isRange) {
        static const std::set<std::string> streams = {"filter", "zip", "map"};
        if (!src->fn && streams.count(src->s)) return none;
    }

    // La fuente y el tamaño, en el hilo que llama.
    Val sv, rlo, n;
    Type st;
    if (isRange) {
        rlo = src->a.size() == 1 ? intV(0) : expr(src->a[0].get());
        Val hi = expr(src->a[src->a.size() == 1 ? 0 : 1].get());
        Val d = op("sub i64 " + hi.r + ", " + rlo.r, T_INT);
        n = op("call i64 @llvm.smax.i64(i64 " + d.r + ", i64 0)", T_INT);
    } else {
        sv = isSoa ? loadSlotRaw(src->slot) : expr(src);
        st = sv.ty.elem(0);
        n = extract(sv, 1);
    }
    int esz = soaOut ? soaSize(et) : sizeOf(et);
    std::string buf;
    if (s)
        buf = op("call ptr @duna_slot_reserve(ptr " + g("wbuf.", s->name) + ", ptr " + g("wcap.", s->name) + ", i64 " +
                     std::to_string(s->arena->id) + ", i64 " + n.r + ", i64 " + std::to_string(esz) + ")",
                 T_PTR).r;
    else
        buf = op("call ptr @duna_alloc_n(i64 0, i64 " + n.r + ", i64 " + std::to_string(esz) + ")",
                 T_PTR).r;

    Val src0 = isRange ? rlo : sv;
    parallelFor({{buf, T_PTR}, n, src0}, n, [&](const std::vector<Val>& x) {
        const Val &obuf = x[0], &on = x[1], &osrc = x[2];
        loop({"%lo", T_INT}, {"%hi", T_INT}, [](const Val& i) { return std::vector<Val>{i}; },
             [&](std::vector<Val>& el, const std::string&) {
                 const Val& i = el[0];
                 Val x;
                 if (isRange) x = op("add i64 " + osrc.r + ", " + i.r, T_INT);
                 else if (isSoa) x = soaLoad(st, extract(osrc, 0).r, on.r, i.r);
                 else x = op("load " + lty(st) + ", ptr " + elemPtr(st, extract(osrc, 0).r, i.r).r, st);
                 for (Expr* f : maps) x = apply(f, {x});
                 if (soaOut) soaStore(coerce(x, et), obuf.r, on.r, i.r);
                 else emit("store " + lty(et) + " " + coerce(x, et).r + ", ptr " + elemPtr(et, obuf.r, i.r).r);
             });
    });
    return makeSlice(buf, n.r, et);
}

Val CG::collectInto(Expr* e, Slot* s) {
    if (Val v = parallelMap(e, s); !v.ty.isVoid()) return v;
    Type et = e->ty.elem(0);
    std::string elt = lty(et);
    std::string outLen = reservaLocal("i64");
    std::string buf;
    stream(
        e,
        [&](const Val& n) {
            if (s) {
                buf = op("call ptr @duna_slot_reserve(ptr " + g("wbuf.", s->name) + ", ptr " + g("wcap.", s->name) +
                             ", i64 " + std::to_string(s->arena->id) + ", i64 " + n.r + ", i64 " +
                             std::to_string(sizeOf(et)) + ")",
                         T_PTR)
                          .r;
            } else {
                Val bytes = op("mul i64 " + n.r + ", " + std::to_string(sizeOf(et)), T_INT);
                buf = op("call ptr @duna_alloc_n(i64 0, i64 " + n.r + ", i64 " + std::to_string(sizeOf(et)) + ")", T_PTR).r;
            }
            emit("store i64 0, ptr " + outLen);
        },
        [&](std::vector<Val>& el, const std::string&) {
            Val l = op("load i64, ptr " + outLen, T_INT);
            Val ep = elemPtr(et, buf, l.r);
            emit("store " + elt + " " + el[0].r + ", ptr " + ep.r);
            Val l2 = op("add i64 " + l.r + ", 1", T_INT);
            emit("store i64 " + l2.r + ", ptr " + outLen);
        });
    Val n = op("load i64, ptr " + outLen, T_INT);
    return makeSlice(buf, n.r, et);
}

// ¿Puede un fold modificar su acumulador (un diccionario) en su lugar? Sí si la
// función es anónima y, en su cuerpo, el acumulador m solo aparece:
// - como resultado (en posición final: el valor del bloque, las ramas de if y match),
//   solo o como m with [...];
// - leído sin escapar: m[k], len(m) o contains(m, k).
// Así, cuando m with [...] corre, nadie más tiene el buffer de m ni lo va a leer
// después: ni una variable, ni un struct, ni otro diccionario. Si algo redeclara m
// (let, var, un parámetro o un patrón), no se arriesga. En withs quedan los m with [...]
// finales.
bool CG::foldEnLugar(Expr* f, std::set<const Expr*>& withs, std::set<const Expr*>* lecturas) {
    if (f->k != EK::Lambda || f->params.empty()) return false;
    const std::string m = f->params[0];
    auto esM = [&](const Expr* x) { return x && x->k == EK::Name && x->s == m && !x->slot && !x->st && !x->fn; };
    std::set<const Expr*> finales;  // m o m with [...] en posición final
    std::function<void(Expr*)> cola = [&](Expr* x) {
        if (!x) return;
        if (esM(x)) finales.insert(x);
        else if (x->k == EK::With && x->isMap && esM(x->a[0].get())) {
            finales.insert(x);
            withs.insert(x);
        } else if (x->k == EK::Block && x->hasValue && !x->stmts.empty() && x->stmts.back()->k == SK::Expr)
            cola(x->stmts.back()->e.get());
        else if (x->k == EK::If) {
            if (x->a.size() > 1) cola(x->a[1].get());
            if (x->a.size() > 2) cola(x->a[2].get());
        } else if (x->k == EK::Match)
            for (size_t i = 1; i < x->a.size(); i++) cola(x->a[i].get());
    };
    cola(f->a[0].get());
    bool ok = true;
    std::function<void(const Expr*)> revisar = [&](const Expr* x) {
        if (!x || !ok) return;
        if (esM(x)) {
            if (!finales.count(x)) ok = false;
            return;
        }
        size_t desde = 0;
        if (x->k == EK::Index && !x->range && esM(x->a[0].get())) {                                // m[k]
            desde = 1;
            if (lecturas) lecturas->insert(x);
        }
        if (x->k == EK::Call && (x->s == "len" || x->s == "contains") && !x->fn && !x->a.empty() &&
            esM(x->a[0].get())) {                                                                   // len(m)
            desde = 1;
            if (lecturas && x->s == "contains") lecturas->insert(x);
        }
        if (x->k == EK::With && withs.count(x)) desde = 1;                                          // m with
        if (x->k == EK::Lambda && std::count(x->params.begin(), x->params.end(), m)) ok = false;
        // Una lambda de adentro que lee m puede compilarse aparte (un map en paralelo),
        // donde el estado del fold no se ve: entonces no se arriesga.
        if (x->k == EK::Lambda) {
            std::function<bool(const Expr*)> usa = [&](const Expr* y) {
                if (!y) return false;
                if (esM(y)) return true;
                for (auto& a : y->a)
                    if (usa(a.get())) return true;
                for (auto& s : y->stmts)
                    if (usa(s->e.get()) || usa(s->target.get())) return true;
                return false;
            };
            if (usa(x)) ok = false;
        }
        for (const Pattern& p : x->pats)
            if (std::count(p.binds.begin(), p.binds.end(), m)) ok = false;
        for (const StmtP& s : x->stmts) {
            if ((s->k == SK::Let || s->k == SK::Var) && s->name == m) ok = false;
            revisar(s->e.get());
            revisar(s->target.get());
        }
        for (size_t i = desde; i < x->a.size(); i++) revisar(x->a[i].get());
        for (const Pattern& p : x->pats) revisar(p.lit.get());
    };
    revisar(f->a[0].get());
    if (!ok) {
        withs.clear();
        if (lecturas) lecturas->clear();
    }
    return ok && !withs.empty();
}

Val CG::reduce(Expr* src, const Val& init, const std::function<Val(const Val&, std::vector<Val>&)>& step) {
    std::string ty = lty(init.ty);
    std::string acc = reservaLocal(ty);
    emit("store " + ty + " " + init.r + ", ptr " + acc);
    stream(src, [](const Val&) {},
           [&](std::vector<Val>& el, const std::string&) {
               Val a = op("load " + ty + ", ptr " + acc, init.ty);
               Val nv = step(a, el);
               emit("store " + ty + " " + nv.r + ", ptr " + acc);
           });
    return op("load " + ty + ", ptr " + acc, init.ty);
}

// Conversión entre tipos numéricos. De real a entero se trunca hacia cero (pasando
// por i64, así los valores fuera de rango dan resultados definidos al truncar).
Val CG::convert(const Val& v, const Type& to) {
    if (v.ty.k == to.k) return v;
    std::string f = lty(v.ty), t = lty(to);
    int fb = sizeOf(v.ty) * 8, tb = sizeOf(to) * 8;
    bool fu = v.ty.k == TK::U8;
    if (v.ty.isInt() && to.isInt())
        return op(std::string(tb < fb ? "trunc" : fu ? "zext" : "sext") + " " + f + " " + v.r + " to " + t, to);
    if (v.ty.isInt() && to.isFloat()) return op(std::string(fu ? "uitofp" : "sitofp") + " " + f + " " + v.r + " to " + t, to);
    if (v.ty.isFloat() && to.isFloat()) return op(std::string(tb < fb ? "fptrunc" : "fpext") + " " + f + " " + v.r + " to " + t, to);
    Val w = op("call i64 @llvm.fptosi.sat.i64." + isuf(v.ty) + "(" + f + " " + v.r + ")", T_INT);
    return to.k == TK::Int ? w : op("trunc i64 " + w.r + " to " + t, to);
}

Val CG::minmax(const std::string& n, const Val& a, const Val& b) {
    std::string t = lty(a.ty);
    if (a.ty.isFloat())
        return op("call " + t + " @llvm." + std::string(n == "min" ? "minnum" : "maxnum") + "." + isuf(a.ty) + "(" +
                      t + " " + a.r + ", " + t + " " + b.r + ")",
                  a.ty);
    std::string sign = a.ty.k == TK::U8 ? "u" : "s";
    return op("call " + t + " @llvm." + sign + n + "." + isuf(a.ty) + "(" + t + " " + a.r + ", " + t + " " + b.r + ")",
              a.ty);
}

// ---------------------------------------------------------------- biblioteca

// Imprime un valor. Dentro de structs y slices, los strings van entre comillas.
void CG::printVal(const Val& v, bool quoted) {
    if (recCall(v.ty)) {
        std::string T = lty(v.ty);
        std::string f = recFn("imprimir", v.ty, "void", {{"%v", T}}, [&] {
            printVal({"%v", v.ty}, true);
            emit("ret void");
        });
        emit("call void " + f + "(" + T + " " + v.r + ")");
        return;
    }
    switch (v.ty.k) {
        case TK::Int:
        case TK::I32:
        case TK::U8: emit("call void @duna_print_int(i64 " + convert(v, T_INT).r + ")"); break;
        case TK::Float: emit("call void @duna_print_float(double " + v.r + ")"); break;
        case TK::F32: emit("call void @duna_print_f32(float " + v.r + ")"); break;
        case TK::RawPtr: emit("call void @duna_print_ptr(ptr " + v.r + ")"); break;
        case TK::Bool: emit("call void @duna_print_bool(i1 zeroext " + v.r + ")"); break;
        case TK::Str:
            emit("call void @duna_print_" + std::string(quoted ? "quoted" : "bytes") + "(" + strArgs(v) + ")");
            break;
        case TK::Enum: {
            std::string m = enumMem(v), end = blk("fin_variante");
            Val tag = enumTag(m, v.ty);
            for (auto& var : v.ty.s->variants) {
                std::string yes = blk("variante"), no = blk("otra");
                Val c = op("icmp eq i64 " + tag.r + ", " + std::to_string(var->tag), T_BOOL);
                condBr(c.r, yes, no);
                label(yes);
                if (var->fields.empty()) emit("call void @duna_print_str(ptr " + str(var->name) + ")");
                else printVal(enumData(m, v.ty, var.get()), true);
                br(end);
                label(no);
            }
            br(end);
            label(end);
            break;
        }
        case TK::Struct: {
            const StructDecl* d = v.ty.s;
            if (d->isTuple) {  // (1, "a")
                emit("call void @duna_print_str(ptr " + str("(") + ")");
                for (size_t i = 0; i < d->fields.size(); i++) {
                    if (i) emit("call void @duna_print_str(ptr " + str(", ") + ")");
                    printVal(extract(v, (int)i), true);
                }
                emit("call void @duna_print_str(ptr " + str(")") + ")");
                break;
            }
            emit("call void @duna_print_str(ptr " + str((d->shown.empty() ? d->name : d->shown) + "(") + ")");
            for (size_t i = 0; i < d->fields.size(); i++) {
                emit("call void @duna_print_str(ptr " + str((i ? ", " : "") + d->fields[i].name + ": ") + ")");
                printVal(extract(v, (int)i), true);
            }
            emit("call void @duna_print_str(ptr " + str(")") + ")");
            break;
        }
        case TK::Slice: {
            Type et = v.ty.elem(0);
            Val p = extract(v, 0), n = extract(v, 1);
            if (isMap(v.ty)) {  // ["pan": 3, "sal": 1], o [:] si está vacío
                std::string empty = blk("dicc_vacio"), full = blk("dicc"), end = blk("fin_dicc");
                Val z = op("icmp eq i64 " + n.r + ", 0", T_BOOL);
                condBr(z.r, empty, full);
                label(empty);
                emit("call void @duna_print_str(ptr " + str("[:]") + ")");
                br(end);
                label(full);
                emit("call void @duna_print_str(ptr " + str("[") + ")");
                loop(intV(0), n,
                     [&](const Val& i) {
                         Val ep = elemPtr(et, p.r, i.r);
                         return std::vector<Val>{i, op("load " + lty(et) + ", ptr " + ep.r, et)};
                     },
                     [&](std::vector<Val>& el, const std::string&) {
                         Val first = op("icmp eq i64 " + el[0].r + ", 0", T_BOOL);
                         std::string sep = blk("sep"), item = blk("item");
                         condBr(first.r, item, sep);
                         label(sep);
                         emit("call void @duna_print_str(ptr " + str(", ") + ")");
                         br(item);
                         label(item);
                         printVal(extract(el[1], 0), true);
                         emit("call void @duna_print_str(ptr " + str(": ") + ")");
                         printVal(extract(el[1], 1), true);
                     });
                emit("call void @duna_print_str(ptr " + str("]") + ")");
                br(end);
                label(end);
                break;
            }
            emit("call void @duna_print_str(ptr " + str("[") + ")");
            loop(intV(0), n,
                 [&](const Val& i) {
                     Val ep = elemPtr(et, p.r, i.r);
                     return std::vector<Val>{i, op("load " + lty(et) + ", ptr " + ep.r, et)};
                 },
                 [&](std::vector<Val>& el, const std::string&) {
                     Val first = op("icmp eq i64 " + el[0].r + ", 0", T_BOOL);
                     std::string sep = blk("sep"), item = blk("item");
                     condBr(first.r, item, sep);
                     label(sep);
                     emit("call void @duna_print_str(ptr " + str(", ") + ")");
                     br(item);
                     label(item);
                     printVal(el[1], true);
                 });
            emit("call void @duna_print_str(ptr " + str("]") + ")");
            break;
        }
        default: break;
    }
}

Val CG::builtin(Expr* e) {
    const std::string& n = e->s;
    auto& A = e->a;
    Type T = e->ty;
    const Val none{"", Type::of(TK::Void)};

    if (n == "print") {
        for (size_t i = 0; i < A.size(); i++) {
            if (i) emit("call void @duna_print_str(ptr " + str(" ") + ")");
            printVal(expr(A[i].get()));
        }
        emit("call void @duna_print_str(ptr " + str("\n") + ")");
        return none;
    }
    if (n == "ptr") return {extract(expr(A[0].get()), 0).r, T};
    if (n == "as_slice") {
        Val p = expr(A[0].get()), c = expr(A[1].get());
        return makeSlice(p.r, c.r, T.elem(0));
    }
    if (n == "is_null") return op("icmp eq ptr " + expr(A[0].get()).r + ", null", T_BOOL);
    std::string line = std::to_string(e->loc.line);
    // Funciones del runtime que pueden fallar: (args..., i64 línea, ptr salida) → ptr error.
    auto fallible = [&](const std::string& fn, const std::string& args) {
        Type bt = T.base();
        std::string out = reservaLocal(lty(bt));
        Val err = op("call ptr @" + fn + "(" + args + ", i64 " + line + ", ptr " + out + ")", T_PTR);
        Val v = op("load " + lty(bt) + ", ptr " + out, bt);
        Val r = op("insertvalue " + lty(T) + " poison, " + lty(bt) + " " + v.r + ", 0", T);
        return op("insertvalue " + lty(T) + " " + r.r + ", ptr " + err.r + ", 1", T);
    };
    if (n == "read_file") return fallible("duna_read_file", strArgs(expr(A[0].get())));
    if (n == "read_bytes") return fallible("duna_read_bytes", strArgs(expr(A[0].get())));
    if (n == "list_dir") return fallible("duna_list_dir", strArgs(expr(A[0].get())));
    if (n == "load_sound") return fallible("duna_load_sound", strArgs(expr(A[0].get())));
    // Funciones puras del runtime: strings y slices van como (ptr, i64), int como i64 y
    // float como double. out: dejan el resultado en *out; fallible: (..., línea, out) →
    // error; line: reciben la línea (para sus fallos) y devuelven el valor.
    enum RtK { RtOut, RtFallible, RtLine, RtDirect };
    static const std::map<std::string, std::pair<std::string, RtK>> RT_PURE = {
        {"bytes", {"duna_str_bytes", RtOut}},
        {"from_bytes", {"duna_from_bytes", RtFallible}},
        {"code", {"duna_code", RtLine}},
        {"char", {"duna_char", RtOut}},
        {"chars", {"duna_chars", RtOut}},
        {"lines", {"duna_lines", RtOut}},
        {"parse_int", {"duna_parse_int_base", RtFallible}},
        {"fixed", {"duna_fixed", RtOut}},
    };
    if (auto rp = RT_PURE.find(n); rp != RT_PURE.end()) {
        std::string args;
        for (auto& a : A) {
            Val v = expr(a.get());
            std::string s = v.ty.isStr() || v.ty.k == TK::Slice ? strArgs(v)
                            : v.ty.isFloat()                    ? "double " + convert(v, T_FLOAT).r
                                                                : "i64 " + convert(v, T_INT).r;
            args += (args.empty() ? "" : ", ") + s;
        }
        const std::string& fn = rp->second.first;
        switch (rp->second.second) {
            case RtOut: return outCall(fn, args, T);
            case RtFallible: return fallible(fn, args);
            case RtLine:
                return op("call " + lty(T) + " @" + fn + "(" + args + (args.empty() ? "" : ", ") + "i64 " + line + ")", T);
            case RtDirect: return op("call " + lty(T) + " @" + fn + "(" + args + ")", T);
        }
    }
    if (n == "connect" || n == "connect_tls") {
        Val h = expr(A[0].get());
        Val port = expr(A[1].get());
        return fallible(n == "connect" ? "duna_conectar" : "duna_conectar_tls", strArgs(h) + ", i64 " + port.r);
    }
    if (n == "write_file" || n == "write_bytes" || n == "append_file") {
        Val path = expr(A[0].get());
        Val d = expr(A[1].get());  // string o []u8: { ptr, i64 }
        emit("call void @duna_" + std::string(n == "append_file" ? "append_file" : "file_write") + "(" + strArgs(path) +
             ", " + strArgs(d) + ", i64 " + line + ")");
        return none;
    }
    if (n == "exec") {
        Val prog = expr(A[0].get());
        Val args = expr(A[1].get());
        return fallible("duna_exec", strArgs(prog) + ", " + strArgs(args));
    }
    if (n == "connect_binary") {
        Val h = expr(A[0].get());
        Val port = expr(A[1].get());
        return fallible("duna_conectar_binario", strArgs(h) + ", i64 " + port.r);
    }
    if (n == "connect_stream") {
        Val h = expr(A[0].get());
        Val port = expr(A[1].get());
        return fallible("duna_conectar_flujo", strArgs(h) + ", i64 " + port.r);
    }
    if (n == "listen_stream" || n == "listen_stream_public") {
        emit("call void @duna_escuchar_flujo" + std::string(n == "listen_stream" ? "" : "_publico") + "(i64 " +
             expr(A[0].get()).r + ", i64 " + line + ")");
        return none;
    }
    if (n == "listen_binary" || n == "listen_binary_public") {
        emit("call void @duna_escuchar_binario" + std::string(n == "listen_binary" ? "" : "_publico") + "(i64 " +
             expr(A[0].get()).r + ", i64 " + line + ")");
        return none;
    }
    if (n == "send_bytes") {
        Val id = expr(A[0].get()), d = expr(A[1].get());
        emit("call void @duna_enviar_bytes(i64 " + id.r + ", " + strArgs(d) + ", i64 " + line + ")");
        return none;
    }
    if (n == "broadcast_bytes") {
        emit("call void @duna_difundir_bytes(" + strArgs(expr(A[0].get())) + ", i64 " + line + ")");
        return none;
    }
    if (n == "http_get") return fallible("duna_http_get", strArgs(expr(A[0].get())));
    if (n == "http_post") {
        Val u = expr(A[0].get()), t = expr(A[1].get()), b = expr(A[2].get());
        return fallible("duna_http_post", strArgs(u) + ", " + strArgs(t) + ", " + strArgs(b));
    }
    if (n == "http_request") {
        Val m = expr(A[0].get()), u = expr(A[1].get()), h = expr(A[2].get()), b = expr(A[3].get());
        return fallible("duna_http_request", strArgs(m) + ", " + strArgs(u) + ", " + strArgs(h) + ", " + strArgs(b));
    }
    if (n == "http_listen" || n == "http_listen_public") {
        emit("call void @duna_http_escuchar" + std::string(n == "http_listen" ? "" : "_publico") + "(i64 " +
             expr(A[0].get()).r + ", i64 " + line + ")");
        return none;
    }
    if (n == "respond") {
        Val id = expr(A[0].get()), st = expr(A[1].get()), h = expr(A[2].get()), b = expr(A[3].get());
        emit("call void @duna_http_responder(i64 " + id.r + ", i64 " + st.r + ", " + strArgs(h) + ", " + strArgs(b) + ")");
        return none;
    }
    if (n == "file_info") return fallible("duna_file_info", strArgs(expr(A[0].get())));
    if (n == "remove_file") {
        emit("call void @duna_remove_file(" + strArgs(expr(A[0].get())) + ", i64 " + line + ")");
        return none;
    }
    if (n == "rename") {
        Val de = expr(A[0].get());
        Val a = expr(A[1].get());
        emit("call void @duna_rename(" + strArgs(de) + ", " + strArgs(a) + ", i64 " + line + ")");
        return none;
    }
    if (n == "make_dir") {
        emit("call void @duna_make_dir(" + strArgs(expr(A[0].get())) + ", i64 " + line + ")");
        return none;
    }
    if (n == "file_exists") return op("call zeroext i1 @duna_file_exists(" + strArgs(expr(A[0].get())) + ")", T_BOOL);
    if (n == "play_sound") {
        emit("call void @duna_play_sound(" + strArgs(expr(A[0].get())) + ", i64 " + line + ")");
        return none;
    }
    if (n == "stop_sounds") {
        emit("call void @duna_stop_sounds()");
        return none;
    }
    if (n == "rumble") {
        std::string a[4];
        for (int i = 0; i < 4; i++) a[i] = expr(A[i].get()).r;
        emit("call void @duna_vibrar(i64 " + a[0] + ", double " + a[1] + ", double " + a[2] + ", double " + a[3] + ")");
        return none;
    }
    if (n == "disconnect") {
        emit("call void @duna_desconectar(i64 " + expr(A[0].get()).r + ")");
        return none;
    }
    if (n == "listen" || n == "listen_public") {
        emit("call void @duna_escuchar" + std::string(n == "listen" ? "" : "_publico") + "(i64 " + expr(A[0].get()).r +
             ", i64 " + line + ")");
        return none;
    }
    if (n == "send") {
        Val c = expr(A[0].get());
        emit("call void @duna_enviar(i64 " + c.r + ", " + strArgs(expr(A[1].get())) + ")");
        return none;
    }
    if (n == "broadcast") {
        emit("call void @duna_difundir(" + strArgs(expr(A[0].get())) + ")");
        return none;
    }
    if (n == "exit") {
        Val c = A.empty() ? intV(0) : expr(A[0].get());
        emit("call void @duna_exit(i64 " + c.r + ")");
        return none;
    }
    if (n == "len") {
        if (A[0]->k == EK::Name && A[0]->slot && A[0]->slot->soa) return extract(loadSlotRaw(A[0]->slot), 1);
        Val v = expr(A[0].get());
        if (v.ty.isStr()) return op("call i64 @duna_str_chars(" + strArgs(v) + ")", T_INT);
        return extract(v, 1);
    }
    if (Val r = stringBuiltin(e); !r.ty.isVoid() || n == "str") return r;
    if (n == "band" || n == "bor" || n == "bxor" || n == "bnot" || n == "shl" || n == "shr" || n == "ushr") {
        Val a = expr(A[0].get());
        std::string t = lty(T);
        if (n == "bnot") return op("xor " + t + " " + a.r + ", -1", T);
        Val b = expr(A[1].get());
        if (n == "band" || n == "bor" || n == "bxor")
            return op(std::string(n == "band" ? "and " : n == "bor" ? "or " : "xor ") + t + " " + a.r + ", " + b.r, T);
        // El desplazamiento se toma módulo el ancho (n & 63 en int): nunca es poison.
        b = convert(b, T);
        int bits = T.k == TK::Int ? 64 : T.k == TK::I32 ? 32 : 8;
        Val m = op("and " + t + " " + b.r + ", " + std::to_string(bits - 1), T);
        // u8 no tiene signo: su shr también es lógico.
        std::string ins = n == "shl" ? "shl " : (n == "ushr" || T.k == TK::U8) ? "lshr " : "ashr ";
        return op(ins + t + " " + a.r + ", " + m.r, T);
    }
    if (n == "pow" || n == "hypot") {
        Val a = convert(expr(A[0].get()), T_FLOAT), b = convert(expr(A[1].get()), T_FLOAT);
        std::string f = n == "pow" ? "@llvm.pow.f64" : "@duna_hypot";
        return op("call double " + f + "(double " + a.r + ", double " + b.r + ")", T_FLOAT);
    }
    if (n == "atan2") {
        Val y = convert(expr(A[0].get()), T_FLOAT), x = convert(expr(A[1].get()), T_FLOAT);
        return op("call double @llvm.atan2.f64(double " + y.r + ", double " + x.r + ")", T_FLOAT);
    }
    if (n == "window") {
        Val t = expr(A[0].get());
        Val w = expr(A[1].get()), h = expr(A[2].get());
        emit("call void @duna_ventana(" + strArgs(t) + ", i64 " + w.r + ", i64 " + h.r + ", i64 " +
             std::to_string(e->loc.line) + ")");
        return none;
    }
    if (n == "capture_mouse") {
        emit("call void @duna_capturar_raton(i1 zeroext " + expr(A[0].get()).r + ")");
        return none;
    }
    if ((n == "int" || n == "float" || n == "abs" || n == "sqrt" || n == "i32" || n == "u8" || n == "f32" || n == "sin" ||
         n == "cos" || n == "tan" || n == "floor" || n == "exp" || n == "log" || n == "log10" || n == "round" ||
         n == "ceil") &&
        !e->ty.fallible) {
        Val v = expr(A[0].get());
        if (n == "abs") {
            if (v.ty.k == TK::U8) return v;
            std::string t = lty(v.ty);
            return v.ty.isFloat() ? op("call " + t + " @llvm.fabs." + isuf(v.ty) + "(" + t + " " + v.r + ")", T)
                                  : op("call " + t + " @llvm.abs." + isuf(v.ty) + "(" + t + " " + v.r + ", i1 false)", T);
        }
        if (n == "sqrt" || n == "sin" || n == "cos" || n == "tan" || n == "floor" || n == "exp" || n == "log" ||
            n == "log10" || n == "round" || n == "ceil") {
            v = convert(v, T);
            return op("call " + lty(T) + " @llvm." + n + "." + isuf(T) + "(" + lty(T) + " " + v.r + ")", T);
        }
        return convert(v, T);
    }
    if (n == "min" || n == "max") {
        if (A.size() == 2) return minmax(n, expr(A[0].get()), expr(A[1].get()));
        if (Val v = parallelReduce(e, n, T); !v.ty.isVoid()) return v;
        // Reducción: el primer elemento inicia el acumulador; un flujo vacío es un error.
        std::string seen = reservaLocal("i1");
        emit("store i1 false, ptr " + seen);
        Val r = reduce(A[0].get(), zeroOf(T), [&](const Val& acc, std::vector<Val>& el) {
            Val s = op("load i1, ptr " + seen, T_BOOL);
            Val m = minmax(n, acc, el[0]);
            emit("store i1 true, ptr " + seen);
            return op("select i1 " + s.r + ", " + lty(T) + " " + m.r + ", " + lty(T) + " " + el[0].r, T);
        });
        Val s = op("load i1, ptr " + seen, T_BOOL);
        Val empty = op("xor i1 " + s.r + ", true", T_BOOL);
        panicIf(empty.r, "call void @duna_panic_empty(i64 " + std::to_string(e->loc.line) + ", ptr " + str(n) + ")");
        return r;
    }
    if (n == "assert") {
        Val c = expr(A[0].get());
        std::string bad = blk("assert_falla"), ok = blk("assert_ok");
        condBr(c.r, ok, bad);
        label(bad);
        // El informe: la condición como está escrita y, si es una comparación, los dos
        // valores (se vuelven a calcular: solo pasa cuando falla).
        emit("call void @duna_capture_begin()");
        emit("call void @duna_print_str(ptr " + str(M("línea ") + line + ": assert(" + e->srcText + ")") + ")");
        Expr* cond = A[0].get();
        static const std::set<std::string> cmp = {"==", "!=", "<", "<=", ">", ">="};
        if (cond->k == EK::Binary && cmp.count(cond->s)) {
            Val l = expr(cond->a[0].get());
            Val r = expr(cond->a[1].get());
            if (cond->s == "==") {
                emit("call void @duna_print_str(ptr " + str(M(": esperaba ")) + ")");
                printVal(r, true);
                emit("call void @duna_print_str(ptr " + str(M(", fue ")) + ")");
                printVal(l, true);
            } else {
                emit("call void @duna_print_str(ptr " + str(M(": a la izquierda ")) + ")");
                printVal(l, true);
                emit("call void @duna_print_str(ptr " + str(M(", a la derecha ")) + ")");
                printVal(r, true);
            }
        }
        if (A.size() == 2) {
            emit("call void @duna_print_str(ptr " + str(" (") + ")");
            printVal(expr(A[1].get()));
            emit("call void @duna_print_str(ptr " + str(")") + ")");
        }
        std::string o = reservaLocal("{ ptr, i64 }");
        emit("call void @duna_capture_end(ptr " + o + ")");
        Val text = op("load { ptr, i64 }, ptr " + o, T_STR);
        emit("call void @duna_assert_fail(" + strArgs(text) + ")");
        emit("unreachable");
        label(ok);
        return none;
    }
    if (n == "chunks") {
        Val xs = expr(A[0].get());
        Val k = expr(A[1].get());
        Type et = xs.ty.elem(0);
        return outCall("duna_chunks", "ptr " + extract(xs, 0).r + ", i64 " + extract(xs, 1).r + ", i64 " +
                                          std::to_string(sizeOf(et)) + ", i64 " + k.r + ", i64 " + line, T);
    }
    if (n == "sort" || n == "sort_by" || n == "sort_desc" || n == "unique" || n == "group_by" || n == "min_by" ||
        n == "max_by") {
        Val xs = expr(A[0].get());
        Type et = xs.ty.elem(0), kt = e->keyTy;
        Val p = extract(xs, 0), len = extract(xs, 1);
        std::string kp = p.r;
        if (A.size() == 2) {  // las claves: f(x) de cada elemento, en un buffer temporal
            Val bytes = op("mul i64 " + len.r + ", " + std::to_string(sizeOf(kt)), T_INT);
            kp = op("call ptr @duna_alloc_n(i64 0, i64 " + len.r + ", i64 " + std::to_string(sizeOf(kt)) + ")", T_PTR).r;
            Expr* f = A[1].get();
            loop(intV(0), len,
                 [&](const Val& i) {
                     Val ep = elemPtr(et, p.r, i.r);
                     return std::vector<Val>{op("load " + lty(et) + ", ptr " + ep.r, et), i};
                 },
                 [&](std::vector<Val>& el, const std::string&) {
                     Val k = coerce(apply(f, {el[0]}), kt);
                     emit("store " + lty(kt) + " " + k.r + ", ptr " + elemPtr(kt, kp, el[1].r).r);
                 });
        }
        std::string ks = "ptr " + kp + ", i64 " + std::to_string(sizeOf(kt)) + ", ptr " + str(desc(kt));
        std::string elems = "ptr " + p.r + ", i64 " + len.r + ", i64 " + std::to_string(sizeOf(et));
        if (n == "unique") return outCall("duna_unique", elems + ", ptr " + str(desc(kt)), T);
        if (n == "min_by" || n == "max_by") {
            Val i = op("call i64 @duna_arg_extremo(ptr " + kp + ", i64 " + len.r + ", i64 " + std::to_string(sizeOf(kt)) +
                           ", ptr " + str(desc(kt)) + ", i1 " + (n == "max_by" ? "true" : "false") + ", i64 " + line +
                           ", ptr " + str(n) + ")",
                       T_INT);
            return op("load " + lty(et) + ", ptr " + elemPtr(et, p.r, i.r).r, et);
        }
        if (n == "group_by") {
            Type ent = T.elem(0);
            Val off = op("ptrtoint ptr getelementptr (" + lty(ent) + ", ptr null, i32 0, i32 1) to i64", T_INT);
            return outCall("duna_group_by", elems + ", " + ks + ", i64 " + std::to_string(sizeOf(ent)) + ", i64 " + off.r, T);
        }
        return outCall("duna_sort", elems + ", " + ks + ", i1 " + (n == "sort_desc" ? "true" : "false"), T);
    }
    if (n == "sum" || n == "count")
        if (Val v = parallelReduce(e, n, T); !v.ty.isVoid()) return v;
    if (n == "sum")
        return reduce(A[0].get(), zeroOf(T), [&](const Val& acc, std::vector<Val>& el) {
            return arith("+", acc, el[0], e->loc.line);
        });
    if (n == "count")
        return reduce(A[0].get(), intV(0), [&](const Val& acc, std::vector<Val>&) {
            return op("add i64 " + acc.r + ", 1", T);
        });
    if (n == "fold") {
        Val init = expr(A[1].get());
        if (Val v = parallelReduce(e, n, T, &init); !v.ty.isVoid()) return v;
        Expr* f = A[2].get();
        // Un diccionario que se va armando (m with [...]): si la función no deja escapar
        // el acumulador, el fold lo modifica en su lugar (duna_map_merge_owned).
        std::set<const Expr*> enLugar, lecturas;
        std::string estado;  // MapPropio del runtime: 6 palabras, en cero
        if (isMap(init.ty) && foldEnLugar(f, enLugar, &lecturas)) {
            estado = reservaLocal("[6 x i64]");
            emit("store [6 x i64] zeroinitializer, ptr " + estado);
            for (const Expr* w : enLugar) withEnLugar[w] = estado;
            for (const Expr* l : lecturas) lecturaEnLugar[l] = estado;
        } else if (init.ty.k == TK::Slice && !isMap(init.ty) && foldEnLugar(f, enLugar, nullptr)) {
            // Un slice que se va cambiando (acc with [i: x]): se copia una vez y después
            // cada with escribe en esa copia, que solo el fold ve.
            Type et = init.ty.elem(0);
            Val p = extract(init, 0), n = extract(init, 1);
            Val bytes = op("mul i64 " + n.r + ", " + std::to_string(sizeOf(et)), T_INT);
            Val buf = op("call ptr @duna_alloc_n(i64 0, i64 " + n.r + ", i64 " + std::to_string(sizeOf(et)) + ")", T_PTR);
            emit("call void @llvm.memcpy.p0.p0.i64(ptr " + buf.r + ", ptr " + p.r + ", i64 " + bytes.r + ", i1 false)");
            init = makeSlice(buf.r, n.r, et);
            for (const Expr* w : enLugar) withSliceEnLugar.insert(w);
        }
        Val r = reduce(A[0].get(), init, [&](const Val& acc, std::vector<Val>& el) {
            std::vector<Val> args{acc};
            args.insert(args.end(), el.begin(), el.end());
            return apply(f, args);
        });
        for (const Expr* w : enLugar) withEnLugar.erase(w), withSliceEnLugar.erase(w);
        for (const Expr* l : lecturas) lecturaEnLugar.erase(l);
        if (!estado.empty()) r = outCall("duna_map_owned_end", mapArgs(r) + ", ptr " + estado, r.ty);
        return r;
    }
    return none;  // map/filter/zip/range se manejan como flujos
}

// str, funciones de texto, e int(s) / float(s). Devuelve void si no es una de ellas.
Val CG::stringBuiltin(Expr* e) {
    const std::string& n = e->s;
    auto& A = e->a;
    if (n == "str") {
        Val v = expr(A[0].get());
        if (v.ty.isStr()) return v;
        if (v.ty.isInt()) return outCall("duna_str_int", "i64 " + convert(v, T_INT).r, T_STR);
        // Lo mismo que imprimiría print, capturado en un string.
        emit("call void @duna_capture_begin()");
        printVal(v);
        return outCall("duna_capture_end", "", T_STR);
    }
    if ((n == "contains" || n == "remove" || n == "keys" || n == "values") && isMap(A[0]->ty)) {
        Val m = expr(A[0].get());
        if (n == "contains" || n == "remove") {
            std::string kp = keyPtr(expr(A[1].get()));
            if (n == "remove") return outCall("duna_map_remove", mapArgs(m) + ", ptr " + kp, e->ty);
            auto en = lecturaEnLugar.find(e);
            Val i = en != lecturaEnLugar.end()
                        ? op("call i64 @duna_map_owned_find(ptr " + en->second + ", " + mapArgs(m) + ", ptr " + kp + ")", T_INT)
                        : op("call i64 @duna_map_find(" + mapArgs(m) + ", ptr " + kp + ")", T_INT);
            return op("icmp sge i64 " + i.r + ", 0", T_BOOL);
        }
        Type et = m.ty.elem(0);
        int f = n == "keys" ? 0 : 1;
        Val off = op("ptrtoint ptr getelementptr (" + lty(et) + ", ptr null, i32 0, i32 " + std::to_string(f) +
                         ") to i64",
                     T_INT);
        Val p = extract(m, 0), len = extract(m, 1);
        return outCall("duna_map_column",
                       "ptr " + p.r + ", i64 " + len.r + ", i64 " + std::to_string(sizeOf(et)) + ", i64 " + off.r +
                           ", i64 " + std::to_string(sizeOf(et.s->fields[f].ty)),
                       e->ty);
    }
    static const std::set<std::string> toStr = {"trim", "upper", "lower", "replace", "split", "find", "program_path"};
    static const std::set<std::string> toBool = {"contains", "starts_with", "ends_with"};
    if (toStr.count(n) || toBool.count(n)) {
        std::string args;
        for (auto& a : A) args += (args.empty() ? "" : ", ") + strArgs(expr(a.get()));
        if (toBool.count(n)) return op("call zeroext i1 @duna_str_" + n + "(" + args + ")", T_BOOL);
        if (n == "find") return op("call i64 @duna_str_find(" + args + ")", T_INT);
        return outCall("duna_str_" + n, args, e->ty);
    }
    if (n == "join") {
        Val xs = expr(A[0].get());
        Val sep = expr(A[1].get());
        Val p = extract(xs, 0), len = extract(xs, 1);
        return outCall("duna_str_join", "ptr " + p.r + ", i64 " + len.r + ", " + strArgs(sep), T_STR);
    }
    if ((n == "int" || n == "float") && e->ty.fallible) {
        Val s = expr(A[0].get());
        Type bt = e->ty.base();
        std::string out = reservaLocal(lty(bt));
        Val err = op("call ptr @duna_parse_" + n + "(" + strArgs(s) + ", i64 " + std::to_string(e->loc.line) +
                         ", ptr " + out + ")",
                     T_PTR);
        Val v = op("load " + lty(bt) + ", ptr " + out, bt);
        Val r = op("insertvalue " + lty(e->ty) + " poison, " + lty(bt) + " " + v.r + ", 0", e->ty);
        return op("insertvalue " + lty(e->ty) + " " + r.r + ", ptr " + err.r + ", 1", e->ty);
    }
    return {"", Type::of(TK::Void)};
}

// ---------------------------------------------------------------- instrucciones

void CG::stmt0(Stmt* s) {
    switch (s->k) {
        case SK::Let: {
            Val v = expr(s->e.get());
            if (!s->declTy.isVoid()) v = coerce(v, s->declTy);
            scopes.back()[s->name] = v;
            break;
        }
        case SK::Var: {
            Val v = expr(s->e.get());
            if (!s->declTy.isVoid()) v = coerce(v, s->declTy);
            std::string p = reservaLocal(lty(v.ty));
            emit("store " + lty(v.ty) + " " + v.r + ", ptr " + p);
            Val r{p, v.ty, true};
            scopes.back()[s->name] = r;
            break;
        }
        case SK::Assign:
            if (s->toVar) {
                Val v = expr(s->e.get());
                for (auto it = scopes.rbegin(); it != scopes.rend(); ++it) {
                    auto f = it->find(s->name);
                    if (f == it->end()) continue;
                    emit("store " + lty(f->second.ty) + " " + coerce(v, f->second.ty).r + ", ptr " + f->second.r);
                    break;
                }
            } else {
                assignSlot(s->slot, s->e.get());
            }
            break;
        case SK::Expr: expr(s->e.get()); break;
        case SK::Store: {
            Val b = expr(s->target->a[0].get());
            Val i = expr(s->target->a[1].get());
            Type et = b.ty.elem(0);
            Val v = coerce(expr(s->e.get()), et);
            Val p = elemPtr(et, b.r, i.r);
            emit("store " + lty(et) + " " + v.r + ", ptr " + p.r);
            break;
        }
        case SK::Load:
            if (s->e)
                emit("call void " + g("loadfrom.", s->arena->name) + "(" + strArgs(expr(s->e.get())) + ", i64 " +
                     std::to_string(s->loc.line) + ")");
            else
                emit("call void " + g("load.", s->arena->name) + "()");
            if (curProc) syncWork(s->arena, true);
            break;
        case SK::Unload:
            if (s->e) {  // guarda "Nombre = valor" por cada dato, y escribe el archivo de una vez
                Val path = expr(s->e.get());
                emit("call void @duna_capture_begin()");
                emit("call void @duna_print_str(ptr " + str("// duna: guardado 1\n") + ")");  // versión del formato
                for (auto& sl : s->arena->slots) {
                    emit("call void @duna_print_str(ptr " + str(bare(sl->name) + " = ") + ")");
                    printVal(loadSlot(sl.get()), true);
                    emit("call void @duna_print_str(ptr " + str("\n") + ")");
                }
                std::string o = reservaLocal("{ ptr, i64 }");
                emit("call void @duna_capture_end(ptr " + o + ")");
                Val text = op("load { ptr, i64 }, ptr " + o, T_STR);
                emit("call void @duna_file_write(" + strArgs(path) + ", " + strArgs(text) + ", i64 " +
                     std::to_string(s->loc.line) + ")");
            }
            emit("call void @duna_arena_unload(i64 " + std::to_string(s->arena->id) + ")");
            if (curProc) syncWork(s->arena, false);
            break;
        case SK::Start:
            emit("call void @duna_start(i64 " + std::to_string(s->proc->order) + ", i64 " +
                 std::to_string((int)s->onError) + ")");
            break;
        case SK::Stop: emit("call void @duna_stop(i64 " + std::to_string(s->proc->order) + ")"); break;
    }
}

// ---------------------------------------------------------------- declaraciones

void CG::genConstFija(FnDecl* f) {
    std::string T = lty(f->ret);
    globals += g("const.", f->name) + " = internal global " + T + " zeroinitializer\n";
    globals += g("constok.", f->name) + " = internal global i1 false\n";
    beginFn();
    std::string hecho = blk("hecho"), calc = blk("calcular");
    Val ok = op("load i1, ptr " + g("constok.", f->name), T_BOOL);
    condBr(ok.r, hecho, calc);
    label(calc);
    Val v = op("call " + T + " " + g("fn.", f->name) + "()", f->ret);
    Val bytes = extraBytes(v);
    Val buf = op("call ptr @duna_alloc_fijo(i64 " + bytes.r + ")", T_PTR);
    std::string cur = reservaLocal("ptr");
    emit("store ptr " + buf.r + ", ptr " + cur);
    Val fija = relocate(v, cur);
    emit("store " + T + " " + fija.r + ", ptr " + g("const.", f->name));
    emit("store i1 true, ptr " + g("constok.", f->name));
    emit("ret " + T + " " + fija.r);
    label(hecho);
    Val r = op("load " + T + ", ptr " + g("const.", f->name), f->ret);
    emit("ret " + T + " " + r.r);
    endFn("define internal " + T + " " + g("constget.", f->name) + "()");
}

// Al empezar (un solo hilo): así los procesos solo leen las constantes ya hechas.
void CG::initConstsFijas() {
    for (auto& f : P.fns)
        if (constFija(f.get())) op("call " + lty(f->ret) + " " + g("constget.", f->name) + "()", f->ret);
}

void CG::genFn(FnDecl* f) {
    if (f->isInline) return;  // se expande en cada llamada
    if (f->isGeneric()) return;  // plantilla: se generan sus versiones
    if (f->isExtern) {
        // Dos módulos pueden declarar la misma función de C: se declara una vez.
        if (!externsDeclared.insert(f->cname.empty() ? f->name : f->cname).second) return;
        std::string ps;
        for (size_t i = 0; i < f->params.size(); i++) {
            if (i) ps += ", ";
            ps += lty(f->params[i].ty) + (f->params[i].ty.k == TK::Bool || f->params[i].ty.k == TK::U8 ? " zeroext" : "");
        }
        // El atributo del resultado va antes del tipo: declare zeroext i1 @f(...)
        std::string ret = (f->ret.k == TK::Bool || f->ret.k == TK::U8 ? "zeroext " : "") + lty(f->ret);
        funcs += "declare " + ret + " @\"" + (f->cname.empty() ? f->name : f->cname) + "\"(" + ps + ")\n\n";
        return;
    }
    beginFn();
    dbgBegin(f->name, "fn." + f->name, f->loc);
    // Los parámetros viven en variables: una llamada a sí misma en posición de cola
    // los reemplaza y vuelve al principio (recursión de cola garantizada, sin pila).
    std::string params;
    tailParams.clear();
    for (size_t i = 0; i < f->params.size(); i++) {
        if (i) params += ", ";
        std::string r = "%a" + std::to_string(i);
        params += lty(f->params[i].ty) + " " + r;
        std::string slot = reservaLocal(lty(f->params[i].ty));
        emit("store " + lty(f->params[i].ty) + " " + r + ", ptr " + slot);
        scopes.back()[f->params[i].name] = {slot, f->params[i].ty, true};
        tailParams.push_back(slot);
    }
    tailStart = blk("inicio");
    markTail(f->body.get());
    // Si la fn se llama a sí misma en posición de cola y sus parámetros no tienen
    // punteros adentro (números, structs de números, textos y slices de eso), cada
    // vuelta libera lo que reservó, salvo los argumentos de la siguiente.
    tailMarca.clear();
    tailGuardar.clear();
    std::function<bool(const Expr*)> llamaCola = [&](const Expr* x) {
        if (!x) return false;
        if (x->k == EK::Call && x->tail && x->fn == f && !x->inlineTail) return true;
        for (auto& a : x->a)
            if (llamaCola(a.get())) return true;
        for (auto& s : x->stmts)
            if (llamaCola(s->e.get())) return true;
        return false;
    };
    auto plano = [](const Type& t) {
        return !t.fallible && t.k != TK::RawPtr && t.k != TK::Ptr && t.k != TK::Stream && !outOfLine(t);
    };
    bool libera = llamaCola(f->body.get());
    std::vector<std::pair<std::string, int>> guardar;
    for (size_t i = 0; libera && i < f->params.size(); i++) {
        const Type& t = f->params[i].ty;
        if (f->params[i].isFn || plano(t)) continue;
        if (!t.fallible && t.k == TK::Str) guardar.push_back({tailParams[i], 1});
        else if (!t.fallible && t.k == TK::Slice && t.width != 2 && plano(t.elem(0))) guardar.push_back({tailParams[i], sizeOf(t.elem(0))});
        else libera = false;
    }
    if (libera && !guardar.empty() && guardar.size() <= 16) {
        tailMarca = reservaLocal("[4 x i64]");
        tailGuardar = guardar;
    }
    // La marca se toma una vez, al entrar: cada vuelta vuelve a ese piso y los
    // argumentos de la vuelta anterior (ya reemplazados) se pisan.
    if (!tailMarca.empty()) emit("call void @duna_scratch_mark(ptr " + tailMarca + ")");
    br(tailStart);
    label(tailStart);
    curFn = f;
    Val v = coerce(expr(f->body.get()), f->ret);
    emit("ret " + lty(f->ret) + " " + v.r);
    endFn("define internal " + lty(f->ret) + " " + g("fn.", f->name) + "(" + params + ")");
}

// Cuántas veces se puede asignar cada dato en un cuerpo (dentro de una función
// anónima cuenta como muchas: puede ejecutarse una vez por elemento).
static void countAssigns(Expr* e, std::map<Slot*, int>& n, int mult) {
    if (!e) return;
    if (e->k == EK::Lambda) mult = 2;
    for (auto& a : e->a) countAssigns(a.get(), n, mult);
    for (auto& s : e->stmts) {
        if (s->k == SK::Assign && s->slot) n[s->slot] += mult;
        countAssigns(s->e.get(), n, mult);
    }
}

void CG::genProcess(Process* pr) {
    beginFn();
    dbgBegin(pr->name, "proc." + pr->name, pr->loc);
    curProc = pr;
    std::map<Slot*, int> nAssign;
    countAssigns(pr->body.get(), nAssign, 1);
    if (pr->implicitTarget) nAssign[pr->implicitTarget]++;
    if (Slot* es = pr->eachSlot; es && (hasStr(es->ty) || es->ty.k == TK::Slice)) {
        // El evento llega como registro: corrige sus punteros (posiciones relativas).
        std::string gl = g("each." + pr->name + ".", es->name);
        Val base = op("load ptr, ptr " + g("eachbase." + pr->name + ".", es->name), T_PTR);
        Val v = op("load " + lty(es->ty) + ", ptr " + gl, es->ty);
        emit("store " + lty(es->ty) + " " + fixup(v, base.r).r + ", ptr " + gl);
    }
    if (pr->background) {
        genBackground(pr);
    } else {
        for (Slot* s : P.slots) {
            if (!pr->writable.count(s)) continue;
            Work w;
            w.val = reservaLocal(lty(s->ty));
            w.dirty = reservaLocal("i1");
            w.direct = s->ty.k == TK::Slice && nAssign[s] == 1;
            Val cur = op("load " + lty(s->ty) + ", ptr " + g("slot.", s->name), s->ty);
            emit("store " + lty(s->ty) + " " + cur.r + ", ptr " + w.val);
            emit("store i1 false, ptr " + w.dirty);
            if (s->ty.k == TK::Slice && !s->soa) {
                w.appendFrom = reservaLocal("i64");
                emit("store i64 -1, ptr " + w.appendFrom);
            }
            work[s] = w;
        }
        if (pr->implicitTarget) {
            assignSlot(pr->implicitTarget, pr->body.get());
        } else {
            expr(pr->body.get());
        }
        // Publicación: todo lo que el proceso escribió, junto, al terminar.
        for (Slot* s : P.slots) {
            auto it = work.find(s);
            if (it == work.end()) continue;
            Val d = op("load i1, ptr " + it->second.dirty, T_BOOL);
            std::string yes = blk("publica"), no = blk("sigue");
            condBr(d.r, yes, no);
            label(yes);
            Val v = op("load " + lty(s->ty) + ", ptr " + it->second.val, s->ty);
            publish(s, v, false, it->second.appendFrom);
            br(no);
            label(no);
        }
        emit("ret void");
        endFn("define internal void " + g("proc.", pr->name) + "()");
    }

    if (Trigger* w = pr->whenTrigger()) {
        beginFn();
        Val c = expr(w->cond.get());
        emit("ret i1 " + c.r);
        endFn("define internal zeroext i1 " + g("guard.", pr->name) + "()");
    }
}

// Un proceso de fondo se genera en tres funciones:
//   proc.X      (hilo principal, en su oleada) copia en un registro los datos que lee
//               y los que escribe, y le entrega el trabajo al runtime;
//   bgcalc.X    (otro hilo) corre el cuerpo leyendo del registro, y deja ahí lo que
//               escribió;
//   bgcommit.X  (hilo principal, en la oleada del resultado) lo publica.
// Las copias viven en la memoria del trabajo, que el runtime libera al publicar.
void CG::genBackground(Process* pr) {
    std::vector<Slot*> snap, res;
    for (Slot* s : P.slots) {
        if (pr->readable.count(s) || pr->writable.count(s)) snap.push_back(s);
        if (pr->writable.count(s)) res.push_back(s);
    }
    std::string T = "{ ";
    bool first = true;
    auto add = [&](const std::string& t) {
        T += (first ? "" : ", ") + t;
        first = false;
    };
    for (Slot* s : snap) add(lty(s->ty));
    for (Slot* s : res) add(lty(s->ty));
    for (size_t j = 0; j < res.size(); j++) add("i1");
    if (first) add("i8");
    T += " }";
    auto field = [&](const std::string& rec, size_t i) {
        return op("getelementptr inbounds " + T + ", ptr " + rec + ", i32 0, i32 " + std::to_string(i), T_PTR).r;
    };
    auto snapIx = [&](Slot* s) { return (size_t)(std::find(snap.begin(), snap.end(), s) - snap.begin()); };
    std::string idx = std::to_string(pr->order);

    // Lanzar: el runtime devuelve null si el proceso ya tiene un trabajo en curso.
    Val sz = op("ptrtoint ptr getelementptr (" + T + ", ptr null, i32 1) to i64", T_INT);
    Val rec = op("call ptr @duna_bg_begin(i64 " + idx + ", i64 " + sz.r + ")", T_PTR);
    Val busy = op("icmp eq ptr " + rec.r + ", null", T_BOOL);
    std::string go = blk("lanza"), done = blk("listo");
    condBr(busy.r, done, go);
    label(go);
    std::vector<Val> vals;
    Val extra = intV(0);
    for (Slot* s : snap) {
        Val v = loadSlotRaw(s);  // el valor publicado (o el evento de each)
        vals.push_back(v);
        if (outOfLine(s->ty)) extra = op("add i64 " + extra.r + ", " + extraBytes(v).r, T_INT);
    }
    Val buf = op("call ptr @duna_alloc(i64 0, i64 " + extra.r + ")", T_PTR);
    std::string cursor = reservaLocal("ptr");
    emit("store ptr " + buf.r + ", ptr " + cursor);
    for (size_t i = 0; i < snap.size(); i++) {
        Val v = outOfLine(snap[i]->ty) ? relocate(vals[i], cursor) : vals[i];
        emit("store " + lty(snap[i]->ty) + " " + v.r + ", ptr " + field(rec.r, i));
    }
    emit("call void @duna_bg_launch(i64 " + idx + ", ptr " + rec.r + ", ptr " + g("bgcalc.", pr->name) + ", ptr " +
         g("bgcommit.", pr->name) + ")");
    br(done);
    label(done);
    emit("ret void");
    endFn("define internal void " + g("proc.", pr->name) + "()");

    // Calcular: como un proceso normal, pero lee del registro y no publica.
    beginFn();
    curProc = pr;
    std::vector<std::string> ptrs;
    for (size_t i = 0; i < snap.size() + 2 * res.size(); i++) ptrs.push_back(field("%rec", i));
    for (size_t i = 0; i < snap.size(); i++)
        if (!pr->writable.count(snap[i])) bgSnap[snap[i]] = ptrs[i];
    for (Slot* s : res) {
        Work w;
        w.val = reservaLocal(lty(s->ty));
        w.dirty = reservaLocal("i1");
        Val cur = op("load " + lty(s->ty) + ", ptr " + ptrs[snapIx(s)], s->ty);
        emit("store " + lty(s->ty) + " " + cur.r + ", ptr " + w.val);
        emit("store i1 false, ptr " + w.dirty);
        work[s] = w;
    }
    if (pr->implicitTarget) assignSlot(pr->implicitTarget, pr->body.get());
    else expr(pr->body.get());
    for (size_t j = 0; j < res.size(); j++) {
        Work& w = work.at(res[j]);
        Val v = op("load " + lty(res[j]->ty) + ", ptr " + w.val, res[j]->ty);
        emit("store " + lty(res[j]->ty) + " " + v.r + ", ptr " + ptrs[snap.size() + j]);
        Val d = op("load i1, ptr " + w.dirty, T_BOOL);
        emit("store i1 " + d.r + ", ptr " + ptrs[snap.size() + res.size() + j]);
    }
    emit("ret void");
    endFn("define internal void " + g("bgcalc.", pr->name) + "(ptr %rec)");

    // Publicar: en el hilo principal, todo junto, como al final de un proceso normal.
    beginFn();
    for (size_t j = 0; j < res.size(); j++) {
        Val d = op("load i1, ptr " + field("%rec", snap.size() + res.size() + j), T_BOOL);
        std::string yes = blk("publica"), no = blk("sigue");
        condBr(d.r, yes, no);
        label(yes);
        Val v = op("load " + lty(res[j]->ty) + ", ptr " + field("%rec", snap.size() + j), res[j]->ty);
        publish(res[j], v, false);
        br(no);
        label(no);
    }
    emit("ret void");
    endFn("define internal void " + g("bgcommit.", pr->name) + "(ptr %rec)");
}

// Descripción de un tipo para el lector de archivos del runtime:
// i int, f float, b bool, s string, [X slice, (campo:X,campo:X) struct.
// El descriptor de un tipo para el runtime (leer arenas de un archivo, comparar
// claves). En un tipo recursivo, "@n;" es el tipo cuyo descriptor empieza n
// caracteres antes de la '@': Nodo { hijos: []Nodo } es "(hijos:[@8;)".
static void descInto(const Type& t, std::string& o, std::vector<std::pair<const StructDecl*, size_t>>& abiertos) {
    if ((t.k == TK::Struct || t.k == TK::Enum) && t.s)
        for (auto& [d, at] : abiertos)
            if (d == t.s) {
                o += "@" + std::to_string(o.size() - at) + ";";
                return;
            }
    switch (t.k) {
        case TK::Int: o += "i"; return;
        case TK::Float: o += "f"; return;
        case TK::I32: o += "w"; return;
        case TK::U8: o += "u"; return;
        case TK::F32: o += "g"; return;
        case TK::Bool: o += "b"; return;
        case TK::Str: o += "s"; return;
        case TK::Slice:
            o += isMap(t) ? "{" : "[";
            descInto(t.elem(0), o, abiertos);
            return;
        case TK::Enum: {  // <Circulo(r:f)|Vacio()>
            abiertos.push_back({t.s, o.size()});
            o += "<";
            for (size_t i = 0; i < t.s->variants.size(); i++) {
                o += (i ? "|" : "") + bare(t.s->variants[i]->name);
                descInto(Type::structOf(t.s->variants[i].get()), o, abiertos);
            }
            o += ">";
            abiertos.pop_back();
            return;
        }
        case TK::Struct: {
            abiertos.push_back({t.s, o.size()});
            o += "(";
            for (size_t i = 0; i < t.s->fields.size(); i++) {
                o += (i ? "," : "") + t.s->fields[i].name + ":";
                descInto(t.s->fields[i].ty, o, abiertos);
            }
            o += ")";
            abiertos.pop_back();
            return;
        }
        default: o += "?"; return;
    }
}

static std::string desc(const Type& t) {
    std::string o;
    std::vector<std::pair<const StructDecl*, size_t>> abiertos;
    descInto(t, o, abiertos);
    return o;
}

void CG::genLoad(Arena* a) {
    genLoad(a, false);
    genLoad(a, true);
}

// El estado de un programa son las arenas que escriben sus procesos; las demás
// (texturas, un nivel ya calculado) se recalculan. Es lo que conserva la recarga
// en caliente (dunac run --live).
static bool esEstado(Arena* a) {
    for (auto& s : a->slots)
        if (!s->writers.empty()) return true;
    return false;
}

void CG::genLoad(Arena* a, bool fromFile) {
    beginFn();
    if (!fromFile && esEstado(a)) {  // con --live, la primera carga lee lo que guardó la versión anterior
        std::string o = reservaLocal("{ ptr, i64 }");
        Val t = op("call zeroext i1 @duna_vivo_tomar(i64 " + std::to_string(a->id) + ", ptr " + str(a->name) + ", ptr " +
                       o + ")",
                   T_BOOL);
        std::string si = blk("vivo"), no = blk("cargar");
        condBr(t.r, si, no);
        label(si);
        Val path = op("load { ptr, i64 }, ptr " + o, T_STR);
        emit("call void " + g("loadfrom.", a->name) + "(" + strArgs(path) + ", i64 0)");
        emit("ret void");
        label(no);
    }
    emit("call void @duna_arena_load(i64 " + std::to_string(a->id) + ")");
    for (auto& s : a->slots) {
        if (s->ty.k == TK::Slice) {
            emit("store { ptr, i64 } zeroinitializer, ptr " + g("slot.", s->name));
            emit("store i64 0, ptr " + g("cap.", s->name));
            emit("store ptr null, ptr " + g("wbuf.", s->name));
            emit("store i64 0, ptr " + g("wcap.", s->name));
        }
        if (hasStr(s->ty)) {
            for (const char* b : {"sbuf.", "wsbuf."}) emit("store ptr null, ptr " + g(b, s->name));
            for (const char* c : {"scap.", "wscap."}) emit("store i64 0, ptr " + g(c, s->name));
            if (s->ty.k == TK::Slice) emit("store i64 0, ptr " + g("sused.", s->name));
        }
    }
    // Al cargar una arena, sus valores iniciales cuentan como publicados.
    // Con archivo, cada dato que aparece en él reemplaza su valor inicial.
    if (fromFile)
        emit("call void @duna_file_open(ptr %path, i64 %plen, i64 %line, ptr " + str(a->name) + ")");
    for (auto& s : a->slots) {
        if (!fromFile) {
            publishValue(s.get(), s->init ? expr(s->init.get()) : zeroOf(s->ty), true);
            continue;
        }
        std::string o = reservaLocal(lty(s->ty));
        Val found = op("call zeroext i1 @duna_file_get(ptr " + str(bare(s->name)) + ", ptr " + str(desc(s->ty)) +
                           ", ptr " + o + ")",
                       T_BOOL);
        std::string yes = blk("archivo"), no = blk("inicial"), done = blk("listo");
        condBr(found.r, yes, no);
        label(yes);
        publishValue(s.get(), op("load " + lty(s->ty) + ", ptr " + o, s->ty), true);
        br(done);
        label(no);
        publishValue(s.get(), s->init ? expr(s->init.get()) : zeroOf(s->ty), true);
        br(done);
        label(done);
    }
    if (fromFile) emit("call void @duna_file_close()");
    emit("ret void");
    endFn(fromFile ? "define internal void " + g("loadfrom.", a->name) + "(ptr %path, i64 %plen, i64 %line)"
                   : "define internal void " + g("load.", a->name) + "()");
}

void CG::genTables() {
    size_t n = P.order.size();
    auto arr = [&](const std::string& name, const std::string& ty, const std::vector<std::string>& items) {
        globals += "@" + name + " = constant [" + std::to_string(items.size()) + " x " + ty + "] ";
        if (items.empty()) {
            globals += "zeroinitializer\n";
            return;
        }
        globals += "[";
        for (size_t i = 0; i < items.size(); i++) globals += (i ? ", " : "") + ty + " " + items[i];
        globals += "]\n";
    };
    std::vector<std::string> procs, guards, ticks, masks, names, levels, flags;
    for (Process* pr : P.order) {
        procs.push_back(g("proc.", pr->name));
        guards.push_back(pr->whenTrigger() ? g("guard.", pr->name) : "null");
        ticks.push_back(std::to_string(pr->tickMs()));
        uint64_t m = 0;
        for (Slot* s : pr->readable) m |= 1ull << s->arena->id;
        for (Slot* s : pr->writable) m |= 1ull << s->arena->id;
        masks.push_back(std::to_string((int64_t)m));
        names.push_back(str(pr->name));
        levels.push_back(std::to_string(pr->level));
        // 1: corre solo; 2: on start; 4: on next; 8: de fondo; 16: changed, when o start; 32: after
        // (un pedido que llega mientras calcula de fondo se repite al terminar). Como FLAG_* en el runtime.
        bool repeat = pr->has(TrigK::Changed) || pr->has(TrigK::When) || pr->has(TrigK::Start);
        flags.push_back(std::to_string((pr->exclusive.empty() ? 0 : 1) | (pr->has(TrigK::Start) ? 2 : 0) |
                                       (pr->has(TrigK::Next) ? 4 : 0) | (pr->background ? 8 : 0) | (repeat ? 16 : 0) |
                                       (pr->has(TrigK::After) ? 32 : 0)));
    }
    globals += "@duna_nprocs = constant i64 " + std::to_string(n) + "\n";
    arr("duna_procs", "ptr", procs);
    arr("duna_guards", "ptr", guards);
    arr("duna_tick_ms", "i64", ticks);
    arr("duna_proc_arenas", "i64", masks);
    arr("duna_proc_names", "ptr", names);
    arr("duna_proc_level", "i64", levels);
    arr("duna_proc_flags", "i64", flags);

    // Para cada dato: qué procesos se activan cuando cambia (each va aparte: con cola).
    std::vector<std::string> off, trig;
    for (Slot* s : P.slots) {
        off.push_back(std::to_string(trig.size()));
        for (Process* pr : P.order)
            if (pr->trigSlots.count(s) && pr->eachSlot != s) trig.push_back(std::to_string(pr->order));
    }
    std::vector<std::string> eslot, eproc, esize, ebuf;
    for (Process* pr : P.order) {
        if (!pr->eachSlot) continue;
        eslot.push_back(std::to_string(pr->eachSlot->id));
        eproc.push_back(std::to_string(pr->order));
        esize.push_back(std::to_string(sizeOf(pr->eachSlot->ty)));
        ebuf.push_back(g("each." + pr->name + ".", pr->eachSlot->name));
    }
    globals += "@duna_neach = constant i64 " + std::to_string(eslot.size()) + "\n";
    arr("duna_each_slot", "i64", eslot);
    arr("duna_each_proc", "i64", eproc);
    arr("duna_each_size", "i64", esize);
    arr("duna_each_buf", "ptr", ebuf);
    std::vector<std::string> ebase;
    for (Process* pr : P.order)
        if (pr->eachSlot) ebase.push_back(g("eachbase." + pr->name + ".", pr->eachSlot->name));
    arr("duna_each_base", "ptr", ebase);
    off.push_back(std::to_string(trig.size()));
    globals += "@duna_nslots = constant i64 " + std::to_string(P.slots.size()) + "\n";
    arr("duna_slot_trig_off", "i64", off);
    arr("duna_slot_trig", "i64", trig);
    std::vector<std::string> snames;
    for (Slot* s : P.slots) snames.push_back(str(s->name));
    arr("duna_slot_names", "ptr", snames);

    // Datos del sistema: el runtime los escribe (Argumentos, Linea, Tecla, Mensaje...).
    {
        Arena* sys = P.arenas.back().get();
        std::vector<std::string> ids, ptrs;
        int64_t used = 0, escrito = 0;
        for (int i = 0; i < N_SYS; i++) {
            Slot* s = sys->slots[i].get();
            ids.push_back(std::to_string(s->id));
            ptrs.push_back(g("slot.", s->name));
            for (Process* pr : P.order)
                if (pr->readable.count(s) && pr->started) used |= 1ll << i;
            if (s->escrito) escrito |= 1ll << i;
        }
        globals += "@duna_sys_arena = constant i64 " + std::to_string(sys->id) + "\n";
        globals += "@duna_sys_used = constant i64 " + std::to_string(used) + "\n";
        globals += "@duna_sys_escrito = constant i64 " + std::to_string(escrito) + "\n";
        arr("duna_sys_slot", "i64", ids);
        arr("duna_sys_ptr", "ptr", ptrs);
    }
    std::vector<std::string> anames{str("temporal")};
    for (auto& a : P.arenas) anames.push_back(str(a->name));
    globals += "@duna_narenas = constant i64 " + std::to_string(P.arenas.size()) + "\n";
    arr("duna_arena_names", "ptr", anames);
}

std::string CG::run(const std::string& src) {
    std::string types;
    for (auto& st : P.structs) {
        if (st->isGeneric()) continue;  // plantilla: se generan sus versiones
        if (st->isEnum) {
            types += lty(Type::enumOf(st.get())) + " = type { i64, [" + std::to_string(st->payloadWords) + " x i64] }\n";
            for (auto& v : st->variants) {
                types += lty(Type::structOf(v.get())) + " = type { ";
                for (size_t i = 0; i < v->fields.size(); i++) types += (i ? ", " : "") + lty(v->fields[i].ty);
                types += " }\n";
            }
            continue;
        }
        types += lty(Type::structOf(st.get())) + " = type { ";
        for (size_t i = 0; i < st->fields.size(); i++) types += (i ? ", " : "") + lty(st->fields[i].ty);
        types += " }\n";
    }
    for (Slot* s : P.slots) {
        globals += g("slot.", s->name) + " = internal global " + lty(s->ty) + " zeroinitializer\n";
        if (s->ty.k == TK::Slice) {
            globals += g("cap.", s->name) + " = internal global i64 0\n";
            globals += g("wbuf.", s->name) + " = internal global ptr null\n";
            globals += g("wcap.", s->name) + " = internal global i64 0\n";
        }
        if (hasStr(s->ty))
            for (const char* b : {"sbuf.", "wsbuf."}) globals += g(b, s->name) + " = internal global ptr null\n";
        if (hasStr(s->ty))
            for (const char* c : {"scap.", "wscap."}) globals += g(c, s->name) + " = internal global i64 0\n";
        if (s->ty.k == TK::Slice && outOfLine(s->ty.elem(0)))
            globals += g("sused.", s->name) + " = internal global i64 0\n";  // bytes usados del buffer de texto publicado
    }
    for (auto& pr : P.procs)
        if (pr->eachSlot)
            globals += g("each." + pr->name + ".", pr->eachSlot->name) + " = internal global " +
                       lty(pr->eachSlot->ty) + " zeroinitializer\n" + g("eachbase." + pr->name + ".", pr->eachSlot->name) +
                       " = internal global ptr null\n";
    for (auto& f : P.fns) genFn(f.get());
    for (auto& f : P.fns)
        if (constFija(f.get())) genConstFija(f.get());
    for (auto& pr : P.procs) genProcess(pr.get());
    for (auto& a : P.arenas)
        if (!a->isSystem) genLoad(a.get());

    // Recarga en caliente: guarda cada arena con estado que esté cargada.
    beginFn();
    for (auto& a : P.arenas) {
        if (a->isSystem || !esEstado(a.get())) continue;
        Val c = op("call zeroext i1 @duna_arena_cargada(i64 " + std::to_string(a->id) + ")", T_BOOL);
        std::string si = blk("guardar"), sig = blk("siguiente");
        condBr(c.r, si, sig);
        label(si);
        emit("call void @duna_capture_begin()");
        for (auto& sl : a->slots) {
            emit("call void @duna_print_str(ptr " + str(sl->name + " = ") + ")");
            printVal(loadSlot(sl.get()), true);
            emit("call void @duna_print_str(ptr " + str("\n") + ")");
        }
        std::string o = reservaLocal("{ ptr, i64 }");
        emit("call void @duna_capture_end(ptr " + o + ")");
        Val text = op("load { ptr, i64 }, ptr " + o, T_STR);
        emit("call void @duna_vivo_escribir(ptr " + str(a->name) + ", " + strArgs(text) + ")");
        br(sig);
        label(sig);
    }
    emit("ret void");
    endFn("define void @duna_vivo_guardar()");

    if (P.testMode) {
        // dunac test: cada test es una función; el programa corre el que pide
        // --duna-test=N y termina (sin init ni procesos).
        for (size_t i = 0; i < P.tests.size(); i++) {
            beginFn();
            dbgBegin("test." + std::to_string(i), "test." + std::to_string(i), P.tests[i].loc);
            expr(P.tests[i].body.get());
            emit("ret void");
            endFn("define internal void @\"test." + std::to_string(i) + "\"()");
        }
        beginFn();
        initConstsFijas();
        Val n = op("call i64 @duna_test_numero()", T_INT);
        std::string fin = blk("fin");
        std::string sw = "switch i64 " + n.r + ", label %" + fin + " [";
        std::vector<std::string> bs;
        for (size_t i = 0; i < P.tests.size(); i++) {
            bs.push_back(blk("test"));
            sw += " i64 " + std::to_string(i) + ", label %" + bs.back();
        }
        emit(sw + " ]");
        for (size_t i = 0; i < P.tests.size(); i++) {
            label(bs[i]);
            emit("call void @\"test." + std::to_string(i) + "\"()");
            emit("call void @duna_exit(i64 0)");
            br(fin);
        }
        label(fin);
        emit("ret void");
        endFn("define void @duna_program_init()");
    } else {
        beginFn();
        if (P.init) dbgBegin("init", "duna_program_init", P.init->loc);
        initConstsFijas();
        if (P.init) expr(P.init.get());
        emit("ret void");
        endFn("define void @duna_program_init()");
    }

    genTables();

    std::string out = "; Module generated by dunac from " + src + "\n";
    out += "source_filename = \"" + src + "\"\n\n";
    out += types + "\n" + globals + "\n" + funcs;
    if (debug) {
        meta[0] = "distinct !DICompileUnit(language: DW_LANG_C, file: !" + std::to_string(dbgFile(0)) +
                  ", producer: \"dunac\", isOptimized: true, runtimeVersion: 0, emissionKind: FullDebug)";
        out += "!llvm.dbg.cu = !{!0}\n!llvm.module.flags = !{!1, !3}\n";
        for (size_t i = 0; i < meta.size(); i++) out += "!" + std::to_string(i) + " = " + meta[i] + "\n";
        out += "\n";
    }
    out += R"(declare noalias ptr @duna_alloc(i64, i64) nounwind
declare noalias ptr @duna_alloc_fijo(i64) nounwind
declare noalias ptr @duna_alloc_n(i64, i64, i64) nounwind
declare void @duna_changed(i64) nounwind
declare void @duna_slot_commit(ptr, ptr, ptr, ptr, i64, ptr, i64, i64) nounwind
declare ptr @duna_bg_begin(i64, i64) nounwind
declare void @duna_bg_launch(i64, ptr, ptr, ptr) nounwind
declare ptr @duna_slot_reserve(ptr, ptr, i64, i64, i64) nounwind
declare void @duna_publish(i64, ptr, i64) nounwind
declare void @duna_fail(ptr) cold noreturn nounwind
declare ptr @duna_make_err(ptr, i64, i64) nounwind
declare i64 @duna_map_find(ptr, i64, i64, ptr, ptr) nounwind willreturn memory(read)
declare void @duna_map_sort(ptr, i64, ptr) nounwind
declare void @duna_map_merge(ptr, ptr, i64, ptr, i64, i64, ptr) nounwind
declare void @duna_map_merge_owned(ptr, ptr, i64, ptr, i64, i64, ptr, ptr) nounwind
declare i64 @duna_map_owned_find(ptr, ptr, i64, i64, ptr, ptr) nounwind willreturn memory(read)
declare void @duna_map_owned_end(ptr, ptr, i64, i64, ptr, ptr) nounwind
declare void @duna_map_remove(ptr, ptr, i64, i64, ptr, ptr) nounwind
declare void @duna_map_column(ptr, ptr, i64, i64, i64, i64) nounwind
declare ptr @duna_map_missing(ptr, ptr, i64) nounwind
declare void @duna_bufs_swap(ptr, ptr, ptr, ptr) nounwind
declare void @duna_print_bytes(ptr, i64) nounwind
declare void @duna_capture_begin() nounwind
declare void @duna_str_int(ptr, i64) nounwind
declare void @duna_scratch_mark(ptr) nounwind
declare void @duna_scratch_keep(ptr, ptr, i64) nounwind
declare void @duna_capture_end(ptr) nounwind
declare zeroext i1 @duna_str_eq(ptr, i64, ptr, i64) nounwind willreturn memory(argmem: read)
declare i64 @duna_str_cmp(ptr, i64, ptr, i64) nounwind willreturn memory(argmem: read)
declare i64 @duna_str_chars(ptr, i64) nounwind willreturn memory(argmem: read)
declare void @duna_str_concat(ptr, ptr, i64, ptr, i64) nounwind
declare zeroext i1 @duna_str_contains(ptr, i64, ptr, i64) nounwind willreturn memory(argmem: read)
declare zeroext i1 @duna_str_starts_with(ptr, i64, ptr, i64) nounwind willreturn memory(argmem: read)
declare zeroext i1 @duna_str_ends_with(ptr, i64, ptr, i64) nounwind willreturn memory(argmem: read)
declare void @duna_str_trim(ptr, ptr, i64) nounwind
declare void @duna_str_upper(ptr, ptr, i64) nounwind
declare void @duna_str_program_path(ptr, ptr, i64) nounwind
declare void @duna_str_lower(ptr, ptr, i64) nounwind
declare void @duna_str_replace(ptr, ptr, i64, ptr, i64, ptr, i64) nounwind
declare void @duna_str_split(ptr, ptr, i64, ptr, i64) nounwind
declare void @duna_str_join(ptr, ptr, i64, ptr, i64) nounwind
declare void @duna_str_slice(ptr, ptr, i64, i64, i64, i1 zeroext, i64) nounwind
declare i64 @duna_str_find(ptr, i64, ptr, i64) nounwind willreturn memory(argmem: read)
declare i64 @duna_slot_append(ptr, ptr, ptr, ptr, i64, ptr, i64, i64) nounwind
declare void @duna_slice_concat(ptr, ptr, i64, ptr, i64, i64) nounwind
declare void @duna_panic_slice(i64, i64, i64, i64) cold noreturn nounwind
declare ptr @duna_parse_int(ptr, i64, i64, ptr) nounwind
declare ptr @duna_parse_float(ptr, i64, i64, ptr) nounwind
declare void @duna_str_bytes(ptr, ptr, i64) nounwind
declare void @duna_sort(ptr, ptr, i64, i64, ptr, i64, ptr, i1 zeroext) nounwind
declare void @duna_unique(ptr, ptr, i64, i64, ptr) nounwind
declare void @duna_group_by(ptr, ptr, i64, i64, ptr, i64, ptr, i64, i64) nounwind
declare i64 @duna_arg_extremo(ptr, i64, i64, ptr, i1 zeroext, i64, ptr) nounwind
declare ptr @duna_from_bytes(ptr, i64, i64, ptr) nounwind
declare i64 @duna_code(ptr, i64, i64) nounwind
declare void @duna_char(ptr, i64) nounwind
declare i64 @duna_test_numero() nounwind
declare void @duna_chunks(ptr, ptr, i64, i64, i64, i64) nounwind
declare void @duna_assert_fail(ptr, i64) cold noreturn nounwind
declare void @duna_chars(ptr, ptr, i64) nounwind
declare void @duna_lines(ptr, ptr, i64) nounwind
declare ptr @duna_parse_int_base(ptr, i64, i64, i64, ptr) nounwind
declare void @duna_fixed(ptr, double, i64) nounwind
declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)
declare void @llvm.memmove.p0.p0.i64(ptr, ptr, i64, i1)
declare void @duna_parallel_for(ptr, ptr, i64) nounwind
declare void @llvm.assume(i1 noundef)
declare zeroext i1 @duna_par_vale(i64) nounwind
declare void @duna_arena_load(i64) nounwind
declare zeroext i1 @duna_vivo_tomar(i64, ptr, ptr) nounwind
declare void @duna_vivo_escribir(ptr, ptr, i64) nounwind
declare zeroext i1 @duna_arena_cargada(i64) nounwind
declare void @duna_arena_unload(i64) nounwind
declare void @duna_start(i64, i64) nounwind
declare void @duna_stop(i64) nounwind
declare void @duna_exit(i64) nounwind
declare void @duna_print_quoted(ptr, i64) nounwind
declare void @duna_file_write(ptr, i64, ptr, i64, i64) nounwind
declare void @duna_file_open(ptr, i64, i64, ptr) nounwind
declare zeroext i1 @duna_file_get(ptr, ptr, ptr) nounwind
declare void @duna_file_close() nounwind
declare void @duna_escuchar(i64, i64) nounwind
declare void @duna_escuchar_publico(i64, i64) nounwind
declare ptr @duna_conectar(ptr, i64, i64, i64, ptr) nounwind
declare ptr @duna_conectar_tls(ptr, i64, i64, i64, ptr) nounwind
declare void @duna_desconectar(i64) nounwind
declare ptr @duna_read_file(ptr, i64, i64, ptr) nounwind
declare ptr @duna_read_bytes(ptr, i64, i64, ptr) nounwind
declare ptr @duna_list_dir(ptr, i64, i64, ptr) nounwind
declare ptr @duna_load_sound(ptr, i64, i64, ptr) nounwind
declare void @duna_append_file(ptr, i64, ptr, i64, i64) nounwind
declare zeroext i1 @duna_file_exists(ptr, i64) nounwind
declare void @duna_make_dir(ptr, i64, i64) nounwind
declare ptr @duna_exec(ptr, i64, ptr, i64, i64, ptr) nounwind
declare ptr @duna_file_info(ptr, i64, i64, ptr) nounwind
declare void @duna_remove_file(ptr, i64, i64) nounwind
declare void @duna_rename(ptr, i64, ptr, i64, i64) nounwind
declare ptr @duna_http_get(ptr, i64, i64, ptr) nounwind
declare ptr @duna_http_post(ptr, i64, ptr, i64, ptr, i64, i64, ptr) nounwind
declare ptr @duna_http_request(ptr, i64, ptr, i64, ptr, i64, ptr, i64, i64, ptr) nounwind
declare void @duna_http_escuchar(i64, i64) nounwind
declare void @duna_http_escuchar_publico(i64, i64) nounwind
declare void @duna_http_responder(i64, i64, ptr, i64, ptr, i64) nounwind
declare ptr @duna_conectar_binario(ptr, i64, i64, i64, ptr) nounwind
declare void @duna_escuchar_binario(i64, i64) nounwind
declare void @duna_escuchar_binario_publico(i64, i64) nounwind
declare ptr @duna_conectar_flujo(ptr, i64, i64, i64, ptr) nounwind
declare void @duna_escuchar_flujo(i64, i64) nounwind
declare void @duna_escuchar_flujo_publico(i64, i64) nounwind
declare void @duna_enviar_bytes(i64, ptr, i64, i64) nounwind
declare void @duna_difundir_bytes(ptr, i64, i64) nounwind
declare void @duna_play_sound(ptr, i64, i64) nounwind
declare void @duna_stop_sounds() nounwind
declare void @duna_vibrar(i64, double, double, double) nounwind
declare void @duna_enviar(i64, ptr, i64) nounwind
declare void @duna_difundir(ptr, i64) nounwind
declare double @duna_time() nounwind
declare double @duna_now() nounwind
declare void @duna_print_int(i64) nounwind
declare void @duna_print_float(double) nounwind
declare void @duna_print_f32(float) nounwind
declare void @duna_print_ptr(ptr) nounwind
declare i64 @llvm.fptosi.sat.i64.f64(double)
declare i64 @llvm.fptosi.sat.i64.f32(float)
declare void @duna_print_bool(i1 zeroext) nounwind
declare void @duna_print_str(ptr) nounwind
declare void @duna_panic_index(i64, i64, i64) cold noreturn nounwind
declare void @duna_panic_div(i64) cold noreturn nounwind
declare void @duna_panic_empty(i64, ptr) cold noreturn nounwind
declare double @llvm.sqrt.f64(double)
declare double @llvm.exp.f64(double)
declare float @llvm.exp.f32(float)
declare double @llvm.log.f64(double)
declare float @llvm.log.f32(float)
declare double @llvm.log10.f64(double)
declare float @llvm.log10.f32(float)
declare double @llvm.round.f64(double)
declare float @llvm.round.f32(float)
declare double @llvm.ceil.f64(double)
declare float @llvm.ceil.f32(float)
declare double @llvm.pow.f64(double, double)
declare double @duna_hypot(double, double) nounwind willreturn memory(none)
declare double @llvm.sin.f64(double)
declare double @llvm.cos.f64(double)
declare double @llvm.tan.f64(double)
declare double @llvm.floor.f64(double)
declare double @llvm.atan2.f64(double, double)
declare float @llvm.sin.f32(float)
declare float @llvm.cos.f32(float)
declare float @llvm.tan.f32(float)
declare float @llvm.floor.f32(float)
declare void @duna_ventana(ptr, i64, i64, i64, i64) nounwind
declare void @duna_capturar_raton(i1 zeroext) nounwind
declare double @llvm.fabs.f64(double)
declare double @llvm.minnum.f64(double, double)
declare double @llvm.maxnum.f64(double, double)
declare i64 @llvm.abs.i64(i64, i1)
declare i64 @llvm.smin.i64(i64, i64)
declare i64 @llvm.smax.i64(i64, i64)
declare float @llvm.sqrt.f32(float)
declare float @llvm.fabs.f32(float)
declare float @llvm.minnum.f32(float, float)
declare float @llvm.maxnum.f32(float, float)
declare i32 @llvm.abs.i32(i32, i1)
declare i32 @llvm.smin.i32(i32, i32)
declare i32 @llvm.smax.i32(i32, i32)
declare i8 @llvm.umin.i8(i8, i8)
declare i8 @llvm.umax.i8(i8, i8)
)";
    return out;
}

}  // namespace

std::string codegen(Program& P, const std::string& sourceName, bool debug) {
    CG cg(P);
    if (debug) cg.enableDebug();
    return cg.run(sourceName);
}
