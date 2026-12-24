// Ver frontend.h. Está aparte de main.cpp porque no usa LLVM: así también se compila a
// WebAssembly para el playground de la página (web/).
#include "frontend.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <set>
#include <sstream>

#include "idioma.h"
#include "lexer.h"
#include "lsp.h"
#include "paquetes.h"
#include "parser.h"
#include "sema.h"
#include "sistema.h"

// Carpeta del ejecutable de dunac (ahí están duna_rt.o y ../lib).
std::string exeDir() {
    std::string s = sys::exePath();
    auto slash = sys::lastSlash(s);
    return slash == std::string::npos ? "." : s.substr(0, slash);
}

// Los archivos de Duna: junto al compilador en el proyecto (build/dunac,
// build/duna_rt.o, lib/) o instalados (PREFIX/bin/dunac, PREFIX/lib/duna/).
bool exists(const std::string& p) { return sys::readable(p); }

// Biblioteca estándar: DUNA_LIB, PREFIX/lib/duna/std o lib/ del proyecto.
std::string libDir() {
    if (const char* l = getenv("DUNA_LIB")) return l;
    std::string inst = exeDir() + "/../lib/duna/std";
    return exists(inst) ? inst : exeDir() + "/../lib";
}

// Las bibliotecas de C que piden los paquetes usados (libs en su duna.toml).
std::vector<std::string> libsDePaquetes;

// Lexer, parser (con los módulos de use) y análisis. Los errores quedan en diag.
Program frontend(const std::string& file, const std::string& src, bool testMode) {
    Program P;
    try {
        P = parse(lex(src));
        P.testMode = testMode;
        // Módulos: cada archivo se lee una vez, y sus declaraciones se suman al
        // programa con el prefijo del módulo (graphics.rgb). Cada archivo usa los
        // módulos que nombra en sus use, con ese nombre (o el de 'as').
        std::map<std::string, int> loaded;  // ruta completa → módulo
        P.mods.push_back(ModInfo{"", "", file, {}});
        if (pkg::Resolved L = pkg::projectLibs(file); !L.error.empty()) diag.error(Loc{}, L.error, L.hint);
        else
            for (auto& l : L.libs)
                if (std::find(libsDePaquetes.begin(), libsDePaquetes.end(), "-l" + l) == libsDePaquetes.end())
                    libsDePaquetes.push_back("-l" + l);
        P.fileMod[0] = 0;
        if (std::string r = sys::fullPath(file); !r.empty()) loaded[r] = 0;
        std::set<std::string> prefixes;
        for (size_t k = 0; k < P.uses.size(); k++) {
            Use u = P.uses[k];
            std::string from = diag.files[u.loc.file];
            size_t sl = sys::lastSlash(from);
            std::string dir = sl == std::string::npos ? "." : from.substr(0, sl);
            std::string path, pkgName;
            if (u.isStd) {
                path = libDir() + "/" + u.path + ".duna";
            } else if (pkg::isPackagePath(u.path)) {  // use "github.com/ana/json"
                pkg::Resolved R = pkg::resolve(file, u.path);  // con el proyecto del programa, también dentro de un paquete
                if (!R.error.empty()) {
                    diag.error(u.loc, R.error, R.hint);
                    continue;
                }
                path = R.file;
                pkgName = R.name;
                for (auto& l : R.libs)
                    if (std::find(libsDePaquetes.begin(), libsDePaquetes.end(), "-l" + l) == libsDePaquetes.end())
                        libsDePaquetes.push_back("-l" + l);
            } else {
                path = sys::isAbsolute(u.path) ? u.path : dir + "/" + u.path;
            }
            std::string r = sys::fullPath(path);
            std::ifstream mi(path, std::ios::binary);
            if (r.empty() || !mi) {
                diag.error(u.loc, u.isStd ? M("no existe el módulo '") + u.path + M("' en la biblioteca estándar (") + libDir() + ")"
                                          : M("no pude abrir '") + path + "'");
                continue;
            }
            // El nombre del módulo: el de la biblioteca o el del archivo sin carpeta ni .duna.
            std::string name = u.path;
            if (!pkgName.empty()) {
                name = pkgName;
            } else if (!u.isStd) {
                size_t s2 = sys::lastSlash(name);
                if (s2 != std::string::npos) name = name.substr(s2 + 1);
                if (name.size() > 5 && name.compare(name.size() - 5, 5, ".duna") == 0) name.resize(name.size() - 5);
            }
            int user = P.fileMod.count(u.loc.file) ? P.fileMod[u.loc.file] : 0;
            std::string alias = u.alias.empty() ? name : u.alias;
            auto lit = loaded.find(r);
            int mod;
            if (lit != loaded.end()) {
                mod = lit->second;
            } else {
                mod = (int)P.mods.size();
                std::string prefix = name;
                for (int n = 2; prefixes.count(prefix); n++) prefix = name + std::to_string(n);
                prefixes.insert(prefix);
                P.mods.push_back(ModInfo{name, prefix + ".", path, {}});
                loaded[r] = mod;
            }
            auto& imps = P.mods[user].imports;
            if (imps.count(alias) && imps[alias] != mod) {
                diag.error(u.loc, M("este archivo ya usa otro módulo llamado '") + alias + "'",
                           M("dale otro nombre: use ") + (u.isStd ? u.path : "\"" + u.path + "\"") + M(" as otro_nombre"));
                continue;
            }
            imps[alias] = mod;
            if (lit != loaded.end()) continue;
            std::stringstream ms;
            ms << mi.rdbuf();
            int idx = diag.addFile(path, ms.str());
            P.fileMod[idx] = mod;
            Program Q = parse(lex(ms.str(), idx));
            if (Q.init) diag.error(Q.initLoc, M("un módulo no puede tener init"), M("init va en el programa principal"));
            const std::string& pre = P.mods[mod].prefix;
            for (auto& x : Q.uses) P.uses.push_back(x);
            for (auto& x : Q.structs) {
                x->name = pre + x->name;
                for (auto& v : x->variants) v->name = pre + v->name;
                P.structs.push_back(std::move(x));
            }
            for (auto& x : Q.arenas) {
                x->name = pre + x->name;
                for (auto& s : x->slots) s->name = pre + s->name;
                P.arenas.push_back(std::move(x));
            }
            for (auto& x : Q.fns) {
                if (x->isExtern) x->cname = x->name;
                x->name = pre + x->name;
                P.fns.push_back(std::move(x));
            }
            for (auto& x : Q.procs) {
                x->name = pre + x->name;
                P.procs.push_back(std::move(x));
            }
        }
    } catch (CompileError&) {
    }
    if (diag.errors == 0) {
        try {
            analyze(P);
        } catch (CompileError&) {
        }
    }  // con errores de sintaxis, el AST está incompleto
    return P;
}

// Analiza un programa sin generar código, dejando los mensajes en diag.sink.
void soloRevisar(const std::string& path, const std::string& src) {
    auto* sink = diag.sink;
    diag = Diagnostics{};
    diag.sink = sink;
    diag.load(path, src);
    diag.color = false;
    frontend(path, src);
}

std::string dunacRevisar(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return "[]";
    std::stringstream ss;
    ss << in.rdbuf();
    return diagnosticsJson(soloRevisar, path, ss.str());
}
