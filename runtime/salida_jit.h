// dunac jit: el programa corre dentro del proceso de dunac, que tiene su propio LLVM.
// Un driver de OpenGL puede cargar otro LLVM (Mesa lo hace), y con una libc que no
// distingue versiones de símbolos (musl, Android) los destructores de los dos LLVM
// se pisan al salir y el proceso se cae. Por eso, en modo JIT, exit y atexit del
// runtime son estos: al terminar se corre solo la limpieza del runtime (la
// terminal, la ventana, la captura) y se sale con _exit.
#pragma once
#ifdef DUNA_JIT
#include <stdlib.h>
int duna_jit_atexit(void (*f)(void));
_Noreturn void duna_jit_exit(int code);
#define atexit duna_jit_atexit
#define exit duna_jit_exit
#endif
