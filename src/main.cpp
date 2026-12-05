// dunac: compilador de Duna.
//
//   dunac run   programa.duna          compila y ejecuta
//   dunac build programa.duna [-o x]   genera un ejecutable
//   dunac check programa.duna          solo revisa errores
//   dunac ir    programa.duna [--opt]  muestra el LLVM IR (sin o con optimizar)
//   dunac plan  programa.duna          muestra el orden y el paralelismo de los procesos
//
// El frontend genera LLVM IR textual; aquí LLVM (como biblioteca) lo verifica,
// lo optimiza con el pipeline -O2 y emite un objeto nativo, que se enlaza con
// el runtime (duna_rt.o) usando el compilador de C del sistema.
#include <llvm/AsmParser/Parser.h>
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
#include <llvm/Transforms/Instrumentation/ThreadSanitizer.h>
#include <pthread.h>
#include <sys/wait.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#elif defined(__FreeBSD__) || defined(__DragonFly__)
#include <sys/sysctl.h>
#include <sys/types.h>
#endif
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <set>
#include <iostream>
#include <sstream>

#include "codegen.h"
#include "mlir.h"
#include "fmt.h"
#include "lsp.h"
#include "lexer.h"
#include "parser.h"
#include "sema.h"

static std::string exeDir();

// Los archivos de Duna: junto al compilador en el proyecto (build/dunac,
// build/duna_rt.o, lib/) o instalados (PREFIX/bin/dunac, PREFIX/lib/duna/).
static bool exists(const std::string& p) { return access(p.c_str(), R_OK) == 0; }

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

static int usage() {
    fprintf(stderr,
            "uso: dunac <comando> programa.duna [opciones]\n\n"
            "comandos:\n"
            "  run     compila y ejecuta el programa\n"
            "  build   genera un ejecutable (-o nombre para elegir el nombre)\n"
            "  check   solo revisa errores\n"
            "  ir      muestra el LLVM IR generado (--opt para verlo optimizado)\n"
            "  plan    muestra en qué orden corren los procesos y cuáles van en paralelo\n"
            "  mlir    emite las fn numéricas en el dialecto MLIR duna (ver mlir/)\n"
            "  fmt     formatea el código (-w para reescribir el archivo)\n"
            "  lsp     servidor LSP por stdin/stdout (dunac lsp, sin archivo): errores y formato\n\n"
            "opciones:\n"
            "  -o <archivo>   nombre del ejecutable\n"
            "  -O0            sin optimizaciones\n"
            "  -g             información de depuración (DWARF) con las líneas del programa\n"
            "  -march=native  usa todas las instrucciones de este procesador (el ejecutable\n"
            "                 puede no andar en otro)\n"
            "  -l<lib>        enlaza una biblioteca de C (para extern fn)\n"
            "  -- args...     (run) argumentos para el programa: dato Argumentos\n"
            "  --tsan         instrumenta con ThreadSanitizer para buscar carreras de datos\n\n"
            "al ejecutar, DUNA_HILOS=n fija la cantidad de hilos (1 = secuencial)\n");
    return 2;
}

static const char* argv0 = "dunac";

// Carpeta del ejecutable de dunac (ahí están duna_rt.o y ../lib).
static std::string exeDir() {
    char buf[4096];
    std::string s;
#if defined(__APPLE__)
    uint32_t size = sizeof buf;
    if (_NSGetExecutablePath(buf, &size) == 0) s = buf;
#elif defined(__FreeBSD__) || defined(__DragonFly__)
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PATHNAME, -1};
    size_t size = sizeof buf;
    if (sysctl(mib, 4, buf, &size, nullptr, 0) == 0) s = buf;
#else
    // Linux (/proc/self/exe), NetBSD (/proc/curproc/exe) y otros con procfs.
    for (const char* link : {"/proc/self/exe", "/proc/curproc/exe", "/proc/curproc/file"}) {
        ssize_t n = readlink(link, buf, sizeof buf - 1);
        if (n > 0) {
            buf[n] = 0;
            s = buf;
            break;
        }
    }
#endif
    if (s.empty()) {  // sin forma del sistema: la ruta con que se lo llamó
        if (char* r = realpath(argv0, nullptr)) {
            s = r;
            free(r);
        }
    }
    if (char* r = s.empty() ? nullptr : realpath(s.c_str(), nullptr)) {
        s = r;
        free(r);
    }
    auto slash = s.rfind('/');
    return slash == std::string::npos ? "." : s.substr(0, slash);
}

static int runCmd(const std::vector<std::string>& argv) {
    pid_t pid = fork();
    if (pid == 0) {
        std::vector<char*> a;
        for (auto& s : argv) a.push_back(const_cast<char*>(s.c_str()));
        a.push_back(nullptr);
        execvp(a[0], a.data());
        fprintf(stderr, "dunac: no pude ejecutar '%s'\n", a[0]);
        _exit(127);
    }
    int st = 0;
    waitpid(pid, &st, 0);
    if (WIFEXITED(st)) return WEXITSTATUS(st);
    if (WIFSIGNALED(st)) return 128 + WTERMSIG(st);
    return 1;
}

static std::string tempPath(const char* suffix) {
    const char* dir = getenv("TMPDIR");
    std::string tmpl = std::string(dir ? dir : "/tmp") + "/duna-XXXXXX" + suffix;
    std::vector<char> b(tmpl.begin(), tmpl.end());
    b.push_back(0);
    int fd = mkstemps(b.data(), (int)strlen(suffix));
    if (fd < 0) {
        perror("dunac: mkstemps");
        exit(1);
    }
    close(fd);
    return b.data();
}

[[noreturn]] static void internal(const std::string& what) {
    fprintf(stderr, "dunac: error interno del compilador: %s\n", what.c_str());
    fprintf(stderr, "esto es un bug de dunac; puedes ver el IR con 'dunac ir'\n");
    exit(3);
}

// Parsea el IR, lo verifica, lo optimiza y (si objPath no es vacío) emite el objeto.
// Con tsan, el código se instrumenta con ThreadSanitizer para detectar carreras de datos.
static bool native = false;  // -march=native: el procesador de esta máquina, con todas sus extensiones

static std::string backend(const std::string& ir, int optLevel, const std::string& objPath, bool tsan = false) {
    llvm::InitializeNativeTarget();
    llvm::InitializeNativeTargetAsmPrinter();
    llvm::InitializeNativeTargetAsmParser();

    llvm::LLVMContext ctx;
    llvm::SMDiagnostic err;
    std::unique_ptr<llvm::Module> M = llvm::parseAssemblyString(ir, err, ctx);
    if (!M) {
        std::string s;
        llvm::raw_string_ostream os(s);
        err.print("dunac", os);
        internal("IR inválido\n" + s);
    }
    {
        std::string s;
        llvm::raw_string_ostream os(s);
        if (llvm::verifyModule(*M, &os)) internal("el IR no pasa la verificación\n" + s);
    }

    llvm::Triple triple(llvm::sys::getDefaultTargetTriple());
    std::string terr;
    const llvm::Target* target = llvm::TargetRegistry::lookupTarget(triple.str(), terr);
    if (!target) internal("no encontré el target nativo: " + terr);
    llvm::TargetOptions opts;
    std::string cpu = "generic", features;
    if (native) {
        cpu = llvm::sys::getHostCPUName().str();
        for (auto& f : llvm::sys::getHostCPUFeatures())
            features += std::string(features.empty() ? "" : ",") + (f.second ? "+" : "-") + f.first().str();
    }
    std::unique_ptr<llvm::TargetMachine> TM(target->createTargetMachine(
        triple, cpu, features, opts, llvm::Reloc::PIC_, std::nullopt,
        optLevel > 0 ? llvm::CodeGenOptLevel::Default : llvm::CodeGenOptLevel::None));
    M->setTargetTriple(triple);
    M->setDataLayout(TM->createDataLayout());

    if (tsan)
        for (llvm::Function& F : *M)
            if (!F.isDeclaration()) F.addFnAttr(llvm::Attribute::SanitizeThread);

    if (optLevel > 0 || tsan) {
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
        if (tsan) {
            MPM.addPass(llvm::ModuleThreadSanitizerPass());
            MPM.addPass(llvm::createModuleToFunctionPassAdaptor(llvm::ThreadSanitizerPass()));
        }
        MPM.run(*M, MAM);
    }

    if (!objPath.empty()) {
        std::error_code ec;
        llvm::raw_fd_ostream out(objPath, ec, llvm::sys::fs::OF_None);
        if (ec) internal("no pude escribir " + objPath + ": " + ec.message());
        llvm::legacy::PassManager pm;
        if (TM->addPassesToEmitFile(pm, out, nullptr, llvm::CodeGenFileType::ObjectFile))
            internal("el target no puede emitir objetos");
        pm.run(*M);
        out.flush();
    }
    std::string s;
    llvm::raw_string_ostream os(s);
    M->print(os, nullptr);
    return s;
}

static std::string trigText(const Trigger& t) {
    switch (t.k) {
        case TrigK::Changed: return "changed(" + (t.qual.empty() ? "" : t.qual + ".") + t.name + ")";
        case TrigK::Each: return "each(" + (t.qual.empty() ? "" : t.qual + ".") + t.name + ")";
        case TrigK::When: return "when(...)";
        case TrigK::Tick: return "tick(" + std::to_string(t.ms) + "ms)";
    }
    return "";
}

static void plan(Program& P) {
    printf("Plan de ejecución: en cada oleada los niveles corren en orden; los procesos\n"
           "de un mismo nivel no comparten datos escritos y corren en paralelo.\n");
    int lvl = -1;
    for (Process* pr : P.order) {
        if (pr->level != lvl) {
            lvl = pr->level;
            printf("\nnivel %d\n", lvl);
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
        if (!pr->exclusive.empty()) printf("  %-16s ↳ corre solo: %s\n", "", pr->exclusive.c_str());
    }
    if (P.order.empty()) printf("\n(no hay procesos)\n");
}

// Lexer, parser (con los módulos de use) y análisis. Los errores quedan en diag.
static Program frontend(const std::string& file, const std::string& src) {
    Program P;
    try {
        P = parse(lex(src));
        // Módulos: cada archivo se lee una vez, y sus declaraciones se suman al programa.
        std::set<std::string> loaded;
        if (char* r = realpath(file.c_str(), nullptr)) {
            loaded.insert(r);
            free(r);
        }
        for (size_t k = 0; k < P.uses.size(); k++) {
            Use u = P.uses[k];
            std::string from = diag.files[u.loc.file];
            std::string dir = from.find('/') == std::string::npos ? "." : from.substr(0, from.rfind('/'));
            std::string path = u.isStd ? libDir() + "/" + u.path + ".duna" : (u.path[0] == '/' ? u.path : dir + "/" + u.path);
            char* r = realpath(path.c_str(), nullptr);
            std::ifstream mi(path);
            if (!r || !mi) {
                free(r);
                diag.error(u.loc, u.isStd ? "no existe el módulo '" + u.path + "' en la biblioteca estándar (" + libDir() + ")"
                                          : "no pude abrir '" + path + "'");
                continue;
            }
            bool seen = !loaded.insert(r).second;
            free(r);
            if (seen) continue;
            std::stringstream ms;
            ms << mi.rdbuf();
            int idx = diag.addFile(path, ms.str());
            Program Q = parse(lex(ms.str(), idx));
            if (Q.init) diag.error(Q.initLoc, "un módulo no puede tener init", "init va en el programa principal");
            for (auto& x : Q.uses) P.uses.push_back(x);
            for (auto& x : Q.structs) P.structs.push_back(std::move(x));
            for (auto& x : Q.arenas) P.arenas.push_back(std::move(x));
            for (auto& x : Q.fns) P.fns.push_back(std::move(x));
            for (auto& x : Q.procs) P.procs.push_back(std::move(x));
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

static int realMain(int argc, char** argv) {
    argv0 = argv[0];
    if (argc == 2 && std::string(argv[1]) == "lsp")
        return lspMain([](const std::string& path, const std::string& src) {
            auto* sink = diag.sink;
            diag = Diagnostics{};
            diag.sink = sink;
            diag.load(path, src);
            diag.color = false;
            frontend(path, src);
        });
    if (argc < 3) return usage();
    std::string cmd = argv[1], file, out;
    std::vector<std::string> libs, progArgs;
    int opt = 2;
    bool showOpt = false, tsan = false, write = false, debug = false;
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
        else if (a == "--tsan") tsan = true;
        else if (a.size() > 2 && a.compare(0, 2, "-l") == 0) libs.push_back(a);
        else if (!a.empty() && a[0] == '-') return usage();
        else file = a;
    }
    if (file.empty() || (cmd != "run" && cmd != "build" && cmd != "check" && cmd != "ir" && cmd != "plan" && cmd != "mlir" && cmd != "fmt")) return usage();

    std::ifstream in(file);
    if (!in) {
        fprintf(stderr, "dunac: no pude abrir '%s'\n", file.c_str());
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
            std::ofstream o(file);
            o << f;
        }
        return 0;
    }

    Program P = frontend(file, src);
    if (diag.errors > 0) {
        fprintf(stderr, "%d %s", diag.errors, diag.errors == 1 ? "error" : "errores");
        if (diag.warnings) fprintf(stderr, ", %d %s", diag.warnings, diag.warnings == 1 ? "aviso" : "avisos");
        fprintf(stderr, "\n");
        return 1;
    }
    if (cmd == "mlir") {
        std::cout << emitMlir(P);
        return 0;
    }
    if (cmd == "plan") {
        plan(P);
        return 0;
    }
    if (cmd == "check") {
        fprintf(stderr, "sin errores%s\n", diag.warnings ? (", " + std::to_string(diag.warnings) + " aviso(s)").c_str() : "");
        return 0;
    }

    std::string ir = codegen(P, file, debug);
    if (cmd == "ir") {
        std::cout << (showOpt ? backend(ir, opt, "") : ir);
        return 0;
    }

    std::string obj = tempPath(".o");
    backend(ir, opt, obj, tsan);

    std::string rt = rtPath();
    std::string cc = getenv("DUNA_CC") ? getenv("DUNA_CC") : "cc";
    bool run = cmd == "run";
    if (out.empty()) {
        if (run) out = tempPath("");
        else {
            std::string base = file.substr(file.rfind('/') + 1);
            auto dot = base.rfind(".duna");
            out = dot == std::string::npos ? base + ".out" : base.substr(0, dot);
        }
    }
    std::vector<std::string> link{cc, obj, rt, "-o", out};
    for (auto& l : libs) link.push_back(l);
    link.push_back("-lm");
    link.push_back("-pthread");
    if (tsan) link.push_back("-fsanitize=thread");
    int rc = runCmd(link);
    remove(obj.c_str());
    if (rc != 0) {
        fprintf(stderr, "dunac: falló el enlazado (¿existe %s?)\n", rt.c_str());
        return 1;
    }
    if (!run) return 0;
    std::vector<std::string> cmdline{out};
    cmdline.insert(cmdline.end(), progArgs.begin(), progArgs.end());
    rc = runCmd(cmdline);
    remove(out.c_str());
    return rc;
}

// El verificador, el generador y LLVM recorren el árbol recursivamente. El
// parser limita la profundidad de las expresiones, pero lo que gasta cada nivel
// no depende de nosotros: compilamos en un hilo con pila propia y amplia para no
// depender de `ulimit -s`. Es memoria virtual: solo se usa la que se toca.
int main(int argc, char** argv) {
    struct Args { int argc; char** argv; int rc; } a{argc, argv, 0};
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_t th;
    if (pthread_attr_setstacksize(&at, size_t(512) << 20) == 0 &&
        pthread_create(&th, &at, [](void* p) -> void* {
            auto* a = static_cast<Args*>(p);
            a->rc = realMain(a->argc, a->argv);
            return nullptr;
        }, &a) == 0) {
        pthread_join(th, nullptr);
        return a.rc;
    }
    return realMain(argc, argv);  // sin hilo: con la pila de siempre
}
