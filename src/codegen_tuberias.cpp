// Generación de código de las tuberías: map, filter, zip, range, sum, fold... se
// fusionan en un solo bucle, y las que se pueden repartir van en paralelo.
#include "codegen_interno.h"

namespace cg_i {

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
// binds dice a qué función está ligado cada parámetro función; uno sin ligar no se
// puede revisar, así que no se reparte.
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

bool CG::parSafe(Expr* e, const BindMap& binds) {
    if (!e) return true;
    if (e->isUnsafe) return false;
    if (e->fn) {  // una llamada a fn, o una fn pasada por nombre (map(f))
        std::set<const FnDecl*> visto;
        if (!fnParSafe(e->fn, visto)) return false;
    }
    if (e->callParam) {
        auto it = binds.find(e->s);
        if (it == binds.end()) return false;
        // La función ligada puede llamar a su vez a otras recibidas por parámetro: se
        // buscan en el entorno donde se escribió.
        const Binding& b = *it->second;
        std::set<const FnDecl*> visto;
        if (b.f->k == EK::Lambda ? !parSafe(b.f->a[0].get(), b.binds) : !b.f->fn || !fnParSafe(b.f->fn, visto)) return false;
    }
    // Los efectos van en orden y en el hilo del proceso. error corta el cálculo, como try.
    if (e->efecto || (e->k == EK::Call && !e->fn && !e->st && e->s == "error")) return false;
    if (e->k == EK::Unary && e->s == "try") return false;
    for (auto& a : e->a)
        if (!parSafe(a.get(), binds)) return false;
    for (auto& st : e->stmts) {
        if (st->k != SK::Let && st->k != SK::Expr) return false;
        if (!parSafe(st->e.get(), binds)) return false;
    }
    for (auto& pt : e->pats)
        if (!parSafe(pt.lit.get(), binds)) return false;
    return true;
}

// Reparte [0, n) entre hilos: genera una función de tramo (ctx, lo, hi) que ve las
// variables visibles (y las ligaduras y copias de trabajo) más los valores extra, y la
// llama con duna_parallel_for. cuerpo genera, dentro de esa función, el trabajo de un
// tramo [%lo, %hi), con los valores extra ya cargados del contexto.
void CG::parallelFor(const std::vector<Val>& extra, const Val& n, const std::function<void(const std::vector<Val>&)>& cuerpo,
                     int flags) {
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

    if (flags)
        emit("call void @duna_parallel_for_x(ptr " + name + ", ptr " + ctx + ", i64 " + n.r + ", i64 " +
             std::to_string(flags) + ")");
    else
        emit("call void @duna_parallel_for(ptr " + name + ", ptr " + ctx + ", i64 " + n.r + ")");
}

// ¿Es caro calcular un elemento? Sí si adentro hay un bucle: una tubería o una
// función incluida que recorre un slice, o una llamada a una fn que lo tiene (o que
// se llama a sí misma). Entonces conviene repartir aunque haya pocos elementos, de a
// uno: un map de 48 cabezas, cada una con su secuencia entera. Lo barato (cuentas,
// índices, un campo) no lo es: ahí repartir de a pocos cuesta más que calcular.
// Lo que ya se sabe de cada fn (true también mientras se la mira): cada una se recorre una vez.
using Pesadas = std::map<const FnDecl*, bool>;
static bool fnPesada(const FnDecl* f, Pesadas& visto);

static bool exprPesada(const Expr* e, Pesadas& visto) {
    if (!e) return false;
    if (e->k == EK::Call && !e->fn && !e->st) {
        static const std::set<std::string> bucles = {
            "map", "filter", "fold", "sum", "count", "range", "zip", "sort", "sort_desc", "sort_by", "unique",
            "group_by", "min_by", "max_by", "sum_by", "chunks", "join", "split", "replace", "keys", "values"};
        if (bucles.count(e->s)) return true;
        // min y max de una tubería (con un argumento) recorren; min(a, b) no
        if ((e->s == "min" || e->s == "max") && e->a.size() == 1) return true;
    }
    if (e->fn && !e->fn->isExtern && fnPesada(e->fn, visto)) return true;
    for (auto& a : e->a)
        if (exprPesada(a.get(), visto)) return true;
    for (auto& st : e->stmts)
        if (exprPesada(st->e.get(), visto) || exprPesada(st->target.get(), visto)) return true;
    return false;
}

static bool fnPesada(const FnDecl* f, Pesadas& visto) {
    auto [it, nueva] = visto.emplace(f, true);
    if (!nueva) return it->second;  // ya se sabe, o se llama a sí misma: es un bucle
    return it->second = exprPesada(f->body.get(), visto);
}

bool CG::pesado(const Expr* f, const BindMap& binds) {
    Pesadas visto;
    if (f->k == EK::Lambda) {
        if (exprPesada(f->a[0].get(), visto)) return true;
    } else if (f->fn && fnPesada(f->fn, visto))
        return true;
    // Un parámetro función ligado: lo decide la función ligada.
    std::function<bool(const Expr*)> llamaLigada = [&](const Expr* e) {
        if (!e) return false;
        if (e->callParam) {
            auto it = binds.find(e->s);
            if (it != binds.end()) {
                const Expr* bf = it->second->f;
                Pesadas v2;
                if (bf->k == EK::Lambda ? exprPesada(bf->a[0].get(), v2) : (bf->fn && fnPesada(bf->fn, v2))) return true;
            }
        }
        for (auto& a : e->a)
            if (llamaLigada(a.get())) return true;
        for (auto& st : e->stmts)
            if (llamaLigada(st->e.get())) return true;
        return false;
    };
    return llamaLigada(f->k == EK::Lambda ? f->a[0].get() : nullptr);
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
    auto puro = [&](Expr* f) {
        if (!(f->k == EK::Lambda || (f->k == EK::Name && f->fn && !f->fn->isInline))) return false;
        return parSafe(f->k == EK::Lambda ? f->a[0].get() : f, binds);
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
        if (!parSafe(g, binds)) return none;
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
    std::vector<Expr*> maps;
    Expr* src = e;
    while (src->k == EK::Call && !src->fn && !src->st && src->s == "map") {
        Expr* f = src->a[1].get();
        if (!(f->k == EK::Lambda || (f->k == EK::Name && f->fn && !f->fn->isInline))) return none;
        if (!parSafe(f->k == EK::Lambda ? f->a[0].get() : f, binds)) return none;
        maps.insert(maps.begin(), f);
        src = src->a[0].get();
    }
    if (maps.empty()) return none;
    Type et = e->ty.elem(0);
    // Un elemento con slices o textos apunta a la memoria temporal de quien lo calculó:
    // con PAR_ENTREGAR, los ayudantes se la pasan al hilo que llama (ver el runtime).
    // Los enums todavía no.
    if (et.k == TK::Enum || ((s || soaOut) && outOfLine(et))) return none;
    int flags = outOfLine(et) ? 2 : 0;
    for (Expr* f : maps)
        if (pesado(f, binds)) flags |= 1;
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
    }, flags);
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

}  // namespace cg_i
