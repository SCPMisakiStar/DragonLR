# The World (DragonLR)

## Instalación
Copia la carpeta `The_World` dentro de:
`/Android/data/com.dragonlr.bt3/files/gamedata/mods/`

Activa **The World** en F1 > Mods.

## Audio
Coloca el MP3 original dentro de la carpeta `The_World` y renómbralo exactamente:
`za_warudo.mp3`

No lo dividas ni elimines la pausa interna. El mod reproduce el archivo completo.

## Uso
En un combate local de dos luchadores, pulsa **L1 + Círculo**.

1. Al iniciar el MP3, se congela el tiempo.
2. El tiempo permanece congelado durante el primer efecto, la separación de silencio y el segundo efecto.
3. Al terminar por completo el MP3, se reanuda el tiempo.
4. El estado del mod y del motor se restablece para permitir nuevas activaciones durante el mismo combate.

La primera versión está limitada a combates locales de dos luchadores; no se activa en partidas online.

## Nota técnica
La congelación nativa conserva un límite de seguridad de 450 frames para evitar que un fallo o la desactivación del mod deje al rival congelado indefinidamente. El audio debe terminar antes de ese límite.
