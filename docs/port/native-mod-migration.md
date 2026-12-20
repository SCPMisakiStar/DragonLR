# Migración nativa de los mods Infinite World

## Objetivo

Trasladar a C/C++ las funciones de presentación de los mods incluidos en
`port/examples/mods`, sin cambiar las reglas del combate ni eliminar el sistema
Lua general de DragonLR. Los recursos gráficos y de audio se conservarán como
archivos de datos y se cargarán mediante los sistemas nativos del port.

La rama de trabajo es `las-empanadas`, creada sobre el mismo commit que
`Alxcs-glow-experiment` (`836508fca88a78b78021770212d4e2dfe8af3111`).

## Inventario del repositorio

| Mod Lua | Funcionalidad que debe migrarse | Código nativo relacionado |
|---|---|---|
| `HUD_Infinite_World/mod.lua` | HUD metálico, retratos, vida, Ki, blast, estados, equipo, emblema/temporizador, combos, animaciones y efectos | `port/src/fight_panels.c`, `port/src/gs/fight_panels.h`, `port/src/gs/modern_hud_ui.cpp`, `modern_hud_layout.h`, `modern_hud_art.h`, `mods_ui.cpp` |
| `camara_2d_eventos/Camara 2D eventos config.lua` | Cámara lateral compartida, separación/unión de vistas, cámara individual en split-screen, encuadre, suavidad, colisión y excepciones de eventos/agarres | `port/src/mods_game.c`, `port/src/gs/mods.c`, `port/src/gs/mods.h`, `port/src/gs/mods_ui.cpp`, `src/battle/btl_cam.c` |
| `infinite_world_announcement/mod.lua` | Avisos de técnicas y transformaciones, temporización, animación, espejo por jugador y paneles con nueve cortes | `port/src/fight_panels.c`, `port/src/gs/fight_panels.h`, `port/src/gs/mods_ui.cpp` |
| `technique_banner/mod.lua` | Panel con la lista de técnicas disponibles por jugador, categorías, botones y disponibilidad | `FpState.side[].moves`, `port/src/gs/mods_ui.cpp`, `port/src/gs/ui.cpp` |

### Recursos ya presentes en el repositorio

`port/examples/mods/infinite_world_announcement/` contiene:

- `black_panel.png`
- `capsules.png`
- `gold_ribbon.png`

Estos archivos son recursos de imagen, no código Lua. En la primera migración
se conservaron sus bytes PNG y se embebieron en
`port/src/gs/infinite_world_announcement_art.h`, para que el módulo nativo no
dependa de rutas externas ni de la carpeta de mods.


### Recursos adicionales recibidos

El ZIP `Infinite World Mods.zip` se comparó con los scripts y recursos de la rama. Los tres scripts Lua y los tres PNG de anuncios coinciden byte a byte con los que ya estaban en el repositorio. El único recurso nuevo era `Infinite World HUD/explosion.wav` (PCM mono, 44,1 kHz, 16 bits, aproximadamente 1,9 s). Se incorporó una versión MP3 mono de baja tasa, derivada de ese WAV, en `port/examples/mods/HUD_Infinite_World/explosion.mp3` para reducir el tamaño del recurso sin añadir dependencias. El renderer nativo solicita la reproducción al hilo de mods y el mezclador SDL/miniaudio la ejecuta fuera del hilo de renderizado.

**Instalación del recurso para la prueba:** copiar `port/examples/mods/HUD_Infinite_World/explosion.mp3` a `mods/HUD_Infinite_World/explosion.mp3` junto a `mod.lua`, o a la carpeta equivalente indicada por `BT3_MODS`. La carpeta debe llamarse exactamente `HUD_Infinite_World`. Los retratos se obtienen de los recursos del propio juego.

### Infraestructura nativa existente

- `fight_panels.c` ya captura en el hilo del juego una copia consistente de
  los datos de ambos luchadores. `FpState` incluye vida, Ki, blast, miembros,
  transformaciones, fusiones, nombres/costes de movimientos y secuencias de
  acciones.
- `modern_hud_ui.cpp` ya implementa un HUD nativo independiente. Es una base
  reutilizable para dibujo, fuentes, retratos, texturas y animación, pero no se
  debe asumir que ya reproduce el diseño Infinite World.
- `skill_panel_ui.cpp` ya dibuja un panel nativo de habilidades que se activa
  mediante controles del juego. Es distinto del cartel informativo permanente
  de `technique_banner`, que ahora tiene su propia implementación nativa en
  `mods_ui.cpp`.
- `mods_game.c` contiene la cámara nativa Remaster y el punto de entrada
  `Port_ModsCamera`. También incorpora el reemplazo nativo de la cámara 2D:
  reutiliza los snapshots del juego, conserva el encuadre compartido/individual,
  la histéresis de split-screen y los ajustes de cinemáticas y agarres.
- `btl_cam.c` ya consume el zoom, la colisión y la solicitud de split-screen
  del port. La cámara 2D debe integrarse en este flujo y seguir modificando
  únicamente la vista renderizada, no la cámara de control ni el estado del
  combate.
- `ui.cpp` determina el orden de dibujo: HUD nativo, panel de habilidades y,
  actualmente, dibujo de mods Lua.

## Progreso de implementación

### Primer módulo: anuncio de técnicas y transformaciones

**Estado:** Implementado en código fuente. La compilación Android que incluye este módulo y el cartel de técnicas disponibles terminó correctamente.

Se añadió una primera implementación nativa de `infinite_world_announcement/mod.lua`:

- `port/src/gs/mods_ui.cpp`: detección de eventos mediante `FpState.moveSeq`, lectura de nombre/tipo/coste desde `FpSide`, estado independiente por jugador, duración, pausas cuando el HUD del juego no está visible, fundidos, espejo y dibujo nine-slice.
- `port/src/gs/infinite_world_announcement_art.h`: los tres PNG que ya estaban en el repositorio (`black_panel.png`, `gold_ribbon.png`, `capsules.png`) se incorporaron como datos embebidos. El módulo nativo no necesita leer esos archivos desde la carpeta de mods ni cargarlos desde Lua.
- `port/src/gs/ui.cpp`: conexión al ciclo de actualización, precarga de tamaños de fuente y renderizado.
- `port/src/gs/mods.c`: el bit de ocultación de la etiqueta nativa de técnica (256) también se activa cuando está habilitado el anuncio nativo.

La opción se controla desde **F1 > Mods > Modo Infinite World**. El interruptor maestro `iw_mode_on` habilita o deshabilita los módulos nativos Infinite World; los interruptores de anuncios, cartel de técnicas y cámara 2D conservan sus valores individuales. Los callbacks de los tres scripts ya migrados (`camara_2d_eventos`, `infinite_world_announcement` y `technique_banner`) se omiten siempre: el interruptor maestro es la única vía para activar sus reemplazos nativos, evitando que reaparezcan al apagar el modo.

La implementación sólo lee el snapshot de combate; no modifica memoria del juego, acciones, daño ni reglas de combate.


### Segundo módulo: cartel de técnicas disponibles

**Estado:** Implementado en código fuente y compilado correctamente en la verificación Android.

Se migró `technique_banner/mod.lua` a `mods_ui.cpp`:

- Lee los cinco espacios de movimientos de cada luchador desde `FpState`.
- Conserva las categorías `HAB`, `ESP` y `ULT`, sus símbolos de botón y los colores por tipo.
- Calcula la disponibilidad con el Blast para habilidades y el Ki para técnicas/ultimate.
- Dibuja paneles independientes en las esquinas inferiores, con alineación espejada para J2.
- Ajusta el tamaño del texto a la anchura del panel y mantiene el recorte dentro de la imagen del juego.

La opción **Activar cartel de técnicas disponibles** se configura por separado en F1 > Mods y está desactivada por defecto. Si se activa, hay que desactivar el mod Lua `technique_banner` para no duplicar el panel. No sustituye ni modifica el panel de habilidades nativo `SkillPanel`; son dos interfaces con disparadores y propósitos diferentes.


### Tercer módulo: cámara 2D Infinite World

**Estado:** Implementado en código fuente. La compilación Android del commit con el algoritmo nativo pasó; los últimos ajustes de omisión de callbacks Lua y su indicación en la UI esperan la siguiente compilación. La verificación visual sigue pendiente.

Se trasladó el algoritmo de `camara_2d_eventos` a `port/src/mods_game.c`:

- Seguimiento lateral compartido y cámara individual cuando se activa split-screen.
- Selección de orientación libre/J1 izquierda/J1 derecha, inversión y corrección por obstáculos.
- Encuadre horizontal y vertical, distancia mínima/máxima, suavidad y zoom.
- Umbrales separados para dividir y volver a unir la pantalla, con orientación izquierda/derecha coherente.
- Excepciones configurables para cinemáticas y agarres, identificando las acciones desde el snapshot `FpState`.
- Split-screen desactivado durante sesiones online, igual que en el script original.

La cámara se aplica como última capa sobre la pose de presentación. No escribe posiciones de luchadores ni altera controles, daño o simulación. Cuando la opción nativa está activa, el host omite los callbacks del script Lua `camara_2d_eventos`; otros mods de cámara siguen pudiendo ejecutarse antes de la capa nativa. Mientras está activa, la cámara nativa controla la solicitud de split-screen.

La opción **Activar cámara 2D (nativa)** está dentro de F1 > Mods > Modo Infinite World. El interruptor maestro debe estar activo para aplicar la cámara; sus ajustes nativos son independientes de los guardados por la configuración Lua original.

### Cuarto módulo: HUD Infinite World (renderer nativo experimental)

**Estado:** renderer C++ integrado y ampliado; la paridad visual/funcional con Lua y la validación dentro del juego siguen pendientes.

El archivo `port/src/gs/infinite_world_hud_ui.cpp` se conecta al ciclo de dibujo de `ui.cpp` y trabaja sobre el snapshot `FpState`, sin leer memoria del juego desde el hilo de renderizado. Incluye:

- Marco metálico con degradado, placas separadas y ventana de retrato; usa `FightPanels_Art` y `ModsUi_PortraitFace`.
- Barra de vida trapezoidal, siete reservas, dirección de vaciado, rastro de daño y explosión segmentada de la barra al morir.
- Celdas inclinadas de Ki, rastro de consumo, brillo de carga y pulso de Ki completo; barra Blast y rayos eléctricos.
- Retrato con pulso rojo a poca vida y banda gris/sacudida al morir.
- Explosión posterior del marco con piezas individuales, desplazamiento, rotación, temporización y chispas.
- Emblema central con temporizador/infinito y ajuste vertical.
- Modificadores de estado con celdas inclinadas y flechas direccionales, bandeja de equipo, medidor Tag, retratos de miembros, contador de golpes/daño y mensajes de eventos con contorno, degradado y ligera inclinación tipográfica.
- Máscara nativa de medidores, temporizador y combo del HUD original, y exclusión mutua con Modern HUD.

El audio se solicita desde el renderer, pero se inicia y administra en `Mods_Tick`, no en el hilo gráfico. Se reutiliza SDL/miniaudio, con control de volumen y limpieza al desactivar el modo. La ruta esperada en ejecución es `mods/HUD_Infinite_World/explosion.wav`. El ZIP original entregado contiene ese WAV, pero el binario no está versionado en `port/examples/mods/HUD_Infinite_World/`; para probar el sonido hay que copiarlo junto a `mod.lua` en la carpeta de mods de ejecución.

En **F1 > Mods > Modo Infinite World > HUD Infinite World** están los controles de opacidad, posición, temporizador, retratos, zoom, dirección de vaciado, rastro, sonido/volumen, combo, rayos, modificadores y equipo. El renderer nativo sigue desactivado por defecto. Al activarlo, se omite el callback Lua `HUD_Infinite_World`; al desactivarlo se recupera el renderer Lua. El interruptor maestro `Modo Infinite World` continúa siendo la autoridad para habilitar el conjunto.

**Pendiente para paridad:** comparación exacta de geometría, colores y acabado con el Lua; ajuste fino de la sincronización de combos/eventos y comparación en pantalla de ambos lados, modos de equipo y resoluciones. El Lua se conserva como fallback hasta completar estas comprobaciones.

### Verificación pendiente

- La compilación Android del commit que incluye anuncios y cartel de técnicas terminó correctamente.
- La compilación Android del commit que incluye el algoritmo nativo de cámara 2D también terminó correctamente; una pequeña revisión posterior de callbacks y UI está pendiente de rebuild.
- La compilación Android de la revisión del HUD con fragmentación de vida, retrato gris/sacudida, audio y tipografía de combo está en ejecución; el resultado debe confirmarse antes de probar el APK.
- Todavía no se ha realizado una prueba visual dentro del juego ni en un dispositivo Android.
- Falta comparar el resultado visual con el script original en ambos lados de pantalla, distintos nombres, transformaciones, HUD oculto y cambios de resolución.
- El archivo Lua original permanece intacto como referencia y opción de reversión.
- El HUD Infinite World tiene un renderer C++ experimental ampliado; el audio y los efectos principales de muerte ya están integrados. Faltan paridad visual/funcional y pruebas en dispositivo. El Lua completo sigue disponible como fallback.

## Orden de implementación

1. **Consolidar los datos y contratos nativos.** Reutilizar `FpState` y
   `ModsGame`; agregar campos o lecturas sólo cuando una función concreta lo
   requiera. Mantener el acceso a memoria del juego en el hilo correcto.
2. **Anuncios y cartel de técnicas.** Ambos ya tienen reemplazos nativos en
   código fuente. Falta completar su verificación visual y de compilación final.
3. **Cámara 2D.** El reemplazo nativo está implementado en código fuente y ahora depende del interruptor maestro; falta
   recompilar los últimos cambios y verificar el comportamiento dentro del juego.
4. **Completar HUD Infinite World.** El renderer C++ ya incluye animaciones de
   muerte, explosiones, rayos, audio y combo con tipografía mejorada. Falta
   ajustar el degradado/lean del texto, temporizaciones finas y validar el
   resultado visual antes de convertirlo en reemplazo predeterminado.
5. **Integrar y verificar recursos adicionales.** Incorporar los archivos que
   se entreguen fuera del repositorio, comprobar rutas, formatos, dimensiones,
   licencias y carga en Android.
6. **Desacoplar los mods Lua migrados.** Sólo después de verificar cada
   reemplazo se dejará de requerir su script. El runtime Lua general seguirá
   disponible para los demás mods, salvo decisión posterior.

## Restricciones de compatibilidad

- No alterar el estado de combate, los controles, la lógica de daño ni la
  simulación de red para conseguir efectos visuales.
- Mantener la cámara original en los casos en que las opciones de eventos
  cinemáticos o agarres lo indiquen.
- Mantener activación y ajustes configurables para cada módulo. El interruptor maestro `iw_mode_on` permite desactivar el conjunto sin borrar las preferencias individuales.
- No eliminar ni reemplazar los mods Lua originales hasta que el equivalente
  nativo esté integrado y comprobado.
- Verificar compilación Android y, cuando corresponda, los demás objetivos
  soportados antes de dar una migración por terminada.

## Estado actual

Se añadieron reemplazos nativos para anuncios y cartel de técnicas, y la cámara 2D nativa está integrada. El interruptor maestro **Modo Infinite World** ya gobierna los anuncios, el cartel de técnicas y la cámara; los callbacks Lua equivalentes se omiten mientras su reemplazo nativo está activo. Los scripts originales siguen en el repositorio. La migración del HUD ya tiene renderer C++ experimental, efectos de muerte y audio nativo integrado. La paridad visual y las pruebas dentro del juego siguen pendientes.
