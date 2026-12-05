#pragma once
#include "ast.h"

// Emite en el dialecto MLIR "duna" las fn numéricas del programa (tuberías sobre
// range con map, filter, sum y count, aritmética, if y llamadas). Las que usan algo
// más quedan fuera, con un comentario que dice por qué.
std::string emitMlir(Program& P);
