# The World (DragonLR)

## Instalación
Copia la carpeta `The_World` dentro de:
`/Android/data/com.dragonlr.bt3/files/gamedata/mods/`

Activa **The World** en F1 > Mods.

## Audio
Coloca estos dos archivos dentro de la carpeta `The_World`, respetando exactamente sus nombres:

- `Activacion.mp3`
- `Desactivacion.mp3`

## Uso
En un combate local de dos luchadores, pulsa **L1 + Círculo**.

1. El tiempo se detiene inmediatamente y comienza `Activacion.mp3`.
2. Cuando termina el audio de activación, transcurren 10 segundos más con el tiempo detenido.
3. El audio `Desactivacion.mp3` comienza 8.163 segundos después de terminar la activación.
4. La desactivación dura 1.837 segundos; al terminar, se reanuda el tiempo exactamente 10 segundos después del final de la activación.
5. El estado del mod y del motor se restablece para permitir nuevas activaciones durante el mismo combate.

La primera versión está limitada a combates locales de dos luchadores; no se activa en partidas online.

## Nota técnica
El límite de seguridad nativo es de 900 frames (aproximadamente 15 segundos a 60 FPS), para que el tiempo no quede detenido indefinidamente si el mod o uno de los audios falla.
