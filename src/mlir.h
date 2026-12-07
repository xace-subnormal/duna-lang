#pragma once
#include "ast.h"

// Emite en el dialecto MLIR "duna" las fn numéricas del programa (tuberías sobre
// range con map, filter, sum, count y fold, aritmética, if y llamadas). Las que usan
// algo más quedan fuera, con un comentario que dice por qué. Lo experimental (min y
// max de una tubería...) solo se emite con `experimental`, y esas fn llevan el
// atributo duna.experimental.
std::string emitMlir(Program& P, bool experimental = false);
