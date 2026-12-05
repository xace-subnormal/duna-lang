#pragma once
#include "ast.h"

// Genera un módulo LLVM IR (texto) a partir de un programa ya analizado.
// Con debug, agrega información de depuración DWARF (líneas de origen).
std::string codegen(Program& P, const std::string& sourceName, bool debug = false);
