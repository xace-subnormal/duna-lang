#include "common.h"

#include "idioma.h"

#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <functional>
#include <set>

Diagnostics diag;

static std::string tkName(TK k) {
    switch (k) {
        case TK::Int: return "int";
        case TK::Float: return "float";
        case TK::I32: return "i32";
        case TK::U8: return "u8";
        case TK::F32: return "f32";
        case TK::Bool: return "bool";
        case TK::Str: return "string";
        case TK::Ptr: return "ptr";
        case TK::Void: return M("nada");
        case TK::Error: return "<error>";
        case TK::Struct: return "struct";
        case TK::Enum: return "enum";
        case TK::RawPtr: return M("puntero");
        case TK::Slice: return "slice";
        case TK::Stream: return M("flujo");
    }
    return "?";
}

bool isMap(const Type& t) { return t.k == TK::Slice && t.e1 == TK::Struct && t.s && t.s->mapEntry; }

std::string typeName(const Type& t) {
    if (t.fallible) return "!" + typeName(t.base());
    if (isMap(t)) return "[" + typeName(t.s->fields[0].ty) + ": " + typeName(t.s->fields[1].ty) + "]";
    if (t.k == TK::Struct || t.k == TK::Enum) return t.s->name;
    if (t.k == TK::RawPtr) return "*" + typeName(t.elem(0));
    if (t.k == TK::Slice) return "[]" + typeName(t.elem(0));
    if (t.k == TK::Stream) {
        if (t.width == 2) return M("flujo de (") + typeName(t.elem(0)) + ", " + typeName(t.elem(1)) + ")";
        return M("flujo de ") + typeName(t.elem(0));
    }
    return tkName(t.k);
}

bool hasStr(const Type& t) {
    if (t.k == TK::Str) return true;
    if (t.k == TK::Slice || t.k == TK::Stream)  // un elemento slice también tiene datos fuera de línea
        return outOfLine(t.elem(0)) || (t.width == 2 && outOfLine(t.elem(1)));
    if (t.k == TK::Struct)  // un campo slice también tiene datos fuera de línea
        for (auto& f : t.s->fields)
            if (f.ty.k == TK::Slice || hasStr(f.ty)) return true;
    if (t.k == TK::Enum)
        for (auto& v : t.s->variants)
            if (hasStr(Type::structOf(v.get()))) return true;
    return false;
}

bool recursive(const Type& t) {
    if ((t.k != TK::Struct && t.k != TK::Enum) || !t.s || t.s->parent) return false;
    const StructDecl* d = t.s;
    if (d->rec >= 0) return d->rec;
    std::set<const StructDecl*> seen;
    std::function<bool(const Type&)> reach = [&](const Type& x) -> bool {
        if (x.k == TK::Slice || x.k == TK::Stream) return reach(x.elem(0)) || (x.width == 2 && reach(x.elem(1)));
        if ((x.k != TK::Struct && x.k != TK::Enum) || !x.s) return false;
        const StructDecl* s = x.s->parent ? x.s->parent : x.s;
        if (s == d) return true;
        if (!seen.insert(s).second) return false;
        for (auto& f : s->fields)
            if (reach(f.ty)) return true;
        for (auto& v : s->variants)
            for (auto& f : v->fields)
                if (reach(f.ty)) return true;
        return false;
    };
    bool r = false;
    for (auto& f : d->fields) r = r || reach(f.ty);
    for (auto& v : d->variants)
        for (auto& f : v->fields) r = r || reach(f.ty);
    d->rec = r;
    return r;
}

int sizeOf(const Type& t) {
    switch (t.k) {
        case TK::Bool:
        case TK::U8: return 1;
        case TK::I32:
        case TK::F32: return 4;
        case TK::Struct: return t.s->size;
        case TK::Enum: return 8 + 8 * t.s->payloadWords;
        case TK::Slice:
        case TK::Str: return 16;
        default: return 8;
    }
}

int alignOf(const Type& t) {
    switch (t.k) {
        case TK::Bool:
        case TK::U8: return 1;
        case TK::I32:
        case TK::F32: return 4;
        case TK::Struct: return t.s->align;
        case TK::Enum: return 8;
        default: return 8;
    }
}

int Diagnostics::addFile(const std::string& f, const std::string& src) {
    std::vector<std::string> ls;
    std::string cur;
    for (char c : src) {
        if (c == '\n') {
            ls.push_back(cur);
            cur.clear();
        } else if (c != '\r') {
            cur += c;
        }
    }
    ls.push_back(cur);
    files.push_back(f);
    fileLines.push_back(std::move(ls));
    return (int)files.size() - 1;
}

void Diagnostics::load(const std::string& f, const std::string& src) {
    files.clear();
    fileLines.clear();
    addFile(f, src);
    file = f;
    lines.clear();
    std::string cur;
    for (char c : src) {
        if (c == '\n') {
            lines.push_back(cur);
            cur.clear();
        } else if (c != '\r') {
            cur += c;
        }
    }
    lines.push_back(cur);
    color = isatty(2);
}

void Diagnostics::report(bool isErr, Loc l, const std::string& msg, const std::string& hint) {
    if (isErr) errors++; else warnings++;
    if (sink) {
        sink->push_back({isErr, l, msg, hint});
        return;
    }
    const char* R = color ? "\033[0m" : "";
    const char* B = color ? "\033[1m" : "";
    const char* K = color ? (isErr ? "\033[1;31m" : "\033[1;33m") : "";
    const char* L = color ? "\033[1;34m" : "";
    const char* H = color ? "\033[1;36m" : "";

    fprintf(stderr, "%s%s%s%s: %s%s\n", K, isErr ? "error" : M("aviso"), R, B, msg.c_str(), R);
    std::string pad = " ";
    if (l.line > 0) {
        std::string num = std::to_string(l.line);
        pad = std::string(num.size(), ' ');
        bool known = l.file >= 0 && l.file < (int)files.size();
        const std::string& fname = known ? files[l.file] : file;
        const std::vector<std::string>& flines = known ? fileLines[l.file] : lines;
        fprintf(stderr, "%s%s-->%s %s:%d:%d\n", pad.c_str(), L, R, fname.c_str(), l.line, l.col);
        if (l.line <= (int)flines.size()) {
            const std::string& text = flines[l.line - 1];
            // Prefijo con espacios (respetando tabs) hasta la columna, contando UTF-8.
            std::string caret;
            int col = 1;
            for (size_t i = 0; i < text.size() && col < l.col; i++) {
                unsigned char c = text[i];
                if ((c & 0xC0) == 0x80) continue;
                caret += (c == '\t') ? '\t' : ' ';
                col++;
            }
            fprintf(stderr, "%s %s|%s\n", pad.c_str(), L, R);
            fprintf(stderr, "%s%s |%s %s\n", L, num.c_str(), R, text.c_str());
            fprintf(stderr, "%s %s|%s %s%s^%s\n", pad.c_str(), L, R, caret.c_str(), K, R);
        }
    }
    if (!hint.empty()) fprintf(stderr, "%s %s= %s:%s %s\n", pad.c_str(), H, M("ayuda"), R, hint.c_str());
    fputc('\n', stderr);
}

static size_t levenshtein(const std::string& a, const std::string& b) {
    std::vector<size_t> prev(b.size() + 1), cur(b.size() + 1);
    for (size_t j = 0; j <= b.size(); j++) prev[j] = j;
    for (size_t i = 1; i <= a.size(); i++) {
        cur[0] = i;
        for (size_t j = 1; j <= b.size(); j++) {
            size_t cost = (tolower(a[i - 1]) == tolower(b[j - 1])) ? 0 : 1;
            cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + cost});
        }
        std::swap(prev, cur);
    }
    return prev[b.size()];
}

std::string suggest(const std::string& name, const std::vector<std::string>& cands) {
    std::string best;
    size_t bestD = std::max<size_t>(1, name.size() / 3) + 1;
    for (auto& c : cands) {
        size_t d = levenshtein(name, c);
        if (d < bestD) {
            bestD = d;
            best = c;
        }
    }
    return best;
}
