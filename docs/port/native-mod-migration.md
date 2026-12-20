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
| `camara_2d_eventos/Camara 2D eventos config.lua` | Cámara lateral compartida, separación/unión de vistas, cámara individual en split-screen, encuadre, suavidad, colisión y excepciones de eventos/agarres | `port/src/mods_game.c`, `src/battle/btl_cam.c`, `port/src/gs/mods.h` |
| `infinite_world_announcement/mod.lua` | Avisos de técnicas y transformaciones, temporización, animación, espejo por jugador y paneles con nueve cortes | `port/src/fight_panels.c`, `port/src/gs/fight_panels.h`, `port/src/gs/mods_ui.cpp` |
| `technique_banner/mod.lua` | Panel con la lista de técnicas disponibles por jugador | `FpState.side[].moves`, `port/src/gs/skill_panel_ui.cpp`, `port/src/gs/ui.cpp` |

### Recursos ya presentes en el repositorio

`port/examples/mods/infinite_world_announcement/` contiene:

- `black_panel.png`
- `capsules.png`
- `gold_ribbon.png`

Estos archivos son recursos de imagen, no código Lua. Se conservarán y se
integrarán al cargador/renderizador nativo; no se convertirán artificialmente a
código fuente.

### Infraestructura nativa existente

- `fight_panels.c` ya captura en el hilo del juego una copia consistente de
  los datos de ambos luchadores. `FpState` incluye vida, Ki, blast, miembros,
  transformaciones, fusiones, nombres/costes de movimientos y secuencias de
  acciones.
- `modern_hud_ui.cpp` ya implementa un HUD nativo independiente. Es una base
  reutilizable para dibujo, fuentes, retratos, texturas y animación, pero no se
  debe asumir que ya reproduce el diseño Infinite World.
- `skill_panel_ui.cpp` ya dibuja un panel nativo de habilidades. Antes de
  implementar otro panel se compararán sus datos, activación y diseño con
  `technique_banner` para evitar duplicar sistemas.
- `mods_game.c` ya contiene una cámara nativa Remaster y el punto de entrada
  `Port_ModsCamera`. También prepara la cámara que actualmente recibe el hook
  Lua.
- `btl_cam.c` ya consume el zoom, la colisión y la solicitud de split-screen
  del port. La cámara 2D debe integrarse en este flujo y seguir modificando
  únicamente la vista renderizada, no la cámara de control ni el estado del
  combate.
- `ui.cpp` determina el orden de dibujo: HUD nativo, panel de habilidades y,
  actualmente, dibujo de mods Lua.

## Orden de implementación

1. **Consolidar los datos y contratos nativos.** Reutilizar `FpState` y
   `ModsGame`; agregar campos o lecturas sólo cuando una función concreta lo
   requiera. Mantener el acceso a memoria del juego en el hilo correcto.
2. **Migrar anuncios y cartel de técnicas.** Son funciones acotadas y permiten
   validar la lectura de movimientos, los recursos PNG, las fuentes, la
   animación y el orden de renderizado.
3. **Migrar la cámara 2D.** Trasladar el algoritmo de encuadre y split-screen
   al flujo nativo de cámara, conservando los umbrales y opciones configurables.
4. **Migrar HUD Infinite World.** Reutilizar las primitivas de dibujo y las
   lecturas existentes; portar sus subsistemas por separado y comparar sus
   resultados visuales.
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
- Mantener activación y ajustes configurables para cada módulo.
- No eliminar ni reemplazar los mods Lua originales hasta que el equivalente
  nativo esté integrado y comprobado.
- Verificar compilación Android y, cuando corresponda, los demás objetivos
  soportados antes de dar una migración por terminada.

## Estado inicial

Esta primera revisión es de inventario y arquitectura. No se ha modificado
todavía el comportamiento del juego ni se han retirado scripts o recursos.
