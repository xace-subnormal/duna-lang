// dunac: compilador de Duna.
//
//   dunac run   programa.duna          compila y ejecuta
//   dunac jit   programa.duna          compila en memoria y ejecuta dentro de dunac
//   dunac build programa.duna [-o x]   genera un ejecutable
//   dunac check programa.duna          solo revisa errores
//   dunac ir    programa.duna [--opt]  muestra el LLVM IR (sin o con optimizar)
//   dunac plan  programa.duna          muestra el orden y el paralelismo de los procesos
//   dunac pkg   <comando>              paquetes (ver paquetes.h)
//
// El frontend genera LLVM IR textual; aquí LLVM (como biblioteca) lo verifica,
// lo optimiza con el pipeline -O2 y emite un objeto nativo, que se enlaza con
// el runtime (duna_rt.o) usando el compilador de C del sistema.
#include <llvm/AsmParser/Parser.h>
#include <llvm/Config/llvm-config.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/LegacyPassManager.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Verifier.h>
#include <llvm/MC/TargetRegistry.h>
#include <llvm/Passes/PassBuilder.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/SourceMgr.h>
#include <llvm/Support/TargetSelect.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/Target/TargetMachine.h>
#include <llvm/Target/TargetOptions.h>
#include <llvm/TargetParser/Host.h>
#include <llvm/Transforms/Instrumentation/AddressSanitizer.h>
#include <llvm/Transforms/Instrumentation/ThreadSanitizer.h>

// LLVM 21 recibe llvm::Triple donde LLVM 20 recibía texto.
#if LLVM_VERSION_MAJOR < 21
#define TRIPLE_ARG(t) (t).str()
#else
#define TRIPLE_ARG(t) (t)
#endif

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <algorithm>
#include <filesystem>
#include <chrono>
#include <atomic>
#include <thread>
#include <set>
#include <iostream>
#include <sstream>

#include "codegen.h"
#include "mlir.h"
#include "fmt.h"
#include "lsp.h"
#include "lexer.h"
#include "paquetes.h"
#include "parser.h"
#include "sema.h"
#include "sistema.h"
#include "idioma.h"
#include "jit.h"
#include "vivo.h"
#include "dist.h"

#ifndef DUNA_VERSION
#define DUNA_VERSION "dev"
#endif

static std::string exeDir();

// Los archivos de Duna: junto al compilador en el proyecto (build/dunac,
// build/duna_rt.o, lib/) o instalados (PREFIX/bin/dunac, PREFIX/lib/duna/).
static bool exists(const std::string& p) { return sys::readable(p); }

// Biblioteca estándar: DUNA_LIB, PREFIX/lib/duna/std o lib/ del proyecto.
static std::string libDir() {
    if (const char* l = getenv("DUNA_LIB")) return l;
    std::string inst = exeDir() + "/../lib/duna/std";
    return exists(inst) ? inst : exeDir() + "/../lib";
}

// Runtime: DUNA_RT, build/duna_rt.o o PREFIX/lib/duna/duna_rt.o.
static std::string rtPath() {
    if (const char* r = getenv("DUNA_RT")) return r;
    std::string local = exeDir() + "/duna_rt.o";
    return exists(local) ? local : exeDir() + "/../lib/duna/duna_rt.o";
}

// dunac dist --glibc: enlaza con una glibc vieja (y copia una SDL3 hecha para ella), para
// que el programa ande en casi todas las distribuciones aunque se arme en una con musl o
// con una glibc nueva. Lo deja listo make glibc (release/glibc.sh): build/glibc o
// PREFIX/lib/duna/glibc, con sysroot/, duna_rt.o y libSDL3.so.0.
static bool glibc = false;
static std::string glibcDir() {
    std::string local = exeDir() + "/glibc";
    return exists(local + "/duna_rt.o") ? local : exeDir() + "/../lib/duna/glibc";
}

static int usage() {
    if (spanish())
        fprintf(stderr, "%s",
                "uso: dunac <comando> programa.duna [opciones]\n"
                "\n"
                "comandos:\n"
                "  run     compila y ejecuta el programa\n"
                "  jit     lo mismo, pero compila en memoria y lo corre dentro de dunac, sin enlazar\n"
                "  build   genera un ejecutable (-o nombre para elegir el nombre)\n"
                "  dist    arma una carpeta para distribuir el programa: el ejecutable, los archivos\n"
                "          de [dist] files en duna.toml, SDL3 y las licencias (-o carpeta)\n"
                "  check   solo revisa errores\n"
                "  test    corre los bloques test \"...\" de un archivo o carpeta (--filter texto, -j N, --json)\n"
                "  ir      muestra el LLVM IR generado (--opt para verlo optimizado)\n"
                "  plan    muestra en qué orden corren los procesos y cuáles van en paralelo\n"
                "  mlir    emite las fn numéricas en el dialecto MLIR duna (ver mlir/)\n"
                "  fmt     formatea el código (-w para reescribir el archivo)\n"
                "  lsp     servidor LSP por stdin/stdout (dunac lsp, sin archivo): errores y formato\n"
                "  pkg     paquetes: dunac pkg add github.com/ana/json (dunac pkg, para ver más)\n"
                "  qoa     convierte un WAV a QOA: dunac qoa música.wav [-o música.qoa] [--mono]\n"
                "  gltf    revisa modelos 3D y dice qué traen: dunac gltf modelo.glb ...\n"
                "  --version  la versión de dunac y de LLVM\n"
                "\n"
                "opciones:\n"
                "  -o <archivo>   nombre del ejecutable\n"
                "  -O0            sin optimizaciones\n"
                "  --json         (check) los errores y avisos en JSON, para un editor\n"
                "  -g             información de depuración (DWARF) con las líneas del programa\n"
                "  --glibc        (dist) un ejecutable de Linux para casi todas las distribuciones,\n"
                "                 también desde una con musl (se prepara una vez con make glibc)\n"
                "  -march=native  usa todas las instrucciones de este procesador (el ejecutable\n"
                "                 puede no andar en otro)\n"
                "  -l<lib>        enlaza una biblioteca de C (para extern fn)\n"
                "  -- args...     (run) argumentos para el programa: dato Args\n"
                "  --tsan         instrumenta con ThreadSanitizer para buscar carreras de datos\n"
                "  --asan         instrumenta con AddressSanitizer para buscar errores de memoria\n"
                "  --experimental (mlir) emite también lo experimental del dialecto (ver BIBLIA.md);\n"
                "                 esas fn llevan el atributo duna.experimental\n"
                "  --live         (run, experimental) recarga en caliente: al guardar un archivo,\n"
                "                 recompila y sigue con el código nuevo, conservando las arenas\n"
                "                 que escriben los procesos\n"
                "  --lang=<es|en> idioma de los mensajes (por omisión, el del sistema; también DUNA_LANG)\n"
                "  --target=<t>   genera para otro sistema de la misma arquitectura, por ejemplo\n"
                "                 x86_64-w64-windows-gnu (enlaza con DUNA_CC y el runtime de DUNA_RT;\n"
                "                 run lo ejecuta con DUNA_RUNNER, por ejemplo wine)\n"
                "\n"
                "al ejecutar, DUNA_THREADS=n fija la cantidad de hilos (1 = secuencial)\n");
    else
        fprintf(stderr, "%s",
                "usage: dunac <command> program.duna [options]\n"
                "\n"
                "commands:\n"
                "  run     compiles and runs the program\n"
                "  jit     the same, but compiles in memory and runs it inside dunac, without linking\n"
                "  build   builds an executable (-o name to choose its name)\n"
                "  dist    makes a folder to distribute the program: the executable, the files in\n"
                "          [dist] files in duna.toml, SDL3 and the licenses (-o folder)\n"
                "  check   only checks for errors\n"
                "  test    runs the test \"...\" blocks of a file or folder (--filter text, -j N, --json)\n"
                "  ir      shows the generated LLVM IR (--opt to see it optimized)\n"
                "  plan    shows the order in which processes run and which run in parallel\n"
                "  mlir    emits the numeric fns in the duna MLIR dialect (see mlir/)\n"
                "  fmt     formats the code (-w to rewrite the file)\n"
                "  lsp     LSP server over stdin/stdout (dunac lsp, no file): errors and formatting\n"
                "  pkg     packages: dunac pkg add github.com/ana/json (dunac pkg, to see more)\n"
                "  qoa     converts a WAV to QOA: dunac qoa music.wav [-o music.qoa] [--mono]\n"
                "  gltf    checks 3D models and says what they have: dunac gltf model.glb ...\n"
                "  --version  the version of dunac and LLVM\n"
                "\n"
                "options:\n"
                "  -o <file>      name of the executable\n"
                "  -O0            no optimizations\n"
                "  --json         (check) errors and warnings as JSON, for an editor\n"
                "  -g             debug information (DWARF) with the program's lines\n"
                "  --glibc        (dist) a Linux executable for nearly every distribution, also\n"
                "                 from one with musl (prepared once with make glibc)\n"
                "  -march=native  uses every instruction of this processor (the executable\n"
                "                 may not work on another one)\n"
                "  -l<lib>        links a C library (for extern fn)\n"
                "  -- args...     (run) arguments for the program: data Args\n"
                "  --tsan         instruments with ThreadSanitizer to look for data races\n"
                "  --asan         instruments with AddressSanitizer to look for memory errors\n"
                "  --experimental (mlir) also emits the experimental parts of the dialect (see\n"
                "                 BIBLIA.md); those fns carry the duna.experimental attribute\n"
                "  --live         (run, experimental) hot reload: when a file is saved, it\n"
                "                 recompiles and continues with the new code, keeping the arenas\n"
                "                 written by processes\n"
                "  --lang=<es|en> language of the messages (by default, the system's; also DUNA_LANG)\n"
                "  --target=<t>   builds for another system of the same architecture, for example\n"
                "                 x86_64-w64-windows-gnu (links with DUNA_CC and the runtime in DUNA_RT;\n"
                "                 run executes it with DUNA_RUNNER, for example wine)\n"
                "\n"
                "when running, DUNA_THREADS=n sets the number of threads (1 = sequential)\n");
    return 2;
}

// Carpeta del ejecutable de dunac (ahí están duna_rt.o y ../lib).
static std::string exeDir() {
    std::string s = sys::exePath();
    auto slash = sys::lastSlash(s);
    return slash == std::string::npos ? "." : s.substr(0, slash);
}

static int runCmd(const std::vector<std::string>& argv) { return sys::run(argv); }

static std::string tempPath(const char* suffix) { return sys::tempFile(suffix); }

// Sistema para el que se genera: el de esta máquina, o el de --target.
static std::string targetTriple;

[[noreturn]] static void internal(const std::string& what) {
    fprintf(stderr, M("dunac: error interno del compilador: %s\n"), what.c_str());
    fprintf(stderr, M("esto es un bug de dunac; puedes ver el IR con 'dunac ir'\n"));
    exit(3);
}

// Parsea el IR, lo verifica, lo optimiza y (si objPath no es vacío) emite el objeto.
// Con tsan, el código se instrumenta con ThreadSanitizer para detectar carreras de datos;
// con asan, con AddressSanitizer para detectar accesos fuera de la memoria reservada.
static bool native = false;  // -march=native: el procesador de esta máquina, con todas sus extensiones

static std::string backend(const std::string& ir, int optLevel, const std::string& objPath, bool tsan = false, bool asan = false) {
    llvm::InitializeNativeTarget();
    llvm::InitializeNativeTargetAsmPrinter();
    llvm::InitializeNativeTargetAsmParser();

    llvm::LLVMContext ctx;
    llvm::SMDiagnostic err;
    std::unique_ptr<llvm::Module> mod = llvm::parseAssemblyString(ir, err, ctx);
    if (!mod) {
        std::string s;
        llvm::raw_string_ostream os(s);
        err.print("dunac", os);
        internal(M("IR inválido\n") + s);
    }
    {
        std::string s;
        llvm::raw_string_ostream os(s);
        if (llvm::verifyModule(*mod, &os)) internal(M("el IR no pasa la verificación\n") + s);
    }

    llvm::Triple triple(targetTriple.empty() ? llvm::sys::getDefaultTargetTriple() : targetTriple);
    std::string terr;
    const llvm::Target* target = llvm::TargetRegistry::lookupTarget(TRIPLE_ARG(triple), terr);
    if (!target) internal(M("no encontré el target nativo: ") + terr);
    llvm::TargetOptions opts;
    std::string cpu = "generic", features;
    if (native) {
        cpu = llvm::sys::getHostCPUName().str();
        for (auto& f : llvm::sys::getHostCPUFeatures())
            features += std::string(features.empty() ? "" : ",") + (f.second ? "+" : "-") + f.first().str();
    }
    std::unique_ptr<llvm::TargetMachine> TM(target->createTargetMachine(
        TRIPLE_ARG(triple), cpu, features, opts, llvm::Reloc::PIC_, std::nullopt,
        optLevel > 0 ? llvm::CodeGenOptLevel::Default : llvm::CodeGenOptLevel::None));
    mod->setTargetTriple(TRIPLE_ARG(triple));
    mod->setDataLayout(TM->createDataLayout());

    if (tsan || asan)
        for (llvm::Function& F : *mod)
            if (!F.isDeclaration()) F.addFnAttr(tsan ? llvm::Attribute::SanitizeThread : llvm::Attribute::SanitizeAddress);

    if (optLevel > 0 || tsan || asan) {
        llvm::LoopAnalysisManager LAM;
        llvm::FunctionAnalysisManager FAM;
        llvm::CGSCCAnalysisManager CGAM;
        llvm::ModuleAnalysisManager MAM;
        llvm::PassBuilder PB(TM.get());
        PB.registerModuleAnalyses(MAM);
        PB.registerCGSCCAnalyses(CGAM);
        PB.registerFunctionAnalyses(FAM);
        PB.registerLoopAnalyses(LAM);
        PB.crossRegisterProxies(LAM, FAM, CGAM, MAM);
        llvm::ModulePassManager MPM;
        if (optLevel > 0) MPM = PB.buildPerModuleDefaultPipeline(llvm::OptimizationLevel::O2);
        if (asan) MPM.addPass(llvm::AddressSanitizerPass(llvm::AddressSanitizerOptions{}));
        if (tsan) {
            MPM.addPass(llvm::ModuleThreadSanitizerPass());
            MPM.addPass(llvm::createModuleToFunctionPassAdaptor(llvm::ThreadSanitizerPass()));
        }
        MPM.run(*mod, MAM);
    }

    if (!objPath.empty()) {
        std::error_code ec;
        llvm::raw_fd_ostream out(objPath, ec, llvm::sys::fs::OF_None);
        if (ec) internal(M("no pude escribir ") + objPath + ": " + ec.message());
        llvm::legacy::PassManager pm;
        if (TM->addPassesToEmitFile(pm, out, nullptr, llvm::CodeGenFileType::ObjectFile))
            internal(M("el target no puede emitir objetos"));
        pm.run(*mod);
        out.flush();
    }
    std::string s;
    llvm::raw_string_ostream os(s);
    mod->print(os, nullptr);
    return s;
}

static std::string trigText(const Trigger& t) {
    switch (t.k) {
        case TrigK::Changed: return "changed(" + (t.qual.empty() ? "" : t.qual + ".") + t.name + ")";
        case TrigK::Each: return "each(" + (t.qual.empty() ? "" : t.qual + ".") + t.name + ")";
        case TrigK::When: return "when(...)";
        case TrigK::Tick: return "tick(" + std::to_string(t.ms) + "ms)";
        case TrigK::After: return "after(" + std::to_string(t.ms) + "ms)";
        case TrigK::Start: return "start";
        case TrigK::Next: return "next";
    }
    return "";
}

static void plan(Program& P) {
    printf("%s", M("Plan de ejecución: en cada oleada los niveles corren en orden; los procesos\nde un mismo nivel no comparten datos escritos y corren en paralelo.\n"));
    int lvl = -1;
    for (Process* pr : P.order) {
        if (pr->level != lvl) {
            lvl = pr->level;
            printf(M("\nnivel %d\n"), lvl);
        }
        std::string on, rw;
        for (auto& t : pr->triggers) on += (on.empty() ? "" : ", ") + trigText(t);
        auto names = [&](const char* kind, const std::vector<NameRef>& L) {
            if (L.empty()) return;
            rw += std::string(rw.empty() ? "" : "  ") + kind;
            for (size_t i = 0; i < L.size(); i++) rw += (i ? ", " : " ") + L[i].name;
        };
        names("read", pr->reads);
        names("write", pr->writes);
        names("update", pr->updates);
        printf("  %-16s on %-22s %s\n", pr->name.c_str(), on.c_str(), rw.c_str());
        if (!pr->exclusive.empty()) printf(M("  %-16s ↳ corre solo: %s\n"), "", pr->exclusive.c_str());
        if (pr->background)
            printf(M("  %-16s ↳ de fondo: calcula en otro hilo y publica en su propia oleada\n"), "");
        // Un load publica todos los datos de la arena: los procesos que despierta y que
        // en el plan van antes de este ya pasaron, así que corren en una segunda pasada
        // de la misma oleada.
        for (Arena* a : pr->loads) {
            std::string late;
            int nlate = 0;
            for (Process* q : P.order) {
                if (q == pr) continue;
                bool wakes = false;
                for (auto& s : a->slots) wakes = wakes || q->trigSlots.count(s.get()) || q->eachSlot == s.get();
                bool before = q->level < pr->level || (q->level == pr->level && (q->exclusive.empty() || q->order < pr->order));
                if (wakes && before) late += (nlate++ ? ", " : "") + q->name;
            }
            if (nlate == 1)
                printf(M("  %-16s ↳ load %s despierta a %s, que va antes en el plan: corre en una segunda pasada de la oleada\n"),
                       "", a->name.c_str(), late.c_str());
            else if (nlate > 1)
                printf(M("  %-16s ↳ load %s despierta a %s, que van antes en el plan: corren en una segunda pasada de la oleada\n"),
                       "", a->name.c_str(), late.c_str());
        }
    }
    if (P.order.empty()) printf(M("\n(no hay procesos)\n"));
}

// Lexer, parser (con los módulos de use) y análisis. Los errores quedan en diag.
// Las bibliotecas de C que piden los paquetes usados (libs en su duna.toml).
static std::vector<std::string> libsDePaquetes;

static Program frontend(const std::string& file, const std::string& src, bool testMode = false) {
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
static void soloRevisar(const std::string& path, const std::string& src) {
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

static bool targetWindows() {
    llvm::Triple tt(targetTriple.empty() ? llvm::sys::getDefaultTargetTriple() : targetTriple);
    return tt.isOSWindows();
}

// Enlaza el objeto del programa con el runtime. Borra el objeto.
// -lfoo cuando solo está instalada la biblioteca compartida con versión (libfoo.so.0,
// sin el libfoo.so de los paquetes de desarrollo): se enlaza con -l:libfoo.so.0.
// Busca en las carpetas habituales y en LIBRARY_PATH; si no la encuentra, deja -lfoo.
static std::string libParaEnlazar(const std::string& l, const llvm::Triple& tt) {
    if (!tt.isOSLinux() && !tt.isOSFreeBSD()) return l;
    std::string nombre = l.substr(2);
    std::vector<std::string> dirs;
    if (const char* lp = getenv("LIBRARY_PATH")) {
        std::stringstream ss(lp);
        for (std::string d; std::getline(ss, d, ':');)
            if (!d.empty()) dirs.push_back(d);
    }
    std::string multi = tt.getArchName().str() + "-linux-gnu";
    for (const char* d : {"/usr/local/lib", "/usr/lib64", "/usr/lib", "/lib64", "/lib"}) {
        dirs.push_back(d);
        dirs.push_back(std::string(d) + "/" + multi);
    }
    std::error_code ec;
    for (auto& d : dirs)
        if (std::filesystem::exists(d + "/lib" + nombre + ".so", ec) || std::filesystem::exists(d + "/lib" + nombre + ".a", ec))
            return l;  // la de desarrollo está: -lfoo
    for (auto& d : dirs)
        for (int v = 0; v < 100; v++)
            if (std::filesystem::exists(d + "/lib" + nombre + ".so." + std::to_string(v), ec))
                return "-l:lib" + nombre + ".so." + std::to_string(v);
    return l;
}

static int linkExe(const std::string& obj, const std::string& out, const std::vector<std::string>& libs, bool tsan, bool asan = false) {
    std::string rt = rtPath();
    llvm::Triple tt(targetTriple.empty() ? llvm::sys::getDefaultTargetTriple() : targetTriple);
    bool windows = tt.isOSWindows();
#ifdef _WIN32
    const char* defaultCC = "gcc";  // MSYS2 no siempre trae 'cc'
#else
    const char* defaultCC = "cc";
#endif
    std::string cc = getenv("DUNA_CC") ? getenv("DUNA_CC") : defaultCC;
    if (glibc) {
        // Con los archivos de arranque y las bibliotecas de esa glibc, y ninguna del
        // sistema; del compilador, solo libgcc (que no depende de la biblioteca de C).
        std::string d = glibcDir(), s = d + "/sysroot", l = s + "/usr/lib/x86_64-linux-gnu";
        int rc = runCmd({cc, "-nostdlib", "-pie", l + "/Scrt1.o", l + "/crti.o", obj, d + "/duna_rt.o", "-o", out,
                         "-L" + l, "-L" + s + "/lib/x86_64-linux-gnu", "-Wl,--sysroot=" + s, "-Wl,--as-needed",
                         "-Wl,-dynamic-linker,/lib64/ld-linux-x86-64.so.2", "-lm", "-lpthread", "-ldl", "-lc", "-lgcc",
                         l + "/crtn.o"});
        remove(obj.c_str());
        if (rc != 0) fprintf(stderr, M("dunac: falló el enlazado (¿existe %s?)\n"), (d + "/duna_rt.o").c_str());
        return rc ? 1 : 0;
    }
    std::vector<std::string> link{cc, obj, rt, "-o", out};
    for (auto& l : libs) link.push_back(libParaEnlazar(l, tt));
    for (auto& l : libsDePaquetes) link.push_back(libParaEnlazar(l, tt));
    link.push_back("-lm");
    link.push_back("-pthread");
    // La ventana carga SDL3 con dlopen (en glibc anterior a 2.34 está en libdl).
    if (tt.isOSLinux()) link.push_back("-ldl");
    if (windows) {
        // Un .exe que no necesita DLLs de MinGW, con pila de 8 MiB (como en Linux;
        // la de Windows es de 1 MiB) y con Winsock y los temporizadores de 1 ms.
        for (const char* f : {"-static", "-Wl,--stack,8388608", "-lws2_32", "-lwinmm"}) link.push_back(f);
    }
    if (tsan) link.push_back("-fsanitize=thread");
    if (asan) link.push_back("-fsanitize=address,undefined");
    int rc = runCmd(link);
    remove(obj.c_str());
    if (rc != 0) {
        fprintf(stderr, M("dunac: falló el enlazado (¿existe %s?)\n"), rt.c_str());
        return 1;
    }
    return 0;
}

// ---------------------------------------------------------------- dunac test

struct ResultadoTest {
    std::string archivo, nombre, salida;
    bool ok = false;
    long ms = 0;
};

static std::string jsonTexto(const std::string& t) {
    std::string r = "\"";
    for (unsigned char c : t) {
        if (c == '"') r += "\\\"";
        else if (c == '\\') r += "\\\\";
        else if (c == '\n') r += "\\n";
        else if (c == '\r') r += "\\r";
        else if (c == '\t') r += "\\t";
        else if (c < 0x20) {
            char b[8];
            snprintf(b, sizeof b, "\\u%04x", c);
            r += b;
        } else r += (char)c;
    }
    return r + "\"";
}

// ¿Tiene el archivo algún bloque test? (una línea que empieza con test "...)
static bool tieneTests(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    std::string l;
    while (std::getline(in, l))
        if (l.compare(0, 6, "test \"") == 0) return true;
    return false;
}

// Los archivos a probar: el archivo dado, o en una carpeta (con sus subcarpetas)
// los *_test.duna y los .duna que tienen bloques test.
static std::vector<std::string> archivosDeTest(const std::string& ruta) {
    std::vector<std::string> r;
    std::error_code ec;
    if (!std::filesystem::is_directory(ruta, ec)) {
        r.push_back(ruta);
        return r;
    }
    for (auto it = std::filesystem::recursive_directory_iterator(ruta, ec); !ec && it != std::filesystem::recursive_directory_iterator();
         it.increment(ec)) {
        std::string f = it->path().generic_string();
        std::string nombre = it->path().filename().generic_string();
        if (nombre == "vendor" || nombre == "build" || (nombre.size() > 1 && nombre[0] == '.')) {
            if (it->is_directory(ec)) it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file(ec) || f.size() < 5 || f.compare(f.size() - 5, 5, ".duna") != 0) continue;
        bool sufijo = f.size() >= 10 && f.compare(f.size() - 10, 10, "_test.duna") == 0;
        if (sufijo || tieneTests(f)) r.push_back(f);
    }
    std::sort(r.begin(), r.end());
    return r;
}

static int testCommand(const std::vector<std::string>& args) {
    std::vector<std::string> rutas, libs;
    std::string filtro;
    bool json = false;
    int hilos = (int)std::thread::hardware_concurrency();
    for (size_t i = 0; i < args.size(); i++) {
        const std::string& a = args[i];
        if ((a == "--filtro" || a == "--filter") && i + 1 < args.size()) filtro = args[++i];
        else if (a == "--json") json = true;
        else if (a == "-j" && i + 1 < args.size()) hilos = atoi(args[++i].c_str());
        else if (a.compare(0, 2, "-j") == 0 && a.size() > 2) hilos = atoi(a.c_str() + 2);
        else if (a.compare(0, 7, "--lang=") == 0) setLanguage(a.substr(7));
        else if (a.size() > 2 && a.compare(0, 2, "-l") == 0) libs.push_back(a);
        else if (!a.empty() && a[0] == '-') return usage();
        else rutas.push_back(a);
    }
    if (hilos < 1) hilos = 1;
    if (rutas.empty()) rutas.push_back(".");
    std::vector<std::string> archivos;
    for (auto& r : rutas)
        for (auto& f : archivosDeTest(r)) archivos.push_back(f);
    if (archivos.empty()) {
        fprintf(stderr, "%s", M("dunac test: no encontré archivos con tests (bloques test \"...\" o archivos *_test.duna)\n"));
        return 1;
    }
    std::vector<ResultadoTest> todos;
    int malos = 0, sinCompilar = 0;
    for (auto& file : archivos) {
        std::ifstream in(file, std::ios::binary);
        if (!in) {
            fprintf(stderr, M("dunac: no pude abrir '%s'\n"), file.c_str());
            sinCompilar++;
            continue;
        }
        std::stringstream ss;
        ss << in.rdbuf();
        diag = Diagnostics{};
        diag.load(file, ss.str());
        libsDePaquetes.clear();
        Program P = frontend(file, ss.str(), true);
        if (diag.errors > 0) {
            fprintf(stderr, "%s: %d %s\n", file.c_str(), diag.errors, diag.errors == 1 ? "error" : M("errores"));
            sinCompilar++;
            continue;
        }
        std::vector<size_t> elegidos;
        for (size_t i = 0; i < P.tests.size(); i++)
            if (filtro.empty() || P.tests[i].name.find(filtro) != std::string::npos) elegidos.push_back(i);
        if (elegidos.empty()) continue;
        std::string obj = tempPath(".o");
        backend(codegen(P, file, false), 2, obj);
        std::string exe = tempPath(targetWindows() ? ".exe" : "");
        if (linkExe(obj, exe, libs, false) != 0) {
            sinCompilar++;
            continue;
        }
        // Cada test en su propio proceso: un fallo (un índice fuera de rango, un
        // assert) termina solo ese test. Varios a la vez, hasta 'hilos'.
        std::vector<ResultadoTest> res(elegidos.size());
        std::atomic<size_t> siguiente{0};
        auto trabajar = [&] {
            for (size_t k; (k = siguiente++) < elegidos.size();) {
                std::vector<std::string> cmd;
                if (const char* r = getenv("DUNA_RUNNER"); r && *r) cmd.push_back(r);
                cmd.push_back(exe);
                cmd.push_back("--duna-test=" + std::to_string(elegidos[k]));
                auto t0 = std::chrono::steady_clock::now();
                ResultadoTest& R = res[k];
                int rc = sys::runCapture(cmd, R.salida);
                R.ms = (long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
                R.ok = rc == 0;
                R.archivo = file;
                R.nombre = P.tests[elegidos[k]].name;
            }
        };
        std::vector<std::thread> ts;
        for (int h = 0; h < hilos && h < (int)elegidos.size(); h++) ts.emplace_back(trabajar);
        for (auto& t : ts) t.join();
        remove(exe.c_str());
        if (!json && archivos.size() > 1) printf("%s\n", file.c_str());
        for (auto& R : res) {
            if (!R.ok) malos++;
            if (!json) {
                printf("%s %s (%ld ms)\n", R.ok ? "ok   " : M("FALLA"), R.nombre.c_str(), R.ms);
                if (!R.ok) {  // lo que escribió, con sangría y sin líneas vacías
                    std::istringstream ls(R.salida);
                    for (std::string l; std::getline(ls, l);)
                        if (!l.empty() && l != "\r") printf("      %s\n", l.c_str());
                }
            }
            todos.push_back(R);
        }
    }
    if (json) {
        printf("[");
        for (size_t i = 0; i < todos.size(); i++) {
            auto& R = todos[i];
            printf("%s{\"file\": %s, \"name\": %s, \"ok\": %s, \"ms\": %ld, \"output\": %s}", i ? ",\n " : "",
                   jsonTexto(R.archivo).c_str(), jsonTexto(R.nombre).c_str(), R.ok ? "true" : "false", R.ms,
                   jsonTexto(R.salida).c_str());
        }
        printf("]\n");
    } else {
        printf(M("%d bien, %d mal"), (int)todos.size() - malos, malos);
        if (sinCompilar) printf(M(", %d archivo(s) sin compilar"), sinCompilar);
        printf("\n");
    }
    return malos || sinCompilar ? 1 : 0;
}

static int realMain(int argc, char** argv) {
    if (argc == 2 && std::string(argv[1]) == "lsp")
        return lspMain(soloRevisar);
    if (argc == 2 && (std::string(argv[1]) == "--version" || std::string(argv[1]) == "version")) {
        printf("dunac %s (LLVM %s)\n", DUNA_VERSION, LLVM_VERSION_STRING);
        return 0;
    }
    if (argc >= 2 && std::string(argv[1]) == "test")
        return testCommand(std::vector<std::string>(argv + 2, argv + argc));
    if (argc >= 2 && std::string(argv[1]) == "pkg")
        return pkg::command(std::vector<std::string>(argv + 2, argv + argc));
    // Herramientas escritas en Duna (lib/tools/), que corren con jit:
    //   dunac qoa música.wav [-o música.qoa] [--mono]     convierte un WAV a QOA
    //   dunac gltf modelo.glb ...                        revisa modelos 3D
    if (argc >= 2 && (std::string(argv[1]) == "qoa" || std::string(argv[1]) == "gltf")) {
        static std::string tool = libDir() + "/tools/" + argv[1] + ".duna";
        if (!exists(tool)) {
            fprintf(stderr, M("dunac: falta %s\n"), tool.c_str());
            return 1;
        }
        static std::vector<std::string> args;
        args = {argv[0], "jit", tool, "--"};
        for (int i = 2; i < argc; i++) args.push_back(argv[i]);
        static std::vector<char*> ptrs;
        for (auto& a : args) ptrs.push_back(a.data());
        ptrs.push_back(nullptr);
        return realMain((int)args.size(), ptrs.data());
    }
    if (argc < 3) return usage();
    std::string cmd = argv[1], file, out;
    std::vector<std::string> libs, progArgs;
    int opt = 2;
    bool showOpt = false, tsan = false, asan = false, write = false, debug = false, vivoMode = false, json = false, experimental = false;
    for (int i = 2; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--") {  // lo que sigue son los argumentos del programa (run)
            progArgs.assign(argv + i + 1, argv + argc);
            break;
        }
        if (a == "-o" && i + 1 < argc) out = argv[++i];
        else if (a == "-O0") opt = 0;
        else if (a == "--opt") showOpt = true;
        else if (a == "-w") write = true;
        else if (a == "-g") debug = true;
        else if (a == "-march=native") native = true;
        else if (a == "--glibc" && cmd == "dist") glibc = true;
        else if (a == "--tsan") tsan = true;
        else if (a == "--asan") asan = true;
        else if (a == "--live") vivoMode = true;
        else if (a == "--json" && cmd == "check") json = true;
        else if (a == "--experimental" && cmd == "mlir") experimental = true;
        else if (a.compare(0, 7, "--lang=") == 0) setLanguage(a.substr(7));
        else if (a.compare(0, 9, "--target=") == 0) targetTriple = a.substr(9);
        else if (a.size() > 2 && a.compare(0, 2, "-l") == 0) libs.push_back(a);
        else if (!a.empty() && a[0] == '-') return usage();
        else file = a;
    }
    if (file.empty() || (cmd != "run" && cmd != "jit" && cmd != "build" && cmd != "dist" && cmd != "check" && cmd != "ir" && cmd != "plan" && cmd != "mlir" && cmd != "fmt")) return usage();

    std::ifstream in(file, std::ios::binary);
    if (!in) {
        fprintf(stderr, M("dunac: no pude abrir '%s'\n"), file.c_str());
        return 1;
    }
    std::stringstream ss;
    ss << in.rdbuf();
    std::string src = ss.str();
    diag.load(file, src);
    if (cmd == "fmt") {  // solo el lexer: no hace falta que el programa compile
        try {
            lex(src);
        } catch (CompileError&) {
            return 1;
        }
        std::string f = formatSource(src);
        if (!write) {
            std::cout << f;
            return 0;
        }
        if (f != src) {
            std::ofstream o(file, std::ios::binary);
            o << f;
        }
        return 0;
    }

    if (json) {  // check --json: los mensajes como datos, para un editor
        printf("%s\n", dunacRevisar(file).c_str());
        return 0;
    }
    Program P = frontend(file, src);
    if (diag.errors > 0) {
        fprintf(stderr, "%d %s", diag.errors, diag.errors == 1 ? "error" : M("errores"));
        if (diag.warnings) fprintf(stderr, ", %d %s", diag.warnings, diag.warnings == 1 ? M("aviso") : M("avisos"));
        fprintf(stderr, "\n");
        return 1;
    }
    if (cmd == "mlir") {
        std::cout << emitMlir(P, experimental);
        return 0;
    }
    if (cmd == "plan") {
        plan(P);
        return 0;
    }
    // program_path(): con run y jit, los archivos del programa están junto al .duna (un
    // ejecutable armado con build los busca junto a sí mismo).
    if (cmd == "run" || cmd == "jit") {
        std::string abs = sys::fullPath(file);
        size_t sl = sys::lastSlash(abs);
        std::string dir = sl == std::string::npos ? "." : abs.substr(0, sl);
#ifdef _WIN32
        _putenv_s("DUNA_PROGRAM_DIR", dir.c_str());
#else
        setenv("DUNA_PROGRAM_DIR", dir.c_str(), 1);
#endif
    }
    if (vivoMode) {
        if (cmd != "run") return usage();
        std::vector<std::string> opciones = libs;
        if (opt == 0) opciones.push_back("-O0");
        if (debug) opciones.push_back("-g");
        if (native) opciones.push_back("-march=native");
        return vivo(sys::exePath(), file, diag.files, opciones, progArgs);
    }
    if (cmd == "check") {
        fprintf(stderr, M("sin errores%s\n"), diag.warnings ? (", " + std::to_string(diag.warnings) + M(" aviso(s)")).c_str() : "");
        return 0;
    }

    std::string ir = codegen(P, file, debug);
    if (cmd == "ir") {
        std::cout << (showOpt ? backend(ir, opt, "") : ir);
        return 0;
    }

    if (cmd == "jit") {
        if (tsan || asan || !targetTriple.empty()) return usage();
        for (auto& l : libsDePaquetes) libs.push_back(l);
        return runJit(backend(ir, opt, ""), file, progArgs, opt, libs);
    }

    if (glibc) {
        if (!targetTriple.empty()) return usage();
        for (const char* f : {"/duna_rt.o", "/libSDL3.so.0", "/sysroot/usr/lib/x86_64-linux-gnu/Scrt1.o"})
            if (std::string r = glibcDir() + f; !exists(r)) {
                fprintf(stderr, M("dunac dist --glibc: falta %s\n  prepáralo una vez, en la carpeta de Duna, con: make glibc\n"), r.c_str());
                return 1;
            }
        for (auto* ls : {&libs, &libsDePaquetes})
            for (auto& l : *ls) {
                fprintf(stderr, M("dunac dist --glibc: el programa usa la biblioteca de C '%s', y acá solo están las de glibc\n"), l.c_str() + 2);
                return 1;
            }
        targetTriple = "x86_64-unknown-linux-gnu";
    }
    bool windows = targetWindows();
    dist::Plan plan;
    if (cmd == "dist") {
        if (tsan || asan || native) return usage();  // el ejecutable es para otras máquinas
        if (!dist::prepare(file, out, windows, plan)) return 1;
        out = plan.out + "/" + plan.name + (windows ? ".exe" : "");
    }

    std::string obj = tempPath(".o");
    if (tsan && asan) return usage();
    backend(ir, opt, obj, tsan, asan);

    bool run = cmd == "run";
    const char* exe = windows ? ".exe" : "";
    if (out.empty()) {
        if (run) out = tempPath(exe);
        else {
            size_t sl = sys::lastSlash(file);
            std::string base = sl == std::string::npos ? file : file.substr(sl + 1);
            auto dot = base.rfind(".duna");
            out = dot == std::string::npos ? base + (windows ? ".exe" : ".out") : base.substr(0, dot) + exe;
        }
    }
    if (linkExe(obj, out, libs, tsan, asan) != 0) return 1;
    if (cmd == "dist") {
        // SDL3 va si el programa abre una ventana, suena o lee mandos.
        bool sdl = false;
        for (const char* f : {"@duna_ventana(", "@duna_play_sound(", "@duna_load_sound(", "@duna_vibrar("})
            for (size_t i = ir.find(f); i != std::string::npos && !sdl; i = ir.find(f, i + 1)) {
                size_t ini = ir.rfind('\n', i);
                sdl = ir.compare(ini == std::string::npos ? 0 : ini + 1, 7, "declare") != 0;
            }
        // Pads, Sounds, Mixer y Playing (los datos del sistema 16 a 19), leídos o escritos.
        for (const char* g : {"@duna_sys_used = constant i64 ", "@duna_sys_escrito = constant i64 "})
            if (size_t i = ir.find(g); i != std::string::npos) sdl = sdl || (atoll(ir.c_str() + i + strlen(g)) & (0xFll << 16));
        std::vector<std::string> cLibs;
        for (auto& l : libs) cLibs.push_back(l.substr(2));
        for (auto& l : libsDePaquetes) cLibs.push_back(l.substr(2));
        if (!dist::finish(plan, windows, sdl, cLibs, exeDir(), glibc ? glibcDir() + "/libSDL3.so.0" : "")) return 1;
        printf(M("%s: listo para distribuir (copia la carpeta entera)\n"), plan.out.c_str());
        return 0;
    }
    if (!run) return 0;
    std::vector<std::string> cmdline;
    if (const char* r = getenv("DUNA_RUNNER"); r && *r) cmdline.push_back(r);  // por ejemplo, wine
    cmdline.push_back(out);
    cmdline.insert(cmdline.end(), progArgs.begin(), progArgs.end());
    int rc = runCmd(cmdline);
    remove(out.c_str());
    return rc;
}

// El verificador, el generador y LLVM recorren el árbol recursivamente. El
// parser limita la profundidad de las expresiones, pero lo que gasta cada nivel
// no depende de nosotros: compilamos en un hilo con pila propia y amplia para no
// depender de `ulimit -s`. Es memoria virtual: solo se usa la que se toca.
int main(int argc, char** argv) {
    static std::vector<std::string> args = sys::setup(argc, argv);
    static std::vector<char*> ptrs;
    for (auto& x : args) {
        if (x.compare(0, 7, "--lang=") == 0) setLanguage(x.substr(7));  // antes de cualquier mensaje
        ptrs.push_back(x.data());
    }
    ptrs.push_back(nullptr);
    struct Args { int argc; char** argv; } a{(int)args.size(), ptrs.data()};
    return sys::withBigStack(size_t(512) << 20, [](void* p) {
        auto* a = static_cast<Args*>(p);
        return realMain(a->argc, a->argv);
    }, &a);
}
