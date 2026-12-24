// Se incluye antes que todo al compilar el runtime a WebAssembly (web/compilar.sh): lo
// que WASI no tiene y que en una página no puede existir (sockets, procesos, señales).
// La red falla con el error de siempre, "no se pudo", en vez de no compilar.
#pragma once
#include <errno.h>
#include <netinet/in.h>
#include <signal.h>
#include <stddef.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#define DUNA_WEB 1

__attribute__((unused)) static int web_no(int x, ...) { (void)x; errno = ENOSYS; return -1; }
__attribute__((unused)) static int web_no_p(const void *x, ...) { (void)x; errno = ENOSYS; return -1; }
#define socket web_no
#define bind web_no
#define listen web_no
#define connect web_no
#define sendmsg web_no
#undef setsockopt
#define setsockopt web_no
#define getsockname web_no
#define getpeername web_no
#define dup2 web_no
#define kill web_no
#define waitpid web_no
#define fork() web_no(0)
#define execvp web_no_p
#define pipe web_no_p
#ifndef SO_ERROR
#define SO_ERROR 4
#endif
#ifndef SO_REUSEADDR
#define SO_REUSEADDR 2
#define SO_RCVTIMEO 20
#define SO_SNDTIMEO 21
#endif

struct sigaction { void (*sa_handler)(int); int sa_mask, sa_flags; };
#define SA_RESTART 0
#define sigemptyset(m) ((void)(m))
#define sigaction(s, a, o) ((void)(a))

// La "biblioteca" SDL3 de web/wasm/sdl_web.c.
#include <dlfcn.h>
void *duna_web_dlopen(const char *n, int f);
void *duna_web_dlsym(void *l, const char *n);
#define dlopen duna_web_dlopen
#define dlsym duna_web_dlsym
