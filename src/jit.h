#pragma once
#include <string>
#include <vector>

// dunac jit: compila el IR (ya optimizado) en memoria y corre el programa en este
// mismo proceso, con el runtime que va dentro de dunac. Devuelve lo que devuelve el
// programa.
int runJit(const std::string& ir, const std::string& file, const std::vector<std::string>& args);
