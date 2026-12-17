// Emisor del dialecto MLIR "duna" (ver mlir/DunaOps.td y mlir/duna-opt.cpp).
#include "mlir.h"

#include "idioma.h"

#include <map>
#include <sstream>

namespace {

struct Unsupported {
    std::string why;
};

struct V {
    std::string r, ty;  // valor SSA y tipo MLIR
    std::string elem = "";  // en un slice ({ ptr, i64 }), el tipo MLIR de sus elementos
};

const char* const SliceTy = "!llvm.struct<(ptr, i64)>";

class Emitter {
public:
    std::string out;
    int n = 0;
    std::vector<std::map<std::string, V>> env;
    bool experimental = false;  // dunac mlir --experimental
    bool usedExperimental = false;

    // Una función experimental: sin --experimental, la fn queda fuera con un motivo.
    void needExperimental(const std::string& what) {
        if (!experimental) throw Unsupported{M("usa ") + what + M(", que es experimental (actívalo con dunac mlir --experimental)")};
        usedExperimental = true;
    }

    std::string ty(const Type& t) {
        if (t.fallible) throw Unsupported{M("usa valores que pueden ser errores")};
        switch (t.k) {
            case TK::Int: return "i64";
            case TK::Float: return "f64";
            case TK::Bool: return "i1";
            case TK::I32: return "i32";
            case TK::F32: return "f32";
            case TK::U8: return "i8";
            case TK::Slice:
                // Experimental: un slice de números llega como { ptr, i64 }, igual que en codegen.
                if ((isIntK(t.elem(0).k) || isFloatK(t.elem(0).k)) && !t.elem(0).fallible) {
                    needExperimental(M("el slice ") + typeName(t));
                    return SliceTy;
                }
                [[fallthrough]];
            case TK::Struct:
                // Experimental: un struct (o tupla) de números va por valor, como en codegen.
                if (t.k == TK::Struct && numericStruct(t)) {
                    needExperimental(M("el tipo ") + typeName(t));
                    std::string r = "!llvm.struct<(";
                    for (size_t i = 0; i < t.s->fields.size(); i++) r += (i ? ", " : "") + ty(t.s->fields[i].ty);
                    return r + ")>";
                }
                [[fallthrough]];
            default: throw Unsupported{M("usa el tipo ") + typeName(t)};
        }
    }
    // Un struct o tupla cuyos campos son todos números (sin enums, diccionarios ni anidados).
    static bool numericStruct(const Type& t) {
        const StructDecl* d = t.s;
        if (!d || d->isEnum || d->parent || d->mapEntry || d->isGeneric() || d->fields.empty()) return false;
        for (auto& f : d->fields)
            if (f.ty.fallible || !(isIntK(f.ty.k) || isFloatK(f.ty.k))) return false;
        return true;
    }
    // ¿Aparece el nombre n en e?
    static bool mentions(Expr* e, const std::string& n) {
        if (!e) return false;
        if (e->k == EK::Name && e->s == n) return true;
        for (auto& c : e->a)
            if (mentions(c.get(), n)) return true;
        for (auto& st : e->stmts)
            if (mentions(st->e.get(), n)) return true;
        return false;
    }
    // Un fold (acc, x) => acc ⊕ g(x) con ⊕ en +, *, min o max, en enteros (donde son
    // asociativos y conmutativos, también al desbordar) y g sin acc.
    static bool assocFold(Expr* f, const std::string& t) {
        if ((t != "i64" && t != "i32" && t != "i8") || f->k != EK::Lambda || f->params.size() != 2) return false;
        Expr* b = f->a[0].get();
        bool op = (b->k == EK::Binary && (b->s == "+" || b->s == "*")) ||
                  (b->k == EK::Call && !b->fn && !b->st && (b->s == "min" || b->s == "max") && b->a.size() == 2);
        if (!op) return false;
        const std::string& acc = f->params[0];
        auto isAcc = [&](Expr* x) { return x->k == EK::Name && x->s == acc; };
        Expr *l = b->a[0].get(), *r = b->a[1].get();
        return (isAcc(l) && !mentions(r, acc)) || (isAcc(r) && !mentions(l, acc));
    }
    static std::string sym(const std::string& s) { return "@\"" + s + "\""; }
    std::string fresh() { return "%v" + std::to_string(n++); }
    V op(const std::string& ins, const std::string& t, int ind) {
        std::string r = fresh();
        out += std::string(ind, ' ') + r + " = " + ins + "\n";
        return {r, t};
    }
    V lookup(const std::string& s) {
        for (auto it = env.rbegin(); it != env.rend(); ++it)
            if (it->count(s)) return it->at(s);
        throw Unsupported{M("usa ") + ("'" + s + "'")};
    }
    bool isF(const std::string& t) { return t == "f64" || t == "f32"; }

    V constant(Expr* e, int ind) {
        std::string t = ty(e->ty);
        if (e->k == EK::Bool) return op(std::string("arith.constant ") + (e->bval ? "true" : "false"), "i1", ind);
        if (e->k == EK::Float || isF(t)) {
            std::ostringstream s;
            s.precision(17);
            s << std::scientific << (e->k == EK::Float ? e->fval : (double)e->ival);
            return op("arith.constant " + s.str() + " : " + t, t, ind);
        }
        return op("arith.constant " + std::to_string(e->ival) + " : " + t, t, ind);
    }

    // Una función (lambda o fn con nombre) como región, con un argumento por tipo.
    void region(Expr* f, const std::vector<std::string>& argTys, int ind) {
        std::vector<std::string> as;
        std::string head, args, tys;
        for (size_t i = 0; i < argTys.size(); i++) {
            as.push_back("%a" + std::to_string(n++));
            head += (i ? ", " : "") + as[i] + ": " + argTys[i];
            args += (i ? ", " : "") + as[i];
            tys += (i ? ", " : "") + argTys[i];
        }
        out += "{\n" + std::string(ind + 2, ' ') + "^bb0(" + head + "):\n";
        V r;
        if (f->k == EK::Lambda && f->params.size() == argTys.size()) {
            env.emplace_back();
            for (size_t i = 0; i < as.size(); i++) env.back()[f->params[i]] = {as[i], argTys[i]};
            r = expr(f->a[0].get(), ind + 2);
            env.pop_back();
        } else if (f->k == EK::Name && f->fn && !f->fn->isInline) {
            r = op("func.call " + sym(f->fn->name) + "(" + args + ") : (" + tys + ") -> " + ty(f->fn->ret), ty(f->fn->ret),
                   ind + 2);
        } else {
            throw Unsupported{M("pasa una función que no es anónima ni una fn con nombre")};
        }
        out += std::string(ind + 2, ' ') + "duna.yield " + r.r + " : " + r.ty + "\n" + std::string(ind, ' ') + "}\n";
    }

    // Un flujo: range |> map |> filter. Devuelve el valor !duna.stream<T>.
    V stream(Expr* e, int ind) {
        if (e->k == EK::Name && e->ty.k == TK::Slice) {
            V s = expr(e, ind);
            V p = op("llvm.extractvalue " + s.r + "[0] : " + s.ty, "!llvm.ptr", ind);
            V len = op("llvm.extractvalue " + s.r + "[1] : " + s.ty, "i64", ind);
            std::string st = "!duna.stream<" + s.elem + ">";
            return op("duna.from " + p.r + ", " + len.r + " : !llvm.ptr -> " + st, st, ind);
        }
        if (e->k != EK::Call || e->fn || e->st) throw Unsupported{M("usa un slice (solo se admiten tuberías sobre range)")};
        if (e->s == "range") {
            V lo = e->a.size() == 1 ? op("arith.constant 0 : i64", "i64", ind) : expr(e->a[0].get(), ind);
            V hi = expr(e->a[e->a.size() == 1 ? 0 : 1].get(), ind);
            return op("duna.range " + lo.r + ", " + hi.r + " : !duna.stream<i64>", "!duna.stream<i64>", ind);
        }
        if (e->s == "map" || e->s == "filter") {
            V s = stream(e->a[0].get(), ind);
            std::string in = s.ty.substr(13, s.ty.size() - 14);
            std::string outT = e->s == "map" ? "!duna.stream<" + ty(e->ty.elem(0)) + ">" : s.ty;
            std::string r = fresh();
            out += std::string(ind, ' ') + r + " = duna." + e->s + " " + s.r + " : " + s.ty + " -> " + outT + " ";
            region(e->a[1].get(), {in}, ind);
            return {r, outT};
        }
        throw Unsupported{M("usa ") + ("'" + e->s) + M("' en una tubería")};
    }

    V expr(Expr* e, int ind) {
        switch (e->k) {
            case EK::Int:
            case EK::Float:
            case EK::Bool: return constant(e, ind);
            case EK::Name:
                if (e->slot || e->st) throw Unsupported{M("usa datos o enums")};
                return lookup(e->s);
            case EK::Unary: {
                V v = expr(e->a[0].get(), ind);
                if (e->s == "not") {
                    V t = op("arith.constant true", "i1", ind);
                    return op("arith.xori " + v.r + ", " + t.r + " : i1", "i1", ind);
                }
                if (e->s == "-") {
                    if (isF(v.ty)) return op("arith.negf " + v.r + " : " + v.ty, v.ty, ind);
                    V z = op("arith.constant 0 : " + v.ty, v.ty, ind);
                    return op("arith.subi " + z.r + ", " + v.r + " : " + v.ty, v.ty, ind);
                }
                throw Unsupported{M("usa ") + ("'" + e->s + "'")};
            }
            case EK::Binary: {
                if (e->s == "else") throw Unsupported{M("usa else con errores")};
                V l = expr(e->a[0].get(), ind), r = expr(e->a[1].get(), ind);
                const std::string& o = e->s;
                if (o == "and" || o == "or") return op("arith." + std::string(o == "and" ? "andi " : "ori ") + l.r + ", " + r.r + " : i1", "i1", ind);
                bool f = isF(l.ty), u = l.ty == "i8";
                static const std::map<std::string, std::string> ia = {{"+", "addi"}, {"-", "subi"}, {"*", "muli"}, {"/", "divsi"}, {"%", "remsi"}};
                static const std::map<std::string, std::string> fa = {{"+", "addf"}, {"-", "subf"}, {"*", "mulf"}, {"/", "divf"}, {"%", "remf"}};
                if (ia.count(o)) {
                    std::string name = f ? fa.at(o) : ia.at(o);
                    if (u && o == "/") name = "divui";
                    if (u && o == "%") name = "remui";
                    return op("arith." + name + " " + l.r + ", " + r.r + " : " + l.ty, l.ty, ind);
                }
                static const std::map<std::string, std::string> ic = {{"==", "eq"}, {"!=", "ne"}, {"<", "slt"}, {"<=", "sle"}, {">", "sgt"}, {">=", "sge"}};
                static const std::map<std::string, std::string> uc = {{"==", "eq"}, {"!=", "ne"}, {"<", "ult"}, {"<=", "ule"}, {">", "ugt"}, {">=", "uge"}};
                static const std::map<std::string, std::string> fc = {{"==", "oeq"}, {"!=", "une"}, {"<", "olt"}, {"<=", "ole"}, {">", "ogt"}, {">=", "oge"}};
                if (!ic.count(o)) throw Unsupported{M("usa ") + ("'" + o + "'")};
                if (f) return op("arith.cmpf " + fc.at(o) + ", " + l.r + ", " + r.r + " : " + l.ty, "i1", ind);
                return op("arith.cmpi " + (u ? uc : ic).at(o) + ", " + l.r + ", " + r.r + " : " + l.ty, "i1", ind);
            }
            case EK::If: {
                if (!e->hasValue) throw Unsupported{M("usa un if sin valor")};
                V c = expr(e->a[0].get(), ind);
                std::string t = ty(e->ty), r = fresh();
                out += std::string(ind, ' ') + r + " = scf.if " + c.r + " -> (" + t + ") {\n";
                V a = expr(e->a[1].get(), ind + 2);
                out += std::string(ind + 2, ' ') + "scf.yield " + a.r + " : " + t + "\n" + std::string(ind, ' ') + "} else {\n";
                V b = expr(e->a[2].get(), ind + 2);
                out += std::string(ind + 2, ' ') + "scf.yield " + b.r + " : " + t + "\n" + std::string(ind, ' ') + "}\n";
                return {r, t};
            }
            case EK::Block: {
                if (e->isUnsafe) throw Unsupported{M("usa ") + std::string("unsafe")};
                env.emplace_back();
                V v;
                for (size_t i = 0; i < e->stmts.size(); i++) {
                    Stmt* s = e->stmts[i].get();
                    if (s->k == SK::Let) env.back()[s->name] = expr(s->e.get(), ind);
                    else if (s->k == SK::Expr && i + 1 == e->stmts.size()) v = expr(s->e.get(), ind);
                    else throw Unsupported{M("tiene instrucciones que no son let")};
                }
                env.pop_back();
                if (v.r.empty()) throw Unsupported{M("tiene un bloque sin valor")};
                return v;
            }
            case EK::Call: return call(e, ind);
            case EK::Field: {
                if (e->field < 0 || e->a[0]->ty.k != TK::Struct) throw Unsupported{M("usa una expresión que el dialecto no representa")};
                V s = expr(e->a[0].get(), ind);
                std::string t = ty(e->ty);
                return op("llvm.extractvalue " + s.r + "[" + std::to_string(e->field) + "] : " + s.ty, t, ind);
            }
            default: throw Unsupported{M("usa una expresión que el dialecto no representa")};
        }
    }

    V call(Expr* e, int ind) {
        if (e->st && !e->callParam) {
            // Experimental: arma el struct campo por campo (los que faltan quedan en cero).
            std::string t = ty(e->ty);
            V agg = op("llvm.mlir.zero : " + t, t, ind);
            for (size_t i = 0; i < e->a.size(); i++) {
                int fi = i < e->fieldOf.size() ? e->fieldOf[i] : (int)i;
                V a = expr(e->a[i].get(), ind);
                if (a.ty != ty(e->st->fields[fi].ty)) throw Unsupported{M("usa una expresión que el dialecto no representa")};
                agg = op("llvm.insertvalue " + a.r + ", " + agg.r + "[" + std::to_string(fi) + "] : " + t, t, ind);
            }
            return agg;
        }
        if (e->st || e->callParam) throw Unsupported{M("crea structs o llama parámetros función")};
        if (e->fn) {
            if (e->fn->isInline || e->fn->isExtern) throw Unsupported{M("llama a ") + ("'" + e->fn->name + "'")};
            std::string args, tys;
            for (size_t i = 0; i < e->a.size(); i++) {
                V a = expr(e->a[i].get(), ind);
                args += (i ? ", " : "") + a.r;
                tys += (i ? ", " : "") + a.ty;
            }
            std::string rt = ty(e->fn->ret);
            return op("func.call " + sym(e->fn->name) + "(" + args + ") : (" + tys + ") -> " + rt, rt, ind);
        }
        const std::string& n = e->s;
        if (n == "sum" || n == "count") {
            V s = stream(e->a[0].get(), ind);
            if (n == "count") return op("duna.count " + s.r + " : " + s.ty, "i64", ind);
            std::string t = ty(e->ty);
            return op("duna.sum " + s.r + " : " + s.ty + " -> " + t, t, ind);
        }
        if (n == "len" && e->a.size() == 1 && e->a[0]->ty.k == TK::Slice) {
            V s = expr(e->a[0].get(), ind);
            if (s.elem.empty()) throw Unsupported{M("usa una expresión que el dialecto no representa")};
            return op("llvm.extractvalue " + s.r + "[1] : " + s.ty, "i64", ind);
        }
        if (n == "fold") {
            V s = stream(e->a[0].get(), ind);
            V init = expr(e->a[1].get(), ind);
            std::string t = ty(e->ty), r = fresh();
            // Experimental: acc ⊕ g(x) en enteros, con ⊕ asociativo y conmutativo, se puede
            // repartir entre hilos (--duna-lower lo vuelve a comprobar en el MLIR).
            std::string attr;
            if (experimental && assocFold(e->a[2].get(), t)) {
                needExperimental("fold");
                attr = " {parallel}";
            }
            out += std::string(ind, ' ') + r + " = duna.fold " + s.r + ", " + init.r + attr + " : " + s.ty + ", " + init.ty +
                   " -> " + t + " ";
            region(e->a[2].get(), {t, s.ty.substr(13, s.ty.size() - 14)}, ind);
            return {r, t};
        }
        if ((n == "float" || n == "int") && !e->ty.fallible) {
            V v = expr(e->a[0].get(), ind);
            std::string t = ty(e->ty);
            if (v.ty == t) return v;
            if (n == "float") return op("arith.sitofp " + v.r + " : " + v.ty + " to " + t, t, ind);
            return op("arith.fptosi " + v.r + " : " + v.ty + " to " + t, t, ind);
        }
        if ((n == "min" || n == "max") && e->a.size() == 1) {
            V s = stream(e->a[0].get(), ind);
            needExperimental("'" + n + "'" + M(" sobre una tubería"));
            std::string t = ty(e->ty);
            return op("duna." + n + " " + s.r + " {line = " + std::to_string(e->loc.line) + " : i64} : " + s.ty + " -> " + t, t,
                      ind);
        }
        if ((n == "min" || n == "max") && e->a.size() == 2) {
            V a = expr(e->a[0].get(), ind), b = expr(e->a[1].get(), ind);
            // Como CG::minmax: en float, llvm.minnum/maxnum (un NaN da el otro operando); u8 compara sin signo.
            std::string o = isF(a.ty) ? n + "numf" : n + (a.ty == "i8" ? "ui" : "si");
            return op("arith." + o + " " + a.r + ", " + b.r + " : " + a.ty, a.ty, ind);
        }
        if (n == "abs") {
            V v = expr(e->a[0].get(), ind);
            if (isF(v.ty)) return op("math.absf " + v.r + " : " + v.ty, v.ty, ind);
            return op("math.absi " + v.r + " : " + v.ty, v.ty, ind);
        }
        if (n == "sqrt" || n == "sin" || n == "cos" || n == "tan" || n == "floor") {
            V v = expr(e->a[0].get(), ind);
            if (!isF(v.ty)) v = op("arith.sitofp " + v.r + " : " + v.ty + " to f64", "f64", ind);
            return op("math." + n + " " + v.r + " : " + v.ty, v.ty, ind);
        }
        throw Unsupported{M("usa ") + ("'" + n + "'")};
    }
};

}  // namespace

std::string emitMlir(Program& P, bool experimental) {
    std::string res = std::string("// ") + M("dialecto duna generado por dunac; se baja con:") +
                      "\n//   duna-opt --duna-fuse --duna-lower --convert-scf-to-cf --convert-to-llvm --reconcile-unrealized-casts\n"
                      "module {\n";
    for (auto& f : P.fns) {
        if (f->isExtern || f->isInline || f->isGeneric()) {
            res += "  // fn " + f->name + ": " + M(f->isExtern ? "es extern" : f->isInline ? "recibe funciones" : "es genérica") + "\n";
            continue;
        }
        Emitter em;
        em.experimental = experimental;
        try {
            em.env.emplace_back();
            if (f->ret.k == TK::Slice) throw Unsupported{M("devuelve un slice")};
            std::string params;
            for (size_t i = 0; i < f->params.size(); i++) {
                std::string t = em.ty(f->params[i].ty), r = "%p" + std::to_string(i);
                params += (i ? ", " : "") + r + ": " + t;
                em.env.back()[f->params[i].name] = {r, t, t == SliceTy ? em.ty(f->params[i].ty.elem(0)) : ""};
            }
            std::string rt = em.ty(f->ret);
            V v = em.expr(f->body.get(), 4);
            res += "  func.func " + Emitter::sym(f->name) + "(" + params + ") -> " + rt +
                   (em.usedExperimental ? " attributes {duna.experimental}" : "") + " {\n" + em.out + "    func.return " +
                   v.r + " : " + rt + "\n  }\n";
        } catch (Unsupported& u) {
            res += "  // fn " + f->name + ": " + u.why + "\n";
        }
    }
    return res + "}\n";
}
