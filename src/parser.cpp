// Parser descendente recursivo.
//
//   programa  := (type | arena | fn | extern | process | init)*
//   type      := 'type' Nombre '{' (campo ':' tipo)* '}'
//   arena     := 'arena' Nombre '{' ('data' nombre ':' tipo ('=' expr)?)* '}'
//   fn        := 'fn' nombre '(' params ')' tipo? '=' expr      (tipo: int, []int, !int...)
//   extern    := 'extern' 'fn' nombre '(' params ')' tipo?
//   process   := 'unsafe'? 'process' nombre (on | read | write | update)* '=' expr
//   init      := 'init' bloque
//
// Precedencia de menor a mayor: else (alternativa a un error), or, and, not,
// comparación, |>, + -, * / %, unario (- try), postfijo.
// Así `xs |> count == 0` y `a + b |> f` se leen de forma natural.
#include "parser.h"

#include <set>

namespace {

class Parser {
public:
    explicit Parser(std::vector<Token> t) : T(std::move(t)) {}
    Program program();

private:
    std::vector<Token> T;
    size_t p = 0;
    static constexpr size_t kMaxTupla = 8;
    int tuplas = 0;                 // nombres temporales de let (a, b) = ...
    std::vector<StmtP> extra;       // instrucciones que agrega let (a, b) = ...

    const Token& cur() const { return T[p]; }
    const Token& at(size_t k) const { return T[std::min(p + k, T.size() - 1)]; }
    static bool tokIs(const Token& t, const char* s) {
        return (t.t == Tk::Punct || t.t == Tk::Kw) && t.s == s;
    }
    bool is(const char* s) const { return tokIs(cur(), s); }
    bool accept(const char* s) {
        if (!is(s)) return false;
        p++;
        return true;
    }
    bool atEnd() const { return cur().t == Tk::End; }
    bool isSep() const { return cur().t == Tk::NL || is(";"); }
    void skipNL() {
        while (cur().t == Tk::NL) p++;
    }
    void skipSep() {
        while (isSep()) p++;
    }

    [[noreturn]] void fail(Loc l, const std::string& msg, const std::string& hint = "") {
        diag.error(l, msg, hint);
        throw CompileError{};
    }
    void expect(const char* s, const std::string& where, const std::string& hint = "") {
        if (accept(s)) return;
        fail(cur().loc, std::string(M("se esperaba '")) + s + "' " + where + M(", pero encontré ") + describe(cur()),
             hint);
    }
    std::string ident(const std::string& what) {
        if (cur().t != Tk::Ident) {
            std::string hint;
            if (cur().t == Tk::Kw) hint = "'" + cur().s + M("' es una palabra reservada; elige otro nombre");
            fail(cur().loc, M("se esperaba ") + what + M(", pero encontré ") + describe(cur()), hint);
        }
        return T[p++].s;
    }
    ExprP mk(EK k, Loc l) { return std::make_unique<Expr>(k, l); }

    // Profundidad del árbol que se está armando. El verificador y el generador
    // lo recorren recursivamente, así que un árbol muy hondo agotaría la pila:
    // mejor un error. Cuenta los anidamientos (paréntesis, bloques, llamadas...)
    // y los eslabones de las cadenas a + b + c, que también hacen el árbol hondo.
    static constexpr int kMaxProf = 1000;
    int prof = 0;
    struct Hondo {
        Parser& P;
        int n = 0;
        explicit Hondo(Parser& p, bool entra = true) : P(p) {
            if (entra) paso();
        }
        ~Hondo() { P.prof -= n; }
        void paso() {
            n++;
            if (++P.prof > kMaxProf)
                P.fail(P.cur().loc, M("expresión demasiado anidada (más de ") + std::to_string(kMaxProf) + M(" niveles)"),
                       M("divídela en partes con let o en funciones"));
        }
    };

    TypeAnn type();
    void arena(Program& P);
    void structDecl(Program& P);
    void fn(Program& P, bool isExtern);
    void externType(Program& P);
    void constDecl(Program& P);
    void process(Program& P, bool isUnsafe);
    Trigger trigger();
    NameRef nameRef();
    void nameList(std::vector<NameRef>& out);

    ExprP expr();
    ExprP pipe();
    ExprP pipeTail(ExprP l);
    bool sinTuberia = false;  // el valor alternativo de un else no se lleva la tubería que sigue
    ExprP orE();
    ExprP andE();
    ExprP notE();
    ExprP cmp();
    ExprP add();
    ExprP mul();
    ExprP unary();
    ExprP postfix();
    ExprP primary();
    ExprP block();
    ExprP ifExpr();
    ExprP matchExpr();
    ExprP lambda();
    bool lambdaAhead() const;
    void args(std::vector<ExprP>& out, const char* close, std::vector<std::string>* names = nullptr);
    StmtP stmt();
};

Program Parser::program() {
    Program P;
    skipNL();
    while (!atEnd()) {
      size_t start = p;
      try {
        Loc l = cur().loc;
        if (accept("use")) {
            Use u;
            u.loc = l;
            if (cur().t == Tk::Str) {
                u.path = T[p++].s;
            } else {
                u.isStd = true;
                u.path = ident(M("un archivo entre comillas o un módulo de la biblioteca (use mate)"));
            }
            if (cur().t == Tk::Ident && cur().s == "as") {  // use graphics as g ('as' no es palabra clave)
                p++;
                u.alias = ident(M("el nombre con que se usará el módulo"));
            }
            P.uses.push_back(u);
        } else if (cur().t == Tk::Ident && cur().s == "private" && T[p + 1].t == Tk::Kw) {
            // private delante de una declaración ('private' no es palabra clave).
            static const std::set<std::string> can = {"type", "arena", "fn", "const", "extern", "process", "unsafe"};
            if (!can.count(T[p + 1].s))
                fail(T[p + 1].loc, M("private va delante de type, arena, fn, const, extern o process"));
            p++;
            size_t ns = P.structs.size(), na = P.arenas.size(), nf = P.fns.size(), np = P.procs.size();
            if (is("arena")) arena(P);
            else if (is("type")) structDecl(P);
            else if (is("fn")) fn(P, false);
            else if (is("const")) constDecl(P);
            else if (accept("extern")) {
                if (is("type")) externType(P);
                else if (is("fn")) fn(P, true);
                else fail(cur().loc, M("se esperaba 'fn' o 'type' después de extern"));
            } else if (is("process")) process(P, false);
            else {
                p++;  // unsafe
                if (!is("process")) fail(cur().loc, M("se esperaba 'process' después de unsafe"));
                process(P, true);
            }
            for (size_t i = ns; i < P.structs.size(); i++) P.structs[i]->isPrivate = true;
            for (size_t i = na; i < P.arenas.size(); i++) P.arenas[i]->isPrivate = true;
            for (size_t i = nf; i < P.fns.size(); i++) P.fns[i]->isPrivate = true;
            for (size_t i = np; i < P.procs.size(); i++) P.procs[i]->isPrivate = true;
        } else if (is("arena")) arena(P);
        else if (is("type")) structDecl(P);
        else if (is("fn")) fn(P, false);
        else if (is("const")) constDecl(P);
        else if (accept("extern")) {
            if (is("type")) externType(P);
            else if (is("fn")) fn(P, true);
            else fail(cur().loc, M("se esperaba 'fn' o 'type' después de extern"), M("por ejemplo: extern fn cos(x: float) float"));
        } else if (is("process")) process(P, false);
        else if (cur().t == Tk::Ident && cur().s == "test" && p + 1 < T.size() && T[p + 1].t == Tk::Str) {
            p++;  // test "nombre" { ... }
            TestDecl t;
            t.loc = l;
            t.name = cur().s;
            p++;
            if (!is("{")) fail(cur().loc, M("se esperaba '{' después del nombre del test"), M("por ejemplo: test \"suma\" { assert(1 + 1 == 2) }"));
            t.body = block();
            P.tests.push_back(std::move(t));
        } else if (is("init")) {
            if (P.init) fail(l, M("ya hay un bloque init"), M("un programa tiene un solo init"));
            p++;
            P.initLoc = l;
            P.init = block();
        } else if (accept("unsafe")) {
            if (!is("process"))
                fail(cur().loc, M("se esperaba 'process' después de unsafe"),
                     M("unsafe se usa como 'unsafe process ...' o como bloque 'unsafe { ... }'"));
            process(P, true);
        } else {
            fail(l, M("se esperaba una declaración (use, type, arena, fn, const, extern, process o init), pero encontré ") +
                        describe(cur()));
        }
        if (!atEnd() && cur().t != Tk::NL)
            fail(cur().loc, M("sobra ") + describe(cur()) + M(" al final de la declaración"));
      } catch (CompileError&) {
        // Recuperación: salta hasta la próxima declaración (una palabra clave al
        // principio de una línea) y sigue.
        if (diag.errors >= 20) throw;
        if (!atEnd() && p == start) p++;  // siempre avanza
        static const std::set<std::string> decl = {"use", "type", "arena", "fn", "const", "extern", "process", "init", "unsafe"};
        while (!atEnd() && !(cur().loc.col == 1 && cur().t == Tk::Kw && decl.count(cur().s))) p++;
      }
        skipNL();
    }
    return P;
}

TypeAnn Parser::type() {
    TypeAnn t;
    t.loc = cur().loc;
    t.present = true;
    if (accept("fn")) {  // fn(int, float) bool
        t.fn = std::make_shared<FnTypeAnn>();
        t.name = "fn";
        expect("(", M("en el tipo función"), M("por ejemplo: f: fn(int) int"));
        while (!is(")")) {
            t.fn->params.push_back(type());
            if (!accept(",")) break;
        }
        expect(")", M("para cerrar los parámetros del tipo función"));
        if (cur().t != Tk::Ident && !is("[") && !is("!") && !is("fn") && !is("("))
            fail(cur().loc, M("falta el tipo de resultado de la función"), M("por ejemplo: f: fn(int) int"));
        t.fn->ret = type();
        return t;
    }
    if (accept("*")) {
        t.ptr = true;
        t.name = ident(M("el tipo al que apunta (*int, *u8...)"));
        if (accept(".")) {
            t.qual = t.name;
            t.name = ident(M("un tipo después de '") + t.qual + ".'");
        }
        return t;
    }
    if (accept("!")) t.fallible = true;
    if (cur().t == Tk::Ident && cur().s == "soa" && T[p + 1].t == Tk::Punct && T[p + 1].s == "[") {
        p++;  // soa []Struct (no es palabra clave)
        t.soa = true;
    }
    if (accept("[")) {
        if (!accept("]")) {  // [K: V], un diccionario
            t.map = true;
            t.args.push_back(type());
            expect(":", M("entre el tipo de la clave y el del valor"), M("un diccionario se escribe [string: int]"));
            t.args.push_back(type());
            expect("]", M("al final del tipo diccionario"), M("un diccionario se escribe [string: int]"));
            return t;
        }
        t.slice = true;
        if (is("[")) {  // [][]int, [][string: int]: un slice de slices (el elemento, en args[0])
            t.name = "[]";
            t.args.push_back(type());
            return t;
        }
    }
    if (is("(")) {  // (int, string): una tupla
        Loc l = cur().loc;
        p++;
        do t.args.push_back(type());
        while (accept(","));
        expect(")", M("al final del tipo tupla"), M("por ejemplo: (int, string)"));
        if (t.args.size() < 2 || t.args.size() > kMaxTupla)
            fail(l, M("una tupla tiene de 2 a ") + std::to_string(kMaxTupla) + M(" elementos"),
                 M("para un solo valor no hacen falta paréntesis; para más, declara un type"));
        t.name = "(" + std::to_string(t.args.size()) + ")";
        return t;
    }
    t.name = ident(M("un tipo (int, float, bool o []int...)"));
    if (accept(".")) {  // modulo.Tipo
        t.qual = t.name;
        t.name = ident(M("un tipo después de '") + t.qual + ".'");
    }
    if (is("[") && !tokIs(T[p + 1], "]")) {  // Par[int, string]
        p++;
        do t.args.push_back(type());
        while (accept(","));
        expect("]", M("al final de los tipos de '") + t.name + "'", M("por ejemplo: Par[int, string]"));
    }
    return t;
}

void Parser::arena(Program& P) {
    auto A = std::make_unique<Arena>();
    A->loc = cur().loc;
    p++;
    A->name = ident(M("el nombre de la arena"));
    expect("{", M("después del nombre de la arena"));
    skipSep();
    while (!is("}")) {
        if (atEnd()) fail(A->loc, M("falta '}' para cerrar la arena '") + A->name + "'");
        bool priv = cur().t == Tk::Ident && cur().s == "private" && tokIs(T[p + 1], "data");
        if (priv) p++;
        if (!is("data"))
            fail(cur().loc, M("dentro de una arena solo van declaraciones 'data', pero encontré ") + describe(cur()),
                 M("por ejemplo: data Contador: int = 0"));
        auto S = std::make_unique<Slot>();
        S->isPrivate = priv;
        S->loc = cur().loc;
        p++;
        S->name = ident(M("el nombre del dato"));
        expect(":", M("después del nombre del dato"), M("por ejemplo: data ") + S->name + ": int");
        S->ann = type();
        if (accept("=")) S->init = expr();
        S->arena = A.get();
        A->slots.push_back(std::move(S));
        if (is("}")) break;
        if (!isSep()) fail(cur().loc, M("se esperaba un salto de línea después del dato, pero encontré ") + describe(cur()));
        skipSep();
    }
    expect("}", M("al final de la arena"));
    P.arenas.push_back(std::move(A));
}

void Parser::structDecl(Program& P) {
    auto S = std::make_unique<StructDecl>();
    S->loc = cur().loc;
    p++;
    S->name = ident(M("el nombre del tipo"));
    if (accept("[")) {  // type Par[A, B] { ... }
        do S->typeParams.push_back(ident(M("el nombre de un tipo genérico, como T")));
        while (accept(","));
        expect("]", M("al final de los tipos genéricos"), M("por ejemplo: type Par[A, B] { a: A, b: B }"));
    }
    expect("{", M("después del nombre del tipo"), M("por ejemplo: type Vec2 { x: float, y: float }"));
    skipSep();
    // Si no empieza con "campo:", es un enum: type Forma { Circulo(r: float), Vacio }
    if (cur().t == Tk::Ident && !(T[p + 1].t == Tk::Punct && T[p + 1].s == ":")) {
        S->isEnum = true;
        while (!is("}")) {
            if (atEnd()) fail(S->loc, M("falta '}' para cerrar el tipo '") + S->name + "'");
            auto V = std::make_unique<StructDecl>();
            V->loc = cur().loc;
            V->name = ident(M("el nombre de una variante"));
            if (accept("(")) {
                while (!is(")")) {
                    Field f;
                    f.loc = cur().loc;
                    f.name = ident(M("el nombre de un campo"));
                    expect(":", M("después del campo '") + f.name + "'", M("los campos llevan tipo: ") + f.name + ": float");
                    f.ann = type();
                    V->fields.push_back(f);
                    if (!accept(",")) break;
                }
                expect(")", M("para cerrar los campos de '") + V->name + "'");
            }
            S->variants.push_back(std::move(V));
            if (is("}")) break;
            if (!isSep() && !is(","))
                fail(cur().loc, M("se esperaba ',' o un salto de línea entre variantes, pero encontré ") + describe(cur()));
            while (isSep() || is(",")) p++;
        }
        p++;
        P.structs.push_back(std::move(S));
        return;
    }
    while (!is("}")) {
        if (atEnd()) fail(S->loc, M("falta '}' para cerrar el tipo '") + S->name + "'");
        Field f;
        f.loc = cur().loc;
        f.name = ident(M("el nombre de un campo"));
        expect(":", M("después del campo '") + f.name + "'", M("los campos llevan tipo: ") + f.name + ": float");
        f.ann = type();
        S->fields.push_back(f);
        if (is("}")) break;
        if (!isSep() && !is(","))
            fail(cur().loc, M("se esperaba ',' o un salto de línea entre campos, pero encontré ") + describe(cur()));
        while (isSep() || is(",")) p++;
    }
    p++;
    P.structs.push_back(std::move(S));
}

void Parser::fn(Program& P, bool isExtern) {
    auto F = std::make_unique<FnDecl>();
    F->loc = cur().loc;
    F->isExtern = isExtern;
    size_t start = p;
    p++;
    F->name = ident(M("el nombre de la función"));
    if (accept("[")) {  // fn nombre[T, U](...)
        do F->typeParams.push_back(ident(M("el nombre de un tipo genérico, como T")));
        while (accept(","));
        expect("]", M("al final de los tipos genéricos"), M("por ejemplo: fn primero[T](xs: []T) T = xs[0]"));
        if (isExtern) fail(F->loc, M("una función extern no puede ser genérica"));
    }
    expect("(", M("después del nombre de la función"));
    while (!is(")")) {
        Param pa;
        pa.loc = cur().loc;
        pa.name = ident(M("el nombre de un parámetro"));
        expect(":", M("después del parámetro '") + pa.name + "'", M("los parámetros llevan tipo: ") + pa.name + ": int");
        pa.ann = type();
        F->params.push_back(pa);
        if (!accept(",")) break;
    }
    expect(")", M("al final de los parámetros"));
    if (isExtern) {
        if (cur().t == Tk::Ident || is("[") || is("*")) F->retAnn = type();
        if (is("="))
            fail(cur().loc, M("una función extern no tiene cuerpo: está definida en C"),
                 M("por ejemplo: extern fn cos(x: float) float"));
        P.fns.push_back(std::move(F));
        return;
    }
    if (!is("=")) F->retAnn = type();
    expect("=", M("antes del cuerpo de la función"), M("por ejemplo: fn doble(x: int) int = x * 2"));
    F->body = expr();
    if (F->isGeneric()) {
        F->tokens.assign(T.begin() + (long)start, T.begin() + (long)p);
        F->tokens.push_back(T.back());  // el fin del archivo
    }
    P.fns.push_back(std::move(F));
}

// const nombre = valor, o const nombre: tipo = valor
void Parser::constDecl(Program& P) {
    auto F = std::make_unique<FnDecl>();
    F->loc = cur().loc;
    F->isConst = true;
    p++;
    F->name = ident(M("el nombre de la constante"));
    if (accept(":")) F->retAnn = type();
    expect("=", M("antes del valor de la constante"), M("por ejemplo: const ancho = 160"));
    F->body = expr();
    P.fns.push_back(std::move(F));
}

NameRef Parser::nameRef() {
    NameRef r;
    r.loc = cur().loc;
    r.name = ident(M("el nombre de un dato"));
    if (accept(".")) {
        r.qual = r.name;
        r.name = ident(M("el nombre de un dato después de '") + r.qual + ".'");
    }
    return r;
}

void Parser::nameList(std::vector<NameRef>& out) {
    do out.push_back(nameRef());
    while (accept(","));
}

Trigger Parser::trigger() {
    Trigger t;
    t.loc = cur().loc;
    if (accept("start")) {  // on start: una vez cada vez que el proceso arranca
        t.k = TrigK::Start;
        return t;
    }
    std::string k = ident(M("un trigger (changed, each, when, tick, start o next)"));
    if (k == "changed") {
        t.k = TrigK::Changed;
        expect("(", M("después de changed"));
        NameRef r = nameRef();
        t.name = r.name;
        t.qual = r.qual;
        t.loc = r.loc;
        expect(")", M("al final de changed(...)"));
    } else if (k == "each") {
        t.k = TrigK::Each;
        expect("(", M("después de each"));
        NameRef r = nameRef();
        t.name = r.name;
        t.qual = r.qual;
        t.loc = r.loc;
        expect(")", M("al final de each(...)"));
    } else if (k == "when") {
        t.k = TrigK::When;
        expect("(", M("después de when"));
        t.cond = expr();
        expect(")", M("al final de when(...)"));
    } else if (k == "next") {  // on next: de nuevo apenas termina su oleada
        t.k = TrigK::Next;
    } else if (k == "tick" || k == "after") {  // after(2s): una vez, 2 s después de arrancar
        t.k = k == "tick" ? TrigK::Tick : TrigK::After;
        expect("(", k == "tick" ? M("después de tick") : M("después de after"));
        if (cur().t != Tk::Int)
            fail(cur().loc, (k == "tick" ? M("tick necesita un intervalo, pero encontré ") : M("after necesita una espera, pero encontré ")) + describe(cur()),
                 k == "tick" ? M("por ejemplo: tick(100ms) o tick(1s)") : M("por ejemplo: after(500ms) o after(2s)"));
        t.ms = cur().i;
        p++;
        if (cur().t == Tk::Ident) {
            if (cur().s == "ms") p++;
            else if (cur().s == "s") { t.ms *= 1000; p++; }
            else fail(cur().loc, M("unidad de tiempo desconocida '") + cur().s + "'", M("usa ms o s"));
        }
        expect(")", k == "tick" ? M("al final de tick(...)") : M("al final de after(...)"));
    } else {
        fail(t.loc, M("trigger desconocido '") + k + "'",
             M("los triggers son changed(Dato), each(Dato), when(condición), tick(100ms), after(2s), start y next"));
    }
    return t;
}

void Parser::process(Program& P, bool isUnsafe) {
    auto Pr = std::make_unique<Process>();
    Pr->loc = cur().loc;
    Pr->isUnsafe = isUnsafe;
    p++;
    Pr->name = ident(M("el nombre del proceso"));
    while (true) {
        skipNL();
        if (accept("on")) {
            do Pr->triggers.push_back(trigger());
            while (accept(","));
        } else if (accept("read")) nameList(Pr->reads);
        else if (accept("write")) nameList(Pr->writes);
        else if (accept("update")) nameList(Pr->updates);
        else if (cur().t == Tk::Ident && cur().s == "background") {  // no es palabra reservada
            if (Pr->background) fail(cur().loc, M("'background' aparece dos veces"));
            Pr->background = true;
            Pr->bgLoc = cur().loc;
            p++;
        } else if (is("=")) break;
        else
            fail(cur().loc, M("se esperaba on, read, write, update, background o '=', pero encontré ") + describe(cur()),
                 M("la cabecera de un proceso declara su trigger y sus datos, y '=' inicia el cuerpo"));
    }
    p++;  // '='
    Pr->body = expr();
    P.procs.push_back(std::move(Pr));
}

// ---------------------------------------------------------------- expresiones

// extern type Sqlite: un objeto de C que Duna solo guarda y pasa.
void Parser::externType(Program& P) {
    auto S = std::make_unique<StructDecl>();
    S->loc = cur().loc;
    p++;
    S->name = ident(M("el nombre del tipo"));
    if (is("{") || is("[")) fail(cur().loc, M("un extern type no tiene campos ni tipos genéricos"), M("por ejemplo: extern type Sqlite"));
    S->isOpaque = true;
    Field f;
    f.loc = S->loc;
    f.name = "$";
    f.ann.name = "int";
    f.ann.loc = S->loc;
    f.ann.present = true;
    S->fields.push_back(f);
    P.structs.push_back(std::move(S));
}

ExprP Parser::expr() {
    Hondo h(*this);
    bool enElse = sinTuberia;  // a else b else c |> f: la tubería es de todo, no de (b else c)
    ExprP l = orE();
    if (is("else") && !(T[p + 1].t == Tk::Punct && T[p + 1].s == "=>")) {  // "else =>" es un caso de match
        // f(x) else 0: el valor de la derecha reemplaza a un error.
        ExprP b = mk(EK::Binary, cur().loc);
        b->s = T[p++].s;
        b->a.push_back(std::move(l));
        // a else b |> f es (a else b) |> f: la tubería se aplica al resultado, falle o no.
        sinTuberia = true;
        b->a.push_back(expr());
        sinTuberia = false;
        return is("|>") && !enElse ? pipeTail(std::move(b)) : std::move(b);
    }
    return l;
}

ExprP Parser::pipe() {
    bool no = sinTuberia;
    sinTuberia = false;  // solo vale para este operando: adentro de paréntesis o llaves, no
    ExprP l = add();
    return no ? std::move(l) : pipeTail(std::move(l));
}

ExprP Parser::pipeTail(ExprP l) {
    Hondo h(*this, false);
    while (is("|>")) {
        h.paso();
        p++;
        ExprP r = postfix();
        if (r->k == EK::Call) {
            r->a.insert(r->a.begin(), std::move(l));
            if (!r->argNames.empty()) r->argNames.insert(r->argNames.begin(), "");
            l = std::move(r);
        } else if (r->k == EK::Name && r->qual.empty()) {
            ExprP c = mk(EK::Call, r->loc);
            c->s = r->s;
            c->a.push_back(std::move(l));
            l = std::move(c);
        } else {
            fail(r->loc, M("después de '|>' va una función"), M("por ejemplo: xs |> map(x => x * 2) |> sum"));
        }
    }
    return l;
}

ExprP Parser::orE() {
    Hondo h(*this, false);
    ExprP l = andE();
    while (is("or")) {
        h.paso();
        ExprP b = mk(EK::Binary, cur().loc);
        b->s = T[p++].s;
        b->a.push_back(std::move(l));
        b->a.push_back(andE());
        l = std::move(b);
    }
    return l;
}

ExprP Parser::andE() {
    Hondo h(*this, false);
    ExprP l = notE();
    while (is("and")) {
        h.paso();
        ExprP b = mk(EK::Binary, cur().loc);
        b->s = T[p++].s;
        b->a.push_back(std::move(l));
        b->a.push_back(notE());
        l = std::move(b);
    }
    return l;
}

ExprP Parser::notE() {
    Hondo h(*this, false);
    if (is("not")) {
        h.paso();
        ExprP u = mk(EK::Unary, cur().loc);
        u->s = T[p++].s;
        u->a.push_back(notE());
        return u;
    }
    return cmp();
}

static bool isCmp(const Token& t) {
    return t.t == Tk::Punct &&
           (t.s == "==" || t.s == "!=" || t.s == "<" || t.s == "<=" || t.s == ">" || t.s == ">=");
}

ExprP Parser::cmp() {
    ExprP l = pipe();
    if (isCmp(cur())) {
        ExprP b = mk(EK::Binary, cur().loc);
        b->s = T[p++].s;
        b->a.push_back(std::move(l));
        b->a.push_back(pipe());
        if (isCmp(cur()))
            fail(cur().loc, M("las comparaciones no se encadenan"), M("escribe a < b and b < c"));
        return b;
    }
    return l;
}

ExprP Parser::add() {
    Hondo h(*this, false);
    ExprP l = mul();
    while (is("+") || is("-")) {
        h.paso();
        ExprP b = mk(EK::Binary, cur().loc);
        b->s = T[p++].s;
        b->a.push_back(std::move(l));
        b->a.push_back(mul());
        l = std::move(b);
    }
    return l;
}

ExprP Parser::mul() {
    Hondo h(*this, false);
    ExprP l = unary();
    while (is("*") || is("/") || is("%")) {
        h.paso();
        ExprP b = mk(EK::Binary, cur().loc);
        b->s = T[p++].s;
        b->a.push_back(std::move(l));
        b->a.push_back(unary());
        l = std::move(b);
    }
    return l;
}

ExprP Parser::unary() {
    Hondo h(*this, false);
    if (is("try")) {
        h.paso();
        ExprP u = mk(EK::Unary, cur().loc);
        u->s = T[p++].s;
        u->a.push_back(unary());
        return u;
    }
    if (is("-")) {
        h.paso();
        Loc l = cur().loc;
        p++;
        ExprP e = unary();
        if (e->k == EK::Int) { e->ival = -e->ival; e->loc = l; return e; }
        if (e->k == EK::Float) { e->fval = -e->fval; e->loc = l; return e; }
        ExprP u = mk(EK::Unary, l);
        u->s = "-";
        u->a.push_back(std::move(e));
        return u;
    }
    return postfix();
}

void Parser::args(std::vector<ExprP>& out, const char* close, std::vector<std::string>* names) {
    while (!is(close)) {
        if (names) {
            if (cur().t == Tk::Ident && tokIs(at(1), ":")) {
                names->push_back(cur().s);
                p += 2;
            } else {
                names->push_back("");
            }
        }
        out.push_back(expr());
        if (!accept(",")) break;
    }
    expect(close, M("al final de la lista"));
}

ExprP Parser::postfix() {
    Hondo h(*this, false);
    ExprP e = primary();
    while (true) {
        if (is("(") || is("[") || is(".") || is("with")) h.paso();
        if (is("(")) {
            if (e->k != EK::Name)
                fail(cur().loc, M("solo se pueden llamar funciones por su nombre"));
            Loc l = e->loc;
            p++;
            ExprP c = mk(EK::Call, l);
            c->s = e->s;
            c->qual = e->qual;  // modulo.funcion(...)
            args(c->a, ")", &c->argNames);
            e = std::move(c);
        } else if (is("[")) {
            ExprP ix = mk(EK::Index, cur().loc);
            p++;
            ix->a.push_back(std::move(e));
            ix->a.push_back(is(":") ? nullptr : expr());
            if (accept(":")) {  // xs[a:b], xs[a:], xs[:b]
                ix->range = true;
                ix->a.push_back(is("]") ? nullptr : expr());
            } else if (!ix->a[1]) {
                fail(cur().loc, M("falta el índice"), M("por ejemplo: xs[0] o xs[1:3]"));
            }
            expect("]", M("al final del índice"));
            e = std::move(ix);
        } else if (is("with")) {
            // p with { campo: valor, ... }: una copia de p con esos campos cambiados.
            ExprP w = mk(EK::With, cur().loc);
            p++;
            w->a.push_back(std::move(e));
            if (accept("[")) {  // m with ["pan": 4]: un diccionario con esas claves agregadas o cambiadas
                w->isMap = true;
                while (!is("]")) {
                    w->a.push_back(expr());
                    expect(":", M("entre la clave y el valor"), M("por ejemplo: m with [\"pan\": 4]"));
                    w->a.push_back(expr());
                    if (!accept(",")) break;
                }
                expect("]", M("al final de las claves de with"));
                e = std::move(w);
                continue;
            }
            expect("{", M("después de with"), M("por ejemplo: p with { x: 1.0 } o m with [\"pan\": 4]"));
            skipSep();
            while (!is("}")) {
                w->argNames.push_back(ident(M("el nombre de un campo")));
                expect(":", M("después del campo"), M("por ejemplo: p with { x: 1.0 }"));
                w->a.push_back(expr());
                if (is("}")) break;
                if (!isSep() && !is(","))
                    fail(cur().loc, M("se esperaba ',' o un salto de línea entre campos, pero encontré ") + describe(cur()));
                while (isSep() || is(",")) p++;
            }
            p++;
            e = std::move(w);
        } else if (is(".")) {
            Loc l = cur().loc;
            p++;
            std::string f;
            if (cur().t == Tk::Int) f = T[p++].s;  // t.0: un elemento de una tupla
            else f = ident(M("un nombre después de '.'"));
            if (e->k == EK::Name && e->qual.empty()) {
                // Arena.Dato o variable.campo: lo decide el análisis semántico.
                e->qual = e->s;
                e->s = f;
            } else {
                ExprP fe = mk(EK::Field, l);
                fe->s = f;
                fe->a.push_back(std::move(e));
                e = std::move(fe);
            }
        } else {
            break;
        }
    }
    return e;
}

bool Parser::lambdaAhead() const {
    // ( ) =>   |   ( a , b ) =>
    size_t k = 1;
    if (tokIs(at(k), ")")) return tokIs(at(k + 1), "=>");
    while (true) {
        if (at(k).t != Tk::Ident) return false;
        k++;
        if (tokIs(at(k), ")")) return tokIs(at(k + 1), "=>");
        if (!tokIs(at(k), ",")) return false;
        k++;
    }
}

ExprP Parser::lambda() {
    ExprP l = mk(EK::Lambda, cur().loc);
    if (accept("(")) {
        while (!is(")")) {
            l->params.push_back(ident(M("un parámetro")));
            if (!accept(",")) break;
        }
        expect(")", M("al final de los parámetros"));
    } else {
        l->params.push_back(ident(M("un parámetro")));
    }
    expect("=>", M("en la función anónima"));
    l->a.push_back(expr());
    return l;
}

ExprP Parser::primary() {
    const Token& t = cur();
    switch (t.t) {
        case Tk::Int: {
            ExprP e = mk(EK::Int, t.loc);
            e->ival = t.i;
            p++;
            return e;
        }
        case Tk::Float: {
            ExprP e = mk(EK::Float, t.loc);
            e->fval = t.f;
            p++;
            return e;
        }
        case Tk::Str: {
            ExprP e = mk(EK::Str, t.loc);
            e->s = t.s;
            p++;
            return e;
        }
        case Tk::Ident: {
            if (tokIs(at(1), "=>")) return lambda();
            ExprP e = mk(EK::Name, t.loc);
            e->s = t.s;
            p++;
            return e;
        }
        default: break;
    }
    if (is("true") || is("false")) {
        ExprP e = mk(EK::Bool, t.loc);
        e->bval = is("true");
        p++;
        return e;
    }
    if (is("(")) {
        if (lambdaAhead()) return lambda();
        Loc l = cur().loc;
        p++;
        ExprP e = expr();
        if (accept(",")) {  // (a, b): una tupla
            ExprP c = mk(EK::Call, l);
            c->a.push_back(std::move(e));
            skipNL();
            do {
                skipNL();
                if (is(")")) break;  // coma final
                c->a.push_back(expr());
                skipNL();
            } while (accept(","));
            expect(")", M("al final de la tupla"));
            if (c->a.size() < 2)  // (1,)
                fail(l, M("una tupla lleva al menos 2 elementos"),
                     M("para un solo valor no hacen falta paréntesis ni coma: escribe solo el valor"));
            if (c->a.size() > kMaxTupla)
                fail(l, M("una tupla tiene de 2 a ") + std::to_string(kMaxTupla) + M(" elementos"),
                     M("para más valores, declara un type"));
            c->s = "(" + std::to_string(c->a.size()) + ")";
            return c;
        }
        expect(")", M("para cerrar el paréntesis"));
        return e;
    }
    if (is("[")) {
        ExprP e = mk(EK::SliceLit, t.loc);
        p++;
        if (is(":") && tokIs(at(1), "]")) {  // [:], el diccionario vacío
            p += 2;
            e->isMap = true;
            return e;
        }
        if (accept("]")) return e;
        ExprP first = expr();
        if (accept(":")) {  // ["pan": 3, "leche": 2]
            e->isMap = true;
            e->a.push_back(std::move(first));
            e->a.push_back(expr());
            while (accept(",") && !is("]")) {
                e->a.push_back(expr());
                expect(":", M("entre la clave y el valor"), M("por ejemplo: [\"pan\": 3, \"leche\": 2]"));
                e->a.push_back(expr());
            }
            expect("]", M("al final del diccionario"));
            return e;
        }
        e->a.push_back(std::move(first));
        if (accept(",")) args(e->a, "]");
        else expect("]", M("al final de la lista"));
        return e;
    }
    if (is("{")) return block();
    if (is("if")) return ifExpr();
    if (is("match")) return matchExpr();
    if (is("!")) fail(t.loc, M("'!' solo se usa en tipos (!int)"), M("para negar se escribe 'not', por ejemplo: not listo"));
    if (is("unsafe")) {
        p++;
        if (!is("{"))
            fail(cur().loc, M("se esperaba '{' después de unsafe"), M("por ejemplo: unsafe { xs[i] }"));
        ExprP b = block();
        b->isUnsafe = true;
        return b;
    }
    fail(t.loc, M("se esperaba una expresión, pero encontré ") + describe(t));
}

ExprP Parser::block() {
    ExprP b = mk(EK::Block, cur().loc);
    expect("{", M("para abrir el bloque"));
    skipSep();
    while (!is("}")) {
        if (atEnd()) fail(b->loc, M("falta '}' para cerrar este bloque"));
        try {
            b->stmts.push_back(stmt());
            for (auto& x : extra) b->stmts.push_back(std::move(x));
            extra.clear();
            if (is("}")) break;
            if (!isSep())
                fail(cur().loc, M("se esperaba un salto de línea o '}' después de la instrucción, pero encontré ") +
                                    describe(cur()));
        } catch (CompileError&) {
            extra.clear();
            // Recuperación: se descarta la instrucción hasta el fin de la línea (o del
            // bloque) y se sigue, para informar varios errores de una vez.
            if (diag.errors >= 20) throw;
            int depth = 0;
            while (!atEnd()) {
                if (depth == 0 && (cur().t == Tk::NL || is("}"))) break;
                if (is("(") || is("[") || is("{")) depth++;
                if (is(")") || is("]") || is("}")) depth--;
                p++;
            }
            if (is("}")) break;
        }
        skipSep();
    }
    p++;
    return b;
}

// match valor { Patrón => expresión ... }
ExprP Parser::matchExpr() {
    ExprP e = mk(EK::Match, cur().loc);
    p++;
    e->a.push_back(expr());
    expect("{", M("después del valor del match"), M("por ejemplo: match f { Circulo(r) => r * r, Vacio => 0.0 }"));
    skipSep();
    while (!is("}")) {
        if (atEnd()) fail(e->loc, M("falta '}' para cerrar el match"));
        Pattern pt;
        pt.loc = cur().loc;
        if (accept("else")) {
            pt.k = Pattern::Else;
        } else if (cur().t == Tk::Ident) {
            pt.k = Pattern::Variant;
            pt.name = T[p++].s;
            if (accept(".")) {  // modulo.Variante
                pt.qual = pt.name;
                pt.name = ident(M("una variante después de '") + pt.qual + ".'");
            }
            if (accept("(")) {
                pt.parens = true;
                while (!is(")")) {
                    pt.binds.push_back(ident(M("un nombre para el campo")));
                    if (!accept(",")) break;
                }
                expect(")", M("para cerrar el patrón"));
            }
        } else if (cur().t == Tk::Int || cur().t == Tk::Str || is("true") || is("false") || is("-")) {
            pt.k = Pattern::Lit;
            pt.lit = unary();
        } else {
            fail(cur().loc, M("se esperaba un caso (una variante, un valor o else), pero encontré ") + describe(cur()),
                 M("por ejemplo: Circulo(r) => 3.14 * r * r"));
        }
        expect("=>", M("después del caso"), M("por ejemplo: Vacio => 0.0"));
        e->a.push_back(expr());
        e->pats.push_back(std::move(pt));
        if (is("}")) break;
        if (!isSep() && !is(","))
            fail(cur().loc, M("se esperaba ',' o un salto de línea entre casos, pero encontré ") + describe(cur()));
        while (isSep() || is(",")) p++;
    }
    p++;
    return e;
}

ExprP Parser::ifExpr() {
    ExprP e = mk(EK::If, cur().loc);
    p++;
    e->a.push_back(expr());
    if (!is("{"))
        fail(cur().loc, M("se esperaba '{' después de la condición del if, pero encontré ") + describe(cur()));
    e->a.push_back(block());
    size_t save = p;
    skipNL();
    if (accept("else")) {
        if (is("if")) e->a.push_back(ifExpr());
        else if (is("{")) e->a.push_back(block());
        else fail(cur().loc, M("se esperaba '{' o 'if' después de else, pero encontré ") + describe(cur()));
    } else {
        p = save;
    }
    return e;
}

StmtP Parser::stmt() {
    Loc l = cur().loc;
    if (is("let") || is("var")) {
        bool isVar = is("var");
        p++;
        StmtP s = std::make_unique<Stmt>(isVar ? SK::Var : SK::Let, l);
        if (is("(")) {  // let (a, b) = t: toma los elementos de una tupla
            p++;
            std::vector<std::pair<std::string, Loc>> names;
            do {
                Loc nl = cur().loc;
                names.push_back({ident(M("un nombre (o _)")), nl});
            } while (accept(","));
            expect(")", M("al final de los nombres"), M("por ejemplo: let (a, b) = par"));
            if (names.size() < 2)
                fail(l, M("para tomar los elementos de una tupla hacen falta al menos dos nombres"),
                     M("por ejemplo: let (a, b) = par"));
            if (accept(":")) fail(cur().loc, M("aquí no va un tipo"), M("anota el tipo en la tupla: let (a, b) = (1, 2.0)"));
            expect("=", M("en la declaración"), M("por ejemplo: let (a, b) = par"));
            // let $tN = valor; let a = $tN.0; let b = $tN.1 ($ no puede estar en un nombre)
            std::string tmp = "$t" + std::to_string(++tuplas);
            s->k = SK::Let;
            s->name = tmp;
            s->e = expr();
            for (size_t i = 0; i < names.size(); i++) {
                if (names[i].first == "_") continue;
                StmtP d = std::make_unique<Stmt>(isVar ? SK::Var : SK::Let, names[i].second);
                d->name = names[i].first;
                ExprP base = mk(EK::Name, names[i].second);
                base->s = tmp;
                ExprP fe = mk(EK::Field, names[i].second);
                fe->s = std::to_string(i);
                fe->ival = (int64_t)names.size();  // cuántos nombres hay (para el mensaje de error)
                fe->tupleDestr = true;
                fe->a.push_back(std::move(base));
                d->e = std::move(fe);
                extra.push_back(std::move(d));
            }
            return s;
        }
        s->name = ident(M("el nombre de la variable"));
        if (accept(":")) s->ann = type();
        expect("=", isVar ? M("en la declaración var") : M("en la declaración let"),
               isVar ? M("por ejemplo: var total = 0") : M("por ejemplo: let total = a + b"));
        s->e = expr();
        return s;
    }
    struct { const char* kw; SK k; } simple[] = {
        {"load", SK::Load}, {"unload", SK::Unload}, {"start", SK::Start}, {"stop", SK::Stop}};
    for (auto& sm : simple) {
        if (accept(sm.kw)) {
            StmtP s = std::make_unique<Stmt>(sm.k, l);
            s->loc = cur().loc;
            s->name = ident(sm.k == SK::Start || sm.k == SK::Stop ? M("el nombre de un proceso")
                                                                   : M("el nombre de una arena"));
            if (accept(".")) {  // modulo.proceso, modulo.Arena
                s->qual = s->name;
                s->name = ident(M("un nombre después de '") + s->qual + ".'");
            }
            // load A from "archivo" / unload A to "archivo" (from y to no son palabras clave)
            const char* prep = sm.k == SK::Load ? "from" : sm.k == SK::Unload ? "to" : nullptr;
            if (prep && cur().t == Tk::Ident && cur().s == prep) {
                p++;
                s->e = expr();
            }
            if (sm.k == SK::Start && accept("on")) {
                if (!(cur().t == Tk::Ident && cur().s == "error"))
                    fail(cur().loc, M("se esperaba 'error' después de 'start ") + s->name + " on'",
                         M("por ejemplo: start ") + s->name + " on error continue");
                p++;
                if (is("stop")) s->onError = OnError::Stop;
                else if (cur().t == Tk::Ident && cur().s == "continue") s->onError = OnError::Continue;
                else if (cur().t == Tk::Ident && cur().s == "exit") s->onError = OnError::Exit;
                else
                    fail(cur().loc, M("qué hacer ante un error: se esperaba stop, continue o exit, pero encontré ") +
                                        describe(cur()),
                         M("stop detiene el proceso (por defecto), continue lo mantiene activo y exit termina el programa"));
                p++;
            }
            return s;
        }
    }
    ExprP e = expr();
    if (is("=") && e->k == EK::Index && !e->range) {  // p[i] = v (punteros crudos)
        StmtP s = std::make_unique<Stmt>(SK::Store, e->loc);
        p++;
        s->target = std::move(e);
        s->e = expr();
        return s;
    }
    if (is("=")) {
        if (e->k != EK::Name)
            fail(cur().loc, M("solo se puede asignar a un dato"), M("por ejemplo: Contador = Contador + 1"));
        StmtP s = std::make_unique<Stmt>(SK::Assign, e->loc);
        s->name = e->s;
        s->qual = e->qual;
        p++;
        s->e = expr();
        return s;
    }
    StmtP s = std::make_unique<Stmt>(SK::Expr, l);
    s->e = std::move(e);
    return s;
}

}  // namespace

Program parse(std::vector<Token> toks) {
    Parser ps(std::move(toks));
    return ps.program();
}

std::unique_ptr<FnDecl> reparseFn(const std::vector<Token>& toks) {
    Program Q = parse(toks);
    if (Q.fns.size() != 1) return nullptr;
    return std::move(Q.fns[0]);
}
