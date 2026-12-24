// WASI no tiene procesos: lo que paquetes.cpp usa para llamar a git falla siempre (en la
// página, los paquetes son los que ya vienen en la carpeta de archivos).
#pragma once
#include <stdio.h>
#define WIFEXITED(s) 0
#define WEXITSTATUS(s) 127
#define WIFSIGNALED(s) 0
#define WTERMSIG(s) 0
static inline FILE *popen(const char *c, const char *m) { (void)c; (void)m; return 0; }
static inline int pclose(FILE *f) { (void)f; return 1; }
