# HUD Infinite World

Este directorio contiene el mod Lua de compatibilidad y el recurso de audio utilizado por el renderer nativo C++.

## Instalación

Copiar la carpeta completa `HUD_Infinite_World` dentro de `mods/` junto al ejecutable del port (o dentro de la carpeta indicada por `BT3_MODS`). Deben quedar juntos:

- `mod.lua`
- `explosion.mp3`

En Android, usar la carpeta de mods que exponga la instalación del port y conservar exactamente el nombre `HUD_Infinite_World`; el audio nativo busca `HUD_Infinite_World/explosion.mp3` dentro de `Mods_Folder()`.

## Activación

1. Habilitar el mod **HUD_Infinite_World** en **F1 > Mods**.
2. Abrir **F1 > Mods > Modo Infinite World** y activar el interruptor maestro.
3. Para probar el renderer C++, activar **Usar renderizador nativo (experimental)** dentro de los ajustes del HUD.
4. Para volver al renderer Lua, desactivar la opción nativa.

El renderer C++ permanece experimental hasta completar las pruebas visuales y funcionales. El recurso MP3 es una versión comprimida del `explosion.wav` incluido en el ZIP original.

## Prueba integral recomendada

Con el mod instalado, el interruptor maestro activo y **Usar renderizador nativo (experimental)** habilitado:

1. En un combate 1VS1, recibir daño en ambos jugadores y comprobar la dirección de vaciado, el rastro y el pulso del retrato con poca vida.
2. Dejar morir a cada jugador: la barra debe fragmentarse primero; después deben separarse las piezas del marco, el retrato debe pasar a gris y sacudirse, y el sonido debe reproducirse una sola vez con el volumen configurado.
3. Cargar Ki, llegar al máximo y activar poder máximo; revisar brillo, celdas azules, rayos y barra Blast.
4. Encadenar un combo de al menos dos golpes, provocar daño acumulado y generar mensajes de evento; revisar entrada/salida, contorno, degradado y alineación de J1/J2.
5. Repetir en Tag y 5VS5 para revisar retratos, reservas de vida, bandeja de equipo y medidor Tag.
6. Repetir con HUD intercambiado y en las relaciones de aspecto disponibles (4:3 y panorámica).
7. Desactivar **Modo Infinite World** durante el combate y comprobar que se ocultan los elementos nativos y se detiene el audio; reactivarlo y deshabilitar el renderer nativo para confirmar el retorno al Lua.

Anotar cualquier diferencia visual, elemento duplicado, sonido ausente o desincronización. No retirar el fallback Lua hasta completar esta prueba.
