// dunac jit: el runtime va compilado dentro de dunac, y el programa llega después,
// compilado en memoria. Lo que define el programa (las tablas, los procesos, los
// datos del sistema) no existe al enlazar dunac: el runtime lo lee a través de
// punteros que llena duna_jit_enlazar, uno por símbolo. Cada nombre de abajo se
// convierte en una lectura de su puntero, así que el resto del runtime no cambia.
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    const int64_t *nprocs;
    void (*const *procs)(void);
    bool (*const *guards)(void);
    const int64_t *tick_ms;
    const uint64_t *proc_arenas;
    const char *const *proc_names;
    const int64_t *proc_level;
    const int64_t *proc_flags;
    const int64_t *nslots;
    const int64_t *slot_trig_off;
    const int64_t *slot_trig;
    const char *const *slot_names;
    const int64_t *narenas;
    const char *const *arena_names;
    const int64_t *neach;
    const int64_t *each_slot;
    const int64_t *each_proc;
    const int64_t *each_size;
    void *const *each_buf;
    void **const *each_base;
    void (*program_init)(void);
    const int64_t *sys_slot;
    const int64_t *sys_arena;
    const int64_t *sys_used;
    const int64_t *sys_escrito;
    void *const *sys_ptr;
    void (*vivo_guardar)(void);
} DunaPrograma;

extern DunaPrograma duna_programa;

// Llena duna_programa con buscar(nombre), que da la dirección de cada símbolo del
// programa. Devuelve el nombre del primero que falta, o NULL.
const char *duna_jit_enlazar(void *(*buscar)(const char *nombre));

#define duna_nprocs (*duna_programa.nprocs)
#define duna_procs (duna_programa.procs)
#define duna_guards (duna_programa.guards)
#define duna_tick_ms (duna_programa.tick_ms)
#define duna_proc_arenas (duna_programa.proc_arenas)
#define duna_proc_names (duna_programa.proc_names)
#define duna_proc_level (duna_programa.proc_level)
#define duna_proc_flags (duna_programa.proc_flags)
#define duna_nslots (*duna_programa.nslots)
#define duna_slot_trig_off (duna_programa.slot_trig_off)
#define duna_slot_trig (duna_programa.slot_trig)
#define duna_slot_names (duna_programa.slot_names)
#define duna_narenas (*duna_programa.narenas)
#define duna_arena_names (duna_programa.arena_names)
#define duna_neach (*duna_programa.neach)
#define duna_each_slot (duna_programa.each_slot)
#define duna_each_proc (duna_programa.each_proc)
#define duna_each_size (duna_programa.each_size)
#define duna_each_buf (duna_programa.each_buf)
#define duna_each_base (duna_programa.each_base)
#define duna_program_init (*duna_programa.program_init)
#define duna_sys_slot (duna_programa.sys_slot)
#define duna_sys_arena (*duna_programa.sys_arena)
#define duna_sys_used (*duna_programa.sys_used)
#define duna_sys_escrito (*duna_programa.sys_escrito)
#define duna_sys_ptr (duna_programa.sys_ptr)
#define duna_vivo_guardar (*duna_programa.vivo_guardar)
