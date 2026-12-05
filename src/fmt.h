#pragma once
#include <string>

// Formatea código Duna: sangría de 4 espacios según los corchetes abiertos y las
// líneas que continúan la anterior, sin espacios al final, como mucho una línea en
// blanco seguida y un salto de línea al final. No cambia nada dentro de las líneas.
std::string formatSource(const std::string& src);
