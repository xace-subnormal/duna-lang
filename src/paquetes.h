// Paquetes, al estilo de Go: un paquete es un repositorio git, se nombra por su
// ruta (use "github.com/ana/json") y sus versiones son los tags vX.Y.Z.
//
//   duna.toml   el manifiesto del proyecto: [package], [deps] y [replace]
//   duna.lock   la versión elegida de cada paquete (también los indirectos) y el
//               hash de sus archivos
//   caché       DUNA_CACHE, o ~/.cache/duna/pkg: ruta@versión, compartida
//
// Las versiones se eligen como en Go (selección de versión mínima): de cada
// paquete, la mayor de las versiones que piden el proyecto y sus dependencias.
// El hash es el de los archivos, no el de cómo se descargaron: da lo mismo un
// git clone que un tarball (como baja los paquetes el IDE de Android).
#pragma once
#include <string>
#include <vector>

namespace pkg {

// Si la ruta de un use nombra un paquete: no termina en .duna y su primera
// parte es un dominio (github.com/ana/json).
bool isPackagePath(const std::string& usePath);

struct Resolved {
    std::string file, name;    // el archivo .duna y el nombre del módulo
    std::string error, hint;   // si no se pudo
    // Las bibliotecas de C del paquete (libs = "sqlite3 z" en el [package] de su
    // duna.toml): se enlazan con -l, y dunac jit las carga.
    std::vector<std::string> libs;
};

// Resuelve use "ruta" con el duna.toml y el duna.lock del proyecto de 'fromFile',
// el primer duna.toml subiendo desde su carpeta. 'fromFile' es el archivo principal
// del programa: dentro de un paquete valen las versiones que eligió el proyecto.
Resolved resolve(const std::string& fromFile, const std::string& usePath);

// Las bibliotecas de C del proyecto de 'file' (libs en el [package] de su duna.toml):
// un paquete que se prueba o se corre en su propia carpeta las necesita también.
Resolved projectLibs(const std::string& file);

// dunac pkg <subcomando> ...
int command(const std::vector<std::string>& args);

// El hash de los archivos de una carpeta (h1:...), el que guarda duna.lock.
std::string dirHash(const std::string& dir);

// El [package] name y el [dist] files del duna.toml de 'dir' (found: si lo hay).
bool distManifest(const std::string& dir, std::string& name, std::string& files, std::string& exclude, bool& found, std::string& err);

}  // namespace pkg
