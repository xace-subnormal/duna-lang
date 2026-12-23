// Generación de código de las funciones incluidas (print, len, sort, textos...).
#include "codegen_interno.h"

namespace cg_i {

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
                if (!d->isOpaque) emit("call void @duna_print_str(ptr " + str((i ? ", " : "") + d->fields[i].name + ": ") + ")");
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
    if (n == "frame_size") {
        std::string w = expr(A[0].get()).r, h = expr(A[1].get()).r;
        emit("call void @duna_cuadro(i64 " + w + ", i64 " + h + ", i64 " + line + ")");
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
    if (n == "capture_mouse" || n == "fullscreen") {
        emit("call void @" + std::string(n == "fullscreen" ? "duna_pantalla_completa" : "duna_capturar_raton") + "(i1 zeroext " + expr(A[0].get()).r + ")");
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

}  // namespace cg_i
