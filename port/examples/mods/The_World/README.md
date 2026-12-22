# The World (DragonLR)

## Instalación
Copia la carpeta `The_World` dentro de:
`/Android/data/com.dragonlr.bt3/files/gamedata/mods/`

Activa **The World** en F1 > Mods.

## Uso
En un combate local de dos luchadores, pulsa **L1 + Círculo**.

1. Reproduce `activation.wav`.
2. Al terminar ese sonido, congela al rival durante 10 segundos.
3. Reproduce `resume.wav` mientras el rival sigue congelado.
4. Al terminar el sonido, reanuda el tiempo.

El motor conserva la reacción del último impacto registrado durante el Time Stop. La primera versión está limitada a combates locales de dos luchadores; no se activa en partidas online.

## Archivos de audio
Los dos WAV se extrajeron del MP3 original proporcionado:
- `activation.wav`: efecto de activación.
- `resume.wav`: efecto de reanudación.

## Nota técnica
La congelación nativa solo puede iniciarse y detenerse mediante las funciones que expone el mod Lua. El motor mantiene un límite de seguridad para evitar que un fallo o la desactivación del mod deje al rival congelado indefinidamente.
