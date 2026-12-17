// Generación de código de las expresiones.
#include "codegen_interno.h"

namespace cg_i {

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
        al += lty(f->params[i].ty) + " " + coerce(args[i], f->params[i].ty).r;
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

}  // namespace cg_i
