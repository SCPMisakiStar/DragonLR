#pragma once
// JIT MIPS -> ARM64 (bloques). Parte de las instrucciones ya predecodificadas de la ruta rapida (interp_ins.h): las
// simples se emiten como codigo nativo y el resto llama a un ayudante que ejecuta esa instruccion con la misma funcion
// que la ruta rapida, asi la semantica es la misma. El bloque termina en un salto (con su hueco de retardo), antes de
// jal/jalr/jr ra, o antes de cualquier instruccion que no se pueda traducir, y devuelve el pc siguiente.
// Si psp_st_on esta activo antes de una escritura vigilada, sale con (pc de esa instruccion | 1) sin haberla ejecutado.
#include "psp.h"
#include "cpu/interp_ins.h"

typedef uint32_t (*JitFn)(Ctx*, uint8_t* mem, uint32_t mask);
struct JitBlock { JitFn fn; uint32_t n; };                      // n: instrucciones MIPS del bloque (con huecos)
typedef const Ins* (*JitGetIns)(uint32_t pc);                   // instruccion ya decodificada en pc, o nullptr
typedef void (*JitHelper)(Ctx*, const Ins*);                    // ejecuta una instruccion simple (la de la ruta rapida)

// Emite el bloque que empieza en pc a out[0..cap). Devuelve el numero de palabras (0 si no hay bloque util o no cabe).
// Copia en el almacen de ayudantes las instrucciones a las que llama el codigo. Util en pruebas del anfitrion.
size_t jit_emit(uint32_t pc, JitGetIns get, JitHelper helper, uint32_t* out, size_t cap, uint32_t* n_ins, bool* uses_frame);
// Traduce a memoria ejecutable (solo en ARM64). false si no hay bloque util o no hay memoria ejecutable.
bool jit_translate(uint32_t pc, JitGetIns get, JitHelper helper, JitBlock* out);
void jit_set_st_flag(const bool* p);   // direccion del flag de vigilancia de escrituras (por defecto psp_st_on; pruebas)
bool jit_supported();
bool jit_arena_full();   // la ultima traduccion fallo por falta de memoria de codigo: pedir jit_reset() en un punto seguro
void jit_reset();   // descarta todo el codigo y las copias (punto seguro: nada ejecutandose)
