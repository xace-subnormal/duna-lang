#include "jit.h"

#include <llvm/AsmParser/Parser.h>
#include <llvm/Config/llvm-config.h>
#include <llvm/ExecutionEngine/Orc/Core.h>
#include <llvm/ExecutionEngine/Orc/ExecutionUtils.h>
#include <llvm/ExecutionEngine/Orc/LLJIT.h>
#include <llvm/ExecutionEngine/Orc/ThreadSafeModule.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>
#include <llvm/Support/DynamicLibrary.h>
#include <llvm/Support/Error.h>
#include <llvm/Support/SourceMgr.h>
#include <llvm/Support/TargetSelect.h>
#include <llvm/Support/raw_ostream.h>

#include <cstdio>

#include "idioma.h"

// El runtime compilado dentro de dunac (ver runtime/programa_jit.h y el Makefile).
extern "C" {
struct DunaSimbolo {
    const char* nombre;
    void* dir;
};
extern const DunaSimbolo duna_rt_simbolos[];
const char* duna_jit_enlazar(void* (*buscar)(const char* nombre));
int duna_rt_main(int argc, char** argv);
[[noreturn]] void duna_jit_exit(int code);
}

namespace {

llvm::orc::LLJIT* jit;

void* buscar(const char* nombre) {
    auto dir = jit->lookup(nombre);
    if (!dir) {
        llvm::consumeError(dir.takeError());
        return nullptr;
    }
    return dir->toPtr<void*>();
}

[[noreturn]] void fallo(const std::string& que, llvm::Error e) {
    std::string s;
    llvm::raw_string_ostream os(s);
    os << e;
    fprintf(stderr, "dunac jit: %s: %s\n", que.c_str(), s.c_str());
    exit(3);
}

}  // namespace

int runJit(const std::string& ir, const std::string& file, const std::vector<std::string>& args, int optLevel,
           const std::vector<std::string>& libs) {
    llvm::InitializeNativeTarget();
    llvm::InitializeNativeTargetAsmPrinter();
    llvm::InitializeNativeTargetAsmParser();

    auto maquina = llvm::orc::JITTargetMachineBuilder::detectHost();
    if (!maquina) fallo(M("no pude crear el JIT"), maquina.takeError());
    maquina->setCodeGenOptLevel(optLevel > 0 ? llvm::CodeGenOptLevel::Default : llvm::CodeGenOptLevel::None);
    auto creado = llvm::orc::LLJITBuilder().setJITTargetMachineBuilder(std::move(*maquina)).create();
    if (!creado) fallo(M("no pude crear el JIT"), creado.takeError());
    std::unique_ptr<llvm::orc::LLJIT> J = std::move(*creado);
    jit = J.get();
    llvm::orc::JITDylib& JD = J->getMainJITDylib();

    // Las bibliotecas de C (-lfoo): se cargan en el proceso, donde se buscan los
    // símbolos que el runtime no tiene.
    for (const std::string& l : libs) {
        std::string nombre = l.substr(2), err;
#if defined(_WIN32)
        std::vector<std::string> archivos{nombre + ".dll", "lib" + nombre + ".dll"};
#elif defined(__APPLE__)
        std::vector<std::string> archivos{"lib" + nombre + ".dylib"};
#else
        std::vector<std::string> archivos{"lib" + nombre + ".so"};
#endif
        bool cargada = false;
        for (auto& a : archivos)
            if (!llvm::sys::DynamicLibrary::LoadLibraryPermanently(a.c_str(), &err)) {
                cargada = true;
                break;
            }
        // Sin el .so de desarrollo (libfoo.so), la versión instalada (libfoo.so.N).
#if !defined(_WIN32) && !defined(__APPLE__)
        for (int v = 0; !cargada && v < 100; v++)
            cargada = !llvm::sys::DynamicLibrary::LoadLibraryPermanently(("lib" + nombre + ".so." + std::to_string(v)).c_str(), &err);
#endif
        if (!cargada) {
            fprintf(stderr, M("dunac jit: no encontré la biblioteca de C '%s'\n"), nombre.c_str());
            return 1;
        }
    }

    // Primero el runtime de dunac; lo demás (libc, libm) se busca en el proceso.
    llvm::orc::SymbolMap rt;
    for (const DunaSimbolo* s = duna_rt_simbolos; s->nombre; s++)
        rt[J->mangleAndIntern(s->nombre)] = {llvm::orc::ExecutorAddr::fromPtr(s->dir), llvm::JITSymbolFlags::Exported};
    if (auto e = JD.define(llvm::orc::absoluteSymbols(std::move(rt)))) fallo(M("no pude cargar el runtime"), std::move(e));
    auto proceso = llvm::orc::DynamicLibrarySearchGenerator::GetForCurrentProcess(J->getDataLayout().getGlobalPrefix());
    if (!proceso) fallo(M("no pude cargar el runtime"), proceso.takeError());
    JD.addGenerator(std::move(*proceso));

    auto ctx = std::make_unique<llvm::LLVMContext>();
    llvm::SMDiagnostic err;
    std::unique_ptr<llvm::Module> mod = llvm::parseAssemblyString(ir, err, *ctx);
    if (!mod) {
        err.print("dunac", llvm::errs());
        return 3;
    }
    mod->setDataLayout(J->getDataLayout());
    #if LLVM_VERSION_MAJOR < 21
    mod->setTargetTriple(J->getTargetTriple().str());  // LLVM 20 recibe texto
#else
    mod->setTargetTriple(J->getTargetTriple());
#endif
    if (auto e = J->addIRModule(llvm::orc::ThreadSafeModule(std::move(mod), std::move(ctx))))
        fallo(M("no pude compilar el programa"), std::move(e));
    if (auto e = J->initialize(JD)) fallo(M("no pude compilar el programa"), std::move(e));

    if (const char* falta = duna_jit_enlazar(buscar)) {
        fprintf(stderr, M("dunac jit: el programa no define '%s'\n"), falta);
        return 3;
    }

    std::vector<std::string> todos{file};
    todos.insert(todos.end(), args.begin(), args.end());
    std::vector<char*> argv;
    for (auto& a : todos) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    fflush(stdout);
    // Sin volver a main: al salir, ni el JIT ni LLVM corren sus destructores (ver
    // runtime/salida_jit.h).
    duna_jit_exit(duna_rt_main((int)todos.size(), argv.data()));
}
