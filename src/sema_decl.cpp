// Revisión de las instrucciones y de las declaraciones (arenas, procesos, init, test).
#include "sema_interno.h"

namespace sema_i {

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
            if (!p.ty.scalar() && p.ty.k != TK::RawPtr && !p.ty.err() && !opaco(p.ty))
                diag.error(p.ann.loc, M("los parámetros de una función extern solo pueden ser números, bool, punteros o un extern type"));
        if (f->retAnn.present && !f->ret.scalar() && f->ret.k != TK::RawPtr && !f->ret.err() && !opaco(f->ret))
            diag.error(f->retAnn.loc, M("una función extern solo puede devolver un número, bool, un puntero o un extern type"));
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
        // Un !T sí puede ser parámetro: quien lo recibe lo separa con match, else o try.
        if (p.ty.fallible && (F->isExtern || p.ty.base().isVoid())) {
            noFallible(p.ty, p.ann, M("un parámetro"));
            p.ty = ERR;
        }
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
            pendingAllow = a.fallible;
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
            if (a.fallible) want = want.orError();
            t = ex(e->a[i].get(), &want);
        } else {
            pendingAllow = a.fallible;  // fn f[T](r: !T)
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
    tipo("WindowState", {{"width", "int"},
                         {"height", "int"},
                         {"fullscreen", "bool"},
                         {"focused", "bool"},
                         {"minimized", "bool"},
                         {"scale", "float"},
                         {"screen_width", "int"},
                         {"screen_height", "int"},
                         {"refresh", "float"},
                         {"frame_width", "int"},
                         {"frame_height", "int"},
                         {"view_x", "int"},
                         {"view_y", "int"},
                         {"view_width", "int"},
                         {"view_height", "int"}});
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
    tipo("Pass", {{"target", "int"}, {"background", "i32"}, {"draws", "[]Draw"}});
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
        if (t == "[string: string]") {  // Env y KeyNames
            TypeAnn str;
            str.present = true;
            str.name = "string";
            s->ann.name.clear();
            s->ann.map = true;
            s->ann.args = {str, str};
        }
        s->arena = a.get();
        s->sysOut = i == SYS_PANTALLA || i == SYS_GPU || i == SYS_DIBUJO || i == SYS_SONIDOS || i == SYS_MEZCLA ||
                    i == SYS_PASADAS;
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
        // Con recursión mutua, que una fn «no usa C» solo se sabe al terminar de recorrer
        // todo lo que alcanza: se recuerdan las que sí, y lo visto vale para una búsqueda.
        std::set<const FnDecl*> siUsan, vistas;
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
            if (siUsan.count(f)) return true;
            if (!vistas.insert(f).second) return false;  // ya se recorrió, o se está recorriendo
            bool usa = f->isExtern || tieneUnsafe(f->body.get()) || buscar(f->body.get()) != nullptr;
            if (usa) siUsan.insert(f);
            return usa;
        };
        for (auto& pr : P.procs) {
            vistas.clear();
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
                     M("agrega un bloque init que cargue las arenas y arranque los procesos: init { load MiArena; start miProceso }"));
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

}  // namespace sema_i
