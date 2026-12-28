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
#include "codegen_interno.h"

namespace cg_i {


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
    // Al salir, de lo que reservó el bucle solo hace falta el resultado.
    const Type& rt = f->ret;
    bool texto = !rt.fallible && rt.k == TK::Str, trozo = !rt.fallible && rt.k == TK::Slice && rt.width != 2 && plano(rt.elem(0));
    if (!tailMarca.empty() && v.r != "poison" && !rt.isVoid() && (plano(rt) || texto || trozo)) {
        if (plano(rt)) {
            emit("call void @duna_scratch_fin(ptr " + tailMarca + ", ptr null, i64 0)");
        } else {
            std::string res = reservaLocal(lty(rt)), lista = reservaLocal("{ ptr, i64 }");
            emit("store " + lty(rt) + " " + v.r + ", ptr " + res);
            emit("store ptr " + res + ", ptr " + lista);
            Val ge = op("getelementptr { ptr, i64 }, ptr " + lista + ", i32 0, i32 1", Type::of(TK::Int));
            emit("store i64 " + std::to_string(texto ? 1 : sizeOf(rt.elem(0))) + ", ptr " + ge.r);
            emit("call void @duna_scratch_fin(ptr " + tailMarca + ", ptr " + lista + ", i64 1)");
            v = op("load " + lty(rt) + ", ptr " + res, rt);
        }
    }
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

std::string desc(const Type& t) {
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
declare void @duna_scratch_fin(ptr, ptr, i64) nounwind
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
declare void @duna_parallel_for_x(ptr, ptr, i64, i64) nounwind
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
declare void @duna_pantalla_completa(i1 zeroext) nounwind
declare void @duna_cuadro(i64, i64, i64) nounwind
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

}  // namespace cg_i


std::string codegen(Program& P, const std::string& sourceName, bool debug) {
    using namespace cg_i;
    CG cg(P);
    if (debug) cg.enableDebug();
    return cg.run(sourceName);
}
