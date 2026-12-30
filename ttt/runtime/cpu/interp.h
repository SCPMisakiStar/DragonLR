#pragma once
// Interprete MIPS (Allegrex) para TTTRecomp en Android.
//
// Sustituye al C++ que el recompilador generaba a partir del EBOOT del usuario: el codigo del
// juego se lee de la memoria emulada (psp_mem) y se ejecuta aqui, asi que no hace falta generar ni
// compilar nada del juego y el modulo descargable no lleva codigo del juego.
//
// Mantiene las mismas reglas que recompiler/emitter.py (huecos de retardo, ramas "likely", ramas
// enlazadas usadas como llamada interna, hooks en entradas de funcion, sondas, "after", guardado
// a medias de los acumuladores y la regla PSP_ST de las escrituras de la imagen principal).
#include "psp.h"
#include <cstdint>

// Marcas por direccion (archivo games/<juego>/recomp.txt)
enum : uint8_t {
    IF_HOOK  = 1,    // psp_hook al entrar en la funcion
    IF_WRAP  = 2,    // la funcion pasa por psp_wrap
    IF_HALF  = 4,    // escritura float a medio camino (psp_half)
    IF_PROBE = 8,    // psp_probe antes de la instruccion
    IF_AFTER = 16,   // psp_after despues de la instruccion
    IF_OVLWRAP = 32, // wrapper de overlay: solo cuando el banco activo coincide
};

// Lee las secciones [hooks] [wrappers] [halves] [probes] [after] de recomp.txt (texto completo).
// Devuelve el numero de direcciones marcadas.
int interp_load_config(const char* recomp_txt, size_t len);
void interp_mark(uint32_t addr, uint8_t flags);
void interp_set_bank(int indice_packfile);   // banco de overlay activo (para los wrappers de overlay)
uint8_t interp_flags(uint32_t addr);
void interp_clear();
void interp_invalidate(uint32_t addr, uint32_t len);   // el codigo de esa zona cambio: se olvida lo predecodificado

// Entrada de una funcion con la semantica de f_XXXXXXXX(c): contador, hook, wrapper y ejecucion
// hasta el "jr ra" que la termina.
void interp_enter(Ctx& c, uint32_t dir);

// Ejecuta desde pc sin las comprobaciones de entrada (cuerpo de la funcion).
void interp_exec(Ctx& c, uint32_t pc);

void interp_jit_stats(uint64_t out[6]);   // JIT: bloques, ejecuciones, instrucciones en JIT, salidas anticipadas, vaciados, activo
extern uint64_t interp_instr_count;   // instrucciones ejecutadas (diagnostico)
