// Revisión semántica: tipos, nombres, efectos y orden. Este archivo tiene los tipos,
// los genéricos, los diccionarios y las utilidades; las expresiones están en
// sema_expr.cpp (los builtins, en sema_builtin.cpp) y las instrucciones y
// declaraciones en sema_decl.cpp.
#include "sema_interno.h"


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

namespace sema_i {

// ---------------------------------------------------------------- tipos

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
        if (f.ann.present) f.ty = resolve(f.ann);
        // Las entradas de un diccionario ya traen sus tipos, pero pueden estar sin resolver
        // (Entry[int, X] sale de porResolver antes que X): sin esto, X mediría 0.
        else if ((f.ty.k == TK::Struct || f.ty.k == TK::Enum) && f.ty.s && f.ty.s->state == 0)
            resolveStruct(const_cast<StructDecl*>(f.ty.s));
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
    if (!missing.empty() && g->isTuple) {  // sin los nombres internos de la tupla
        Loc l = e->loc;
        for (auto& x : e->a)
            if (pureEmpty(x.get())) { l = x->loc; break; }
        diag.error(l, M("no puedo saber de qué tipo es este slice vacío"),
                   M("anota el tipo de la tupla donde la guardas, por ejemplo: let t: (int, []int) = (0, [])"));
        return nullptr;
    }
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

}  // namespace sema_i

void analyze(Program& P) {
    sema_i::Sema s(P);
    s.run();
}
