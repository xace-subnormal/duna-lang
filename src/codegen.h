#pragma once
#include "ast.h"

// Genera un módulo LLVM IR (texto) a partir de un programa ya analizado.
std::string codegen(Program& P, const std::string& sourceName);
