#pragma once
#include <string>
#include <vector>

// dunac jit: compila el IR (ya optimizado) en memoria y corre el programa en este
// mismo proceso, con el runtime que va dentro de dunac. Devuelve lo que devuelve el
// programa. Con optLevel 0 el código máquina tampoco se optimiza (arranca antes).
int runJit(const std::string& ir, const std::string& file, const std::vector<std::string>& args, int optLevel);
