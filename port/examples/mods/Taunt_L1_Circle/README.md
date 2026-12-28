# Taunt L1 + Círculo

## Instalación
Copia la carpeta `Taunt_L1_Circle` dentro de:

`/Android/data/com.dragonlr.bt3/files/gamedata/mods/`

Después activa **Taunt L1 + Circle** desde el menú F1 > Mods.

## Uso
Durante un combate local de dos luchadores, pulsa **L1 + Círculo** para ejecutar el Taunt nativo del personaje.

El Taunt se solicita una sola vez por pulsación; debes soltar la combinación antes de volver a activarlo.

## Requisitos
Requiere una versión del motor que exponga las funciones Lua `bt3.the_world_pressed()` y `bt3.the_world_taunt(side)` (incluidas en DragonLR APK 2360).

No necesita archivos de audio ni una APK adicional si ya tienes la versión 2360 o posterior con estas funciones.

**Importante:** desactiva el mod **The World** mientras uses este mod. Ambos leen la misma combinación L1 + Círculo y comparten el detector de pulsación.
