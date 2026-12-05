// dunac run --live: recarga en caliente (experimental).
#pragma once
#include <string>
#include <vector>

// Compila 'file' con 'dunac build', lo ejecuta y vigila 'fuentes'. Cuando cambia
// alguno, recompila; si compila, le pide al programa que guarde su estado y salga,
// y ejecuta la versión nueva, que lo retoma. Devuelve el código del programa.
int vivo(const std::string& dunac, const std::string& file, const std::vector<std::string>& fuentes,
         const std::vector<std::string>& opciones, const std::vector<std::string>& args);
