// Revisión de las funciones incluidas (print, len, sort, map...).
#include "sema_interno.h"

namespace sema_i {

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
        e->efecto = true;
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
        {"frame_size", {{INT, INT}, VOID}},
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
        e->efecto = true;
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
        e->efecto = true;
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
        e->efecto = true;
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
        e->efecto = true;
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
    if (n == "capture_mouse" || n == "fullscreen") {
        e->efecto = true;
        effects(l, n);
        if (!arity(1, 1)) return ERR;
        Type t = ex(A[0].get());
        if (!t.err() && t.k != TK::Bool) diag.error(A[0]->loc, "'" + n + M("' espera true o false, pero recibió ") + typeName(t));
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
}  // namespace sema_i
