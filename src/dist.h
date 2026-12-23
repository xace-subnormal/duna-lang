// dunac dist programa.duna: una carpeta lista para distribuir, con el ejecutable, los
// archivos del juego ([dist] files, menos los de exclude, en el duna.toml junto al programa, copiados con su
// ruta: program_path los encuentra), SDL3 si el programa la usa, y las licencias.
#pragma once
#include <string>
#include <vector>

namespace dist {

struct Plan {
    std::string progDir;             // la carpeta del .duna
    std::string name;                // [package] name, o el nombre del .duna
    std::vector<std::string> files;  // [dist] files
    std::vector<std::string> exclude;  // [dist] exclude: patrones de lo que no se copia
    std::string out;                 // la carpeta que se arma
};

// Lee el duna.toml, revisa los archivos y deja lista (vacía) la carpeta outDir (si es
// "", <nombre>-linux o <nombre>-windows).
bool prepare(const std::string& file, const std::string& outDir, bool windows, Plan& p);

// Con el ejecutable ya en la carpeta: copia los archivos, SDL3 (sdlFija, si no
// es ""; si no, la del sistema) y las licencias.
bool finish(const Plan& p, bool windows, bool usesSdl, const std::vector<std::string>& cLibs,
            const std::string& dunacDir, const std::string& sdlFija = "");

}  // namespace dist
