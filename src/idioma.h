// Idioma de los mensajes del compilador: inglés, o español si así lo pide
// DUNA_LANG=es (o --lang=es) o si el sistema está en español.
//
// Los mensajes se escriben en español en el código, dentro de M("..."); M devuelve
// la traducción al inglés de src/mensajes_en.inc si el idioma es inglés. Un mensaje
// sin traducción sale tal cual.
#pragma once
#include <string>

bool spanish();
void setLanguage(const std::string& lang);  // "es" o "en"; también lo hereda el programa (run)
const char* M(const char* es);
