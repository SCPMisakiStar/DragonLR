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
3. Antes de la reanudación automática, puedes volver a pulsar **L1 + Círculo** para iniciar inmediatamente el audio de desactivación.
4. Si no haces esa pulsación, `Desactivacion.mp3` comienza con el tiempo original: su final coincide con los 10 segundos posteriores al final de la activación.
5. El tiempo se reanuda cuando termina el audio de desactivación, tanto en el caso manual como en el automático.
6. El estado del mod y del motor se restablece para permitir nuevas activaciones durante el mismo combate.

Durante la congelación también se pausa la música general y se silencian los efectos del jugador 2. Al reanudar, se vuelve a solicitar la reacción correspondiente al último golpe recibido por el luchador congelado, tanto si ocurrió antes de activar Za Warudo como durante el tiempo detenido. Se registra el tipo de reacción del daño, incluso si el sonido original estaba silenciado o en enfriamiento. Al reanudar, se reproduce forzando únicamente ese tipo de reacción por encima de su enfriamiento normal; no se reutiliza un sonido de ataque. Los golpes absorbidos por armadura se registran como reacción básica.

La primera versión está limitada a combates locales de dos luchadores; no se activa en partidas online.

## Nota técnica
El límite de seguridad nativo es de 900 frames (aproximadamente 15 segundos a 60 FPS), para que el tiempo no quede detenido indefinidamente si el mod o uno de los audios falla.
