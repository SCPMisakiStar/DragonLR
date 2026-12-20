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
