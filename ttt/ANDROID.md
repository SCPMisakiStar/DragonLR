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
| VFPU en el interprete | delega en `psp_vfpu` (`vfpu_exec.h`); NO cubierto por la prueba diferencial |
| Conexion en `psp_call` / `psp_jump` / `psp_resolve` y tablas `IMPORTS` en tiempo de ejecucion (leidas del ELF) | pendiente |
| Overlays (bancos) y `ovl_wrappers` en el interprete | pendiente (el interprete lee la memoria, pero los wrappers de overlay se marcan por banco) |
| Modo 60 fps (dos copias 30/60 de funciones, `psp_fps60()`) | pendiente |
| Parches binarios (`patchers/`) y extraccion de assets (`tools/extract_assets.py`), hoy en Python y para PC | se hacen a mano en un PC y se copia el resultado al telefono |
| Runtime de Windows (ventana, audio, entrada, red) y OpenGL 3.3 | pendiente: SDL3 + OpenGL ES |
| Rendimiento del interprete en el telefono | sin medir |
| Entrada en el Launcher y descarga del modulo | pendiente |

Nada de esto se ha probado en un dispositivo ni con el juego real.
