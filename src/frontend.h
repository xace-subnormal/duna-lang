// Del texto de un programa al AST revisado: lexer, parser (con los módulos de use) y
// análisis. Lo usan todos los comandos de dunac y el playground de la página (web/).
#pragma once
#include <string>
#include <vector>

#include "ast.h"

// Carpeta del ejecutable de dunac (ahí están duna_rt.o y ../lib).
std::string exeDir();
bool exists(const std::string& p);
// La biblioteca estándar.
std::string libDir();

// Las bibliotecas de C que piden los paquetes usados (libs en su duna.toml).
extern std::vector<std::string> libsDePaquetes;

// Los errores quedan en diag.
Program frontend(const std::string& file, const std::string& src, bool testMode = false);

// Analiza un programa sin generar código, dejando los mensajes en diag.sink.
void soloRevisar(const std::string& path, const std::string& src);
