// El compilador de Duna para el playground: el mismo frontend de dunac, sin LLVM. Del
// texto de un programa saca los errores (en JSON, como dunac check --json) y el LLVM IR,
// que web/sitio/ir2wasm.js convierte a WebAssembly.
//
// Los archivos (la biblioteca estándar, los paquetes, el programa) están en el sistema
// de archivos en memoria de web/sitio/wasi.js, y dunac cree estar en /duna/bin/dunac.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "../../src/codegen.h"
#include "../../src/fmt.h"
#include "../../src/frontend.h"
#include "../../src/idioma.h"
#include "../../src/lexer.h"
#include "../../src/lsp.h"
#include "../../src/sistema.h"

namespace sys {
std::string exePath() { return "/duna/bin/dunac"; }
std::string fullPath(const std::string& p) {
    std::error_code ec;
    if (p.empty() || !std::filesystem::exists(p, ec)) return "";
    return std::filesystem::path(isAbsolute(p) ? p : "/" + p).lexically_normal().string();
}
bool readable(const std::string& p) {
    std::error_code ec;
    return std::filesystem::exists(p, ec);
}
bool isAbsolute(const std::string& p) { return !p.empty() && p[0] == '/'; }
size_t lastSlash(const std::string& p) { return p.rfind('/'); }
std::string tempFile(const char*) { return "/tmp/duna"; }
int run(const std::vector<std::string>&) { return 127; }
int runCapture(const std::vector<std::string>&, std::string&) { return 127; }
}  // namespace sys

static std::string salida;

static std::string leer(const char* ruta) {
    std::ifstream in(ruta, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

#define EXPORTAR(n) extern "C" __attribute__((export_name(#n)))

EXPORTAR(largo) int largo() { return (int)salida.size(); }

EXPORTAR(idioma) void idioma(int es) { setLanguage(es ? "es" : "en"); }

// Los errores y avisos de /prog.duna (u otro archivo), en JSON.
EXPORTAR(revisar) const char* revisar(const char* ruta) {
    salida = dunacRevisar(ruta);
    return salida.data();
}

// El LLVM IR; vacío si el programa tiene errores.
EXPORTAR(compilar) const char* compilar(const char* ruta) {
    std::string src = leer(ruta);
    diag = Diagnostics{};
    std::vector<Diagnostics::Record> mensajes;  // ya los muestra revisar()
    diag.sink = &mensajes;
    diag.load(ruta, src);
    libsDePaquetes.clear();
    Program P = frontend(ruta, src);
    salida = diag.errors ? "" : codegen(P, ruta, false);
    diag.sink = nullptr;
    return salida.data();
}

// El programa formateado; vacío si no se puede leer.
EXPORTAR(formatear) const char* formatear(const char* ruta) {
    std::string src = leer(ruta);
    diag = Diagnostics{};
    std::vector<Diagnostics::Record> mensajes;
    diag.sink = &mensajes;
    diag.load(ruta, src);
    try {
        lex(src);
        salida = diag.errors ? "" : formatSource(src);
    } catch (CompileError&) {
        salida = "";
    }
    diag.sink = nullptr;
    return salida.data();
}
