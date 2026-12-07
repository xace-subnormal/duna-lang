// medir <archivo> <límite en s> programa args...: corre el programa y escribe en
// <archivo> "segundos memoria_kb código". Lo hace un proceso chico para que la
// memoria máxima sea solo la del programa (correr.py la usa).
#define _GNU_SOURCE
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static pid_t hijo;
static void vencido(int s) { (void)s; kill(hijo, SIGKILL); }

int main(int argc, char **argv) {
    if (argc < 4) return 2;
    struct timespec a, b;
    clock_gettime(CLOCK_MONOTONIC, &a);
    hijo = fork();
    if (hijo == 0) {
        execvp(argv[3], argv + 3);
        _exit(127);
    }
    signal(SIGALRM, vencido);
    alarm((unsigned)atoi(argv[2]));
    int estado;
    struct rusage uso;
    while (wait4(hijo, &estado, 0, &uso) < 0) {}
    clock_gettime(CLOCK_MONOTONIC, &b);
    FILE *f = fopen(argv[1], "w");
    if (!f) return 2;
    int codigo = WIFEXITED(estado) ? WEXITSTATUS(estado) : 128 + WTERMSIG(estado);
    fprintf(f, "%.6f %ld %d\n", (double)(b.tv_sec - a.tv_sec) + (double)(b.tv_nsec - a.tv_nsec) / 1e9, uso.ru_maxrss, codigo);
    fclose(f);
    return 0;
}
