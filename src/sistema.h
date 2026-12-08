// Lo que dunac necesita del sistema operativo, para POSIX y para Windows.
// Las rutas son UTF-8 y usan '/' también en Windows (que la acepta).
#pragma once
#include <string>
#include <vector>

namespace sys {

// Prepara la consola y devuelve los argumentos en UTF-8 (en Windows, los de
// main vienen en la página de códigos del sistema).
std::vector<std::string> setup(int argc, char** argv);

// Ruta completa del ejecutable de dunac, o "" si no se puede saber.
std::string exePath();

// Ruta absoluta y canónica de un archivo que existe, o "" si no existe.
std::string fullPath(const std::string& p);

bool readable(const std::string& p);

// Si la ruta es absoluta (/x en POSIX; C:/x, C:\x o \\servidor en Windows).
bool isAbsolute(const std::string& p);

// Posición del último separador de carpetas ('/', y también '\' en Windows).
size_t lastSlash(const std::string& p);

// Crea un archivo temporal vacío con ese sufijo y devuelve su ruta.
std::string tempFile(const char* suffix);

// Ejecuta un programa (buscándolo en el PATH) y espera a que termine. Devuelve
// su código de salida; 128 + señal si lo mató una señal; 127 si no se pudo ejecutar.
int run(const std::vector<std::string>& argv);

// Como run, pero sin mostrar nada: la salida y los errores del programa (juntos)
// quedan en out. Se puede llamar desde varios hilos a la vez.
int runCapture(const std::vector<std::string>& argv, std::string& out);

// Corre f en un hilo con una pila de 'bytes' bytes; si no se puede, en este hilo.
int withBigStack(size_t bytes, int (*f)(void*), void* arg);

}  // namespace sys
