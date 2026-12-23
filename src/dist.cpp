// dunac dist: una carpeta lista para distribuir un programa (ver dist.h).
#include "dist.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "idioma.h"
#include "paquetes.h"
#include "sistema.h"

#ifndef _WIN32
#include <dlfcn.h>
#endif

namespace fs = std::filesystem;

namespace dist {

namespace {

// Una carpeta que armó dunac dist (tiene LICENSES/duna.txt) se puede rehacer.
const char* MARCA = "LICENSES/duna.txt";

bool fallo(const std::string& msg, const std::string& hint = "") {
    fprintf(stderr, "dunac dist: %s\n", msg.c_str());
    if (!hint.empty()) fprintf(stderr, "  %s\n", hint.c_str());
    return false;
}

std::string leer(const fs::path& p, bool* ok) {
    std::ifstream in(p, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    *ok = (bool)in;
    return ss.str();
}

bool escribir(const fs::path& p, const std::string& s) {
    std::ofstream o(p, std::ios::binary);
    o << s;
    return (bool)o;
}

std::vector<std::string> palabras(const std::string& s) {
    std::vector<std::string> r;
    std::istringstream in(s);
    std::string w;
    while (in >> w) r.push_back(w);
    return r;
}

// ¿Coincide un nombre con un patrón? '*' es cualquier texto sin '/', y '?', un carácter.
bool coincide(const char* p, const char* s) {
    if (!*p) return !*s;
    if (*p == '*') {
        for (;; s++) {
            if (coincide(p + 1, s)) return true;
            if (!*s || *s == '/') return false;
        }
    }
    return *s && (*p == *s || (*p == '?' && *s != '/')) && coincide(p + 1, s + 1);
}

// Copia un archivo o una carpeta (rel: su ruta desde la carpeta del programa), sin lo que
// dice exclude: un patrón sin '/' se compara con el nombre, en cualquier carpeta; con
// '/', con la ruta entera. usados marca los patrones que sirvieron.
void copiar(const Plan& p, const fs::path& rel, std::vector<bool>& usados, std::error_code& ec) {
    std::string ruta = rel.generic_string(), nombre = rel.filename().generic_string();
    bool fuera = false;
    for (size_t i = 0; i < p.exclude.size(); i++) {
        const std::string& e = p.exclude[i];
        if (coincide(e.c_str(), (e.find('/') == std::string::npos ? nombre : ruta).c_str())) fuera = usados[i] = true;
    }
    if (fuera) return;
    fs::path de = fs::path(p.progDir) / rel, a = fs::path(p.out) / rel;
    if (!fs::is_directory(de, ec)) {
        fs::create_directories(a.parent_path(), ec);
        if (!ec) fs::copy_file(de, a, fs::copy_options::overwrite_existing, ec);
        return;
    }
    fs::create_directories(a, ec);
    for (fs::directory_iterator it(de, ec), fin; !ec && it != fin; it.increment(ec)) {
        copiar(p, rel / it->path().filename(), usados, ec);
        if (ec) return;
    }
}

// La licencia de SDL3 (zlib), la de su LICENSE.txt.
const char* SDL_LICENCIA =
    "SDL3 (Simple DirectMedia Layer, https://libsdl.org)\n"
    "Copyright (C) 1997-2025 Sam Lantinga <slouken@libsdl.org>\n"
    "\n"
    "This software is provided 'as-is', without any express or implied\n"
    "warranty.  In no event will the authors be held liable for any damages\n"
    "arising from the use of this software.\n"
    "\n"
    "Permission is granted to anyone to use this software for any purpose,\n"
    "including commercial applications, and to alter it and redistribute it\n"
    "freely, subject to the following restrictions:\n"
    "\n"
    "1. The origin of this software must not be misrepresented; you must not\n"
    "   claim that you wrote the original software. If you use this software\n"
    "   in a product, an acknowledgment in the product documentation would be\n"
    "   appreciated but is not required.\n"
    "2. Altered source versions must be plainly marked as such, and must not be\n"
    "   misrepresented as being the original software.\n"
    "3. This notice may not be removed or altered from any source distribution.\n";

const char* DUNA_ENCABEZADO =
    "This program was made with Duna (https://github.com/xace-subnormal/duna-lang).\n"
    "It contains the Duna runtime and parts of the Duna standard library, under the\n"
    "Apache License 2.0, which follows. Their source code is at the address above.\n"
    "\n";

// La SDL3 de este sistema, para copiarla: DUNA_SDL3, o la que encuentra el cargador
// (en Linux) o la que está junto a dunac o en el PATH (Windows).
std::string buscarSdl(bool windows, const std::string& dunacDir) {
    if (const char* e = getenv("DUNA_SDL3"); e && *e) return e;
    if (windows) {
        std::error_code ec;
        if (fs::exists(fs::path(dunacDir) / "SDL3.dll", ec)) return (fs::path(dunacDir) / "SDL3.dll").string();
#ifdef _WIN32
        if (const char* path = getenv("PATH")) {
            std::string s = path, d;
            std::istringstream in(s);
            while (std::getline(in, d, ';'))
                if (!d.empty() && fs::exists(fs::path(d) / "SDL3.dll", ec)) return (fs::path(d) / "SDL3.dll").string();
        }
#endif
        return "";
    }
#if defined(_WIN32) || defined(__APPLE__)
    return "";
#else
    void* h = dlopen("libSDL3.so.0", RTLD_LAZY | RTLD_LOCAL);
    if (!h) return "";
    std::string r;
    Dl_info info;
    if (void* f = dlsym(h, "SDL_Init"); f && dladdr(f, &info) && info.dli_fname) r = info.dli_fname;
    dlclose(h);
    return r;
#endif
}

}  // namespace

bool prepare(const std::string& file, const std::string& outDir, bool windows, Plan& p) {
    std::string abs = sys::fullPath(file);
    size_t sl = sys::lastSlash(abs);
    p.progDir = sl == std::string::npos ? "." : abs.substr(0, sl);
    std::string base = abs.substr(sl == std::string::npos ? 0 : sl + 1);
    if (base.size() > 5 && base.compare(base.size() - 5, 5, ".duna") == 0) base.resize(base.size() - 5);

    std::string name, files, exclude, err;
    bool found = false;
    if (!pkg::distManifest(p.progDir, name, files, exclude, found, err)) return fallo(err);
    if (!found)
        fprintf(stderr, M("dunac dist: no hay duna.toml junto a %s: solo va el programa (los archivos del juego se "
                          "declaran en [dist] files = \"...\")\n"),
                base.c_str());
    p.name = name.empty() ? base : name;
    for (auto& f : palabras(files)) {
        fs::path rel(f);
        if (rel.is_absolute() || sys::isAbsolute(f) || f.find("..") != std::string::npos)
            return fallo(M("en [dist] files, '") + f + M("' debe ser una ruta dentro de la carpeta del programa"),
                         M("los archivos se copian con la misma ruta, junto al ejecutable, donde los busca program_path"));
        std::error_code ec;
        if (!fs::exists(fs::path(p.progDir) / rel, ec))
            return fallo(M("no existe '") + f + M("', que [dist] files nombra en ") + p.progDir + "/duna.toml");
        p.files.push_back(f);
    }
    for (auto& e : palabras(exclude)) {
        while (e.size() > 1 && e.back() == '/') e.pop_back();
        p.exclude.push_back(e.compare(0, 2, "./") == 0 ? e.substr(2) : e);
    }
    p.out = outDir.empty() ? p.name + (windows ? "-windows" : "-linux") : outDir;
    std::error_code ec;
    if (fs::exists(p.out, ec)) {
        bool vacia = fs::is_directory(p.out, ec) && fs::directory_iterator(p.out, ec) == fs::directory_iterator();
        if (!vacia && !fs::exists(fs::path(p.out) / MARCA, ec))
            return fallo(M("ya existe '") + p.out + M("' y no la armó dunac dist"),
                         M("bórrala o elige otra carpeta con -o"));
        fs::remove_all(p.out, ec);
        if (ec) return fallo(M("no pude borrar '") + p.out + "': " + ec.message());
    }
    fs::create_directories(p.out, ec);
    if (ec) return fallo(M("no pude crear '") + p.out + "': " + ec.message());
    return true;
}

bool finish(const Plan& p, bool windows, bool usesSdl, const std::vector<std::string>& cLibs,
            const std::string& dunacDir, const std::string& sdlFija) {
    std::error_code ec;
    fs::path out(p.out);
    // Los archivos del juego, con su ruta (las carpetas, enteras).
    std::vector<bool> usados(p.exclude.size());
    for (auto& f : p.files) {
        fs::path rel = fs::path(f).lexically_normal();
        if (!rel.has_filename()) rel = rel.parent_path();  // "datos/"
        copiar(p, rel, usados, ec);
        if (ec) return fallo(M("no pude copiar '") + f + "': " + ec.message());
    }
    for (size_t i = 0; i < p.exclude.size(); i++)
        if (!usados[i])
            fprintf(stderr, M("dunac dist: aviso: '%s', de [dist] exclude, no coincide con ningún archivo\n"), p.exclude[i].c_str());
    fs::create_directories(out / "LICENSES", ec);
    // La licencia del runtime y de la biblioteca estándar (Apache-2.0), del repositorio
    // (build/dunac, o bin/dunac del paquete publicado) o de una instalación.
    std::string apache;
    bool ok = false;
    for (const char* rel : {"/../LICENSES/Apache-2.0.txt", "/../lib/duna/LICENSE-Apache-2.0.txt"}) {
        apache = leer(dunacDir + rel, &ok);
        if (ok) break;
    }
    if (!ok) {
        fprintf(stderr, M("dunac dist: no encontré LICENSES/Apache-2.0.txt junto a dunac; la licencia de Duna va como "
                          "enlace\n"));
        apache = "https://www.apache.org/licenses/LICENSE-2.0.txt\n";
    }
    if (!escribir(out / "LICENSES" / "duna.txt", std::string(DUNA_ENCABEZADO) + apache))
        return fallo(M("no pude escribir ") + (out / "LICENSES" / "duna.txt").string());
    if (usesSdl) {
        std::string sdl = sdlFija.empty() ? buscarSdl(windows, dunacDir) : sdlFija;
        std::string dest = windows ? "SDL3.dll" : "libSDL3.so.0";
        if (sdl.empty())
            return fallo(M("el programa usa una ventana, sonido o mandos, y no encontré SDL3 para copiarla (") + dest + ")",
                         windows ? M("pon SDL3.dll (de https://github.com/libsdl-org/SDL/releases) junto a dunac, o "
                                     "su ruta en DUNA_SDL3")
                                 : M("instala el paquete SDL3 de tu distribución, o pon la ruta de libSDL3.so.0 en DUNA_SDL3"));
        fs::copy_file(fs::canonical(sdl, ec), out / dest, fs::copy_options::overwrite_existing, ec);
        if (ec) return fallo(M("no pude copiar SDL3 (") + sdl + "): " + ec.message());
        escribir(out / "LICENSES" / "SDL3.txt", SDL_LICENCIA);
    }
    for (auto& l : cLibs)
        fprintf(stderr,
                M("dunac dist: aviso: el programa usa la biblioteca de C '%s', que no va en la carpeta: quien lo corra "
                  "debe tenerla instalada\n"),
                l.c_str());
    return true;
}

}  // namespace dist
