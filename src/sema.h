#pragma once
#include "ast.h"

// Resuelve nombres, revisa tipos y permisos de lectura/escritura de los procesos,
// detecta ciclos y calcula el orden de ejecución. Reporta errores en `diag`.
void analyze(Program& P);

// ¿La expresión nunca produce un valor (error(...), o un if con error en las dos ramas)?
bool isNever(const Expr* e);
