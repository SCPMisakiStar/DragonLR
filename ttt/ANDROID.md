# TTTRecomp en Android (modo Tenkaichi Tag Team de DragonLR)

Rama de trabajo `tag-team-android`. El codigo de `ttt/` viene de TTTRecomp (GPL-3.0) y se adapta aqui.

## Decision de diseno

TTTRecomp genera C++ a partir del EBOOT de la ISO del usuario y lo compila en el PC. En Android eso no
se puede hacer (no hay compilador en el telefono) ni se puede distribuir (ese C++ es codigo del juego).
Por eso el modo Tag Team usa un **interprete MIPS dentro del propio motor**: el juego se lee del EBOOT
que aporta el usuario y se ejecuta al arrancar. El modulo descargable solo contiene el motor.

Por ahora el EBOOT descifrado lo aporta el usuario a mano (decision del usuario).

## Estado

| Pieza | Estado |
| --- | --- |
| `runtime/cpu/interp.{h,cpp}`: interprete entero + FPU, huecos de retardo, ramas likely, `bal` interno, hooks/wrappers/sondas/after/halves/PSP_ST por direccion | escrito |
| `tests/interp_diff`: prueba diferencial contra el C++ del emisor (programas aleatorios) | **pasa** (mas de 8.000 ejecuciones en 7 semillas, 0 diferencias; una mutacion deliberada del interprete si se detecta) |
| `runtime/cpu/jit_a64.{h,cpp}`: JIT MIPS->ARM64 por bloques sobre las instrucciones predecodificadas de la ruta rapida (`TTT_JIT=1`, apagado por defecto; `TTT_JIT_HOT` = umbral). Las instrucciones simples van nativas, el resto llama a la misma `run_ins`; las escrituras vigiladas salen del bloque si `psp_st_on` esta activo | escrito. **Validado solo en emulador** (`tests/jit_a64`, unicorn: programas aleatorios con ramas, huecos, likely y ayudantes, 0 diferencias frente al interprete). **Nunca ejecutado en un dispositivo** |
| VFPU en el interprete | delega en `psp_vfpu` (`vfpu_exec.h`); NO cubierto por la prueba diferencial |
| Conexion en `psp_call` / `psp_jump` / `psp_resolve` (`core/hooks/dispatch.inc`): lo no generado se interpreta; `psp_resolve` devuelve un adaptador por hilo | escrito; compila en el host (`boot.cpp`, `hooks.cpp`, `threads.cpp`, solo sintaxis) |
| `core/interp_glue.cpp`: `IMPORTS` leida del ELF cargado, nombres por NID (`psp_nids.json`), `BANKS` dinamico (un banco por overlay que carga el juego), `GAME_*` desde `recomp.txt` | escrito; `tests/interp_glue/run.sh` coincide con el generador en Python (17 hooks, 230 wrappers, 28 halves, 15 sondas, 169 after, 28 wrappers de overlay) |
| Overlays: el juego los carga en memoria con su propio cargador, el interprete los ejecuta; wrappers de overlay por indice de packfile | escrito, sin probar con el juego |
| Modo 60 fps (dos copias 30/60 de funciones, `psp_fps60()`) | pendiente |
| Parches binarios (`patchers/`) y extraccion de assets (`tools/extract_assets.py`), hoy en Python y para PC | se hacen a mano en un PC y se copia el resultado al telefono |
| Backend Android de ventana/renderizado | auditado: `window.cpp` solo tiene implementación nativa Win32; fuera de Windows usa stubs sin ventana/entrada/presentación. La ruta de presentación usa GLSL 330. Falta SDL3 + GLES 3.x; ver `android/PORTING_AUDIT.md` |
| Rendimiento del interprete en el telefono | sin medir |
| Entrada en el Launcher y descarga del modulo | pendiente |

Arranque (`main.inc`): tras cargar el ELF se llama a `psp_interp_init` (variables `TTT_RECOMP` y `TTT_NIDS` para las rutas). Se corrigio de paso `core/boot/watchpoint.inc` (`HleCur` solo existia en Windows).

Nada de esto se ha probado en un dispositivo ni con el juego real.


## Compilacion Android ARM64 (hito de infraestructura)

Se añadió `ttt/android/CMakeLists.txt`, que construye una biblioteca estática con:
- intérprete Allegrex/MIPS (`cpu/interp.cpp`);
- soporte VFPU (`cpu/vfpu.cpp`);
- conexión de importaciones y metadatos (`core/interp_glue.cpp`).

El workflow `TTTRecomp Android core (ARM64)` compila este núcleo con Android NDK para `arm64-v8a` y publica un artefacto temporal de CI. Este artefacto **no es el motor Android completo** y no debe instalarse ni ofrecerse como versión jugable.

### Auditoría técnica del backend (27-12-2026)\n\nSe revisaron `runtime/ui/window.cpp`, `runtime/gpu/gpu.cpp` y el target Android. La auditoría confirma que el target ARM64 actual no incluye la capa gráfica ni genera una biblioteca compartida. El documento `ttt/android/PORTING_AUDIT.md` fija la secuencia de implementación y los criterios de aceptación para no confundir una compilación del intérprete con un port jugable.\n\n### Trabajo que sigue bloqueando el paquete instalable

1. Sustituir/adaptar el backend de ventana de Windows por SDL3 en Android.
2. Adaptar el renderizador OpenGL 3.3 a OpenGL ES 3.x y validar shaders.
3. Implementar audio, entrada, mandos, almacenamiento y ciclo de vida Android.
4. Crear el ejecutable/runtime compartido que inicialice memoria PSP, cargue el EBOOT ELF aportado por el usuario y arranque `module_start`.
5. Integrar el runtime con `GameActivity` de DragonLR y probar en un dispositivo real.
6. Solo entonces generar el paquete Release `tttrecomp-android-arm64.zip` con `manifest.json`, `lib/libtttrecomp.so` y SHA-256 verificable.

La rama `integration/android-reconstruction` ya tiene el menú Beta y el instalador preparado para ese formato de Release. Mientras no exista el paquete completo, el instalador debe informar que todavía no está publicado.
