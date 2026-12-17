// Revisión de las expresiones (los builtins están en sema_builtin.cpp).
#include "sema_interno.h"

namespace sema_i {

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
    if (idx < 0 && b.s->isOpaque) {
        diag.error(e->loc, "'" + typeName(b) + M("' es un objeto de C: solo se guarda, se compara con == y se pasa a funciones extern"));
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
    if (opaco(lt) || opaco(rt)) {
        diag.error(e->loc, "'" + typeName(opaco(lt) ? lt : rt) + M("' es un objeto de C: solo se guarda, se compara con == y se pasa a funciones extern"));
        return ERR;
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
    bool late = e->a.size() == 3 && faltaTipo(e->a[1].get()) && !faltaTipo(e->a[2].get()) &&
                !(want && daTipo(want->base()));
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
    Type t2 = ex(e->a[2].get(), want ? want : (t1.numeric() || v1.k == TK::Slice || (daTipo(v1) && faltaTipo(e->a[2].get())) ? &v1 : nullptr));
    if (late) {
        Type v2 = valueOf(t2);
        pendingAllow = allow;
        t1 = ex(e->a[1].get(), daTipo(v2) ? &v2 : nullptr);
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
        bool guided = have && (res.numeric() || guide.k == TK::Slice || (daTipo(guide) && faltaTipo(e->a[i + 1].get())));
        if (!want && !guided && faltaTipo(e->a[i + 1].get())) later.push_back(i);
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
        Type at = ex(e->a[i + 1].get(), have && daTipo(guide) ? &guide : nullptr);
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
    if (st->isOpaque && !e->a.empty()) {
        diag.error(e->loc, "'" + st->name + M("' es un objeto de C: solo lo crean sus funciones extern"),
                   M("el objeto nulo se escribe ") + st->name + "()");
        return ERR;
    }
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

}  // namespace sema_i
