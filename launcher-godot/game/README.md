# DragonLR Game Runtime — Godot (experimental)

El launcher sigue siendo la escena principal y abre este runtime desde **Empezar → Runtime Godot (experimental)**.

## Sistemas integrados

- `game_session.gd`: fases de ronda, reloj, salud, resolución de impactos y hit-stop compartido.
- `fighter_controller.gd`: movimiento, guardia, impulso, estados del luchador y cadena de ataques.
- `fighter_animation_driver.gd`: `AnimationPlayer` con clips procedurales para idle, caminar, impulso, guardia, startup/active/recovery, impacto, retroceso y KO. Su objetivo es servir de puente temporal hasta integrar modelos y animaciones reales.
- `hurtbox.gd`: volumen defensivo persistente por luchador, independiente de la cápsula física.
- `hitbox.gd`: volumen ofensivo temporal que detecta hurtboxes durante la ventana activa y limita cada ataque a un impacto.
- `attack_data.gd`: datos editables por movimiento: nombre, startup, active, recovery, daño, ventana de combo y geometría.
- `combat_rules.gd`: parámetros centrales de guardia, aturdimiento, retroceso y hit-stop.
- `input_profile.gd`: perfil de controles guardado en `user://dragonlr_controls.cfg`.
- `battle_camera.gd`: encuadre dinámico de ambos luchadores.
- `game_root.gd`: composición de la escena temporal, HUD y regreso al launcher.

## Cadena de ataques provisional

Manteniendo pulsaciones separadas del botón de ataque, el jugador puede encadenar tres movimientos:
1. **Jab**: rápido y de daño bajo.
2. **Cross**: segundo golpe con mayor preparación y daño.
3. **Finisher**: remate más lento y potente.

La siguiente pulsación se almacena durante startup/active o durante la ventana final de recovery. Los tres movimientos se crean como recursos editables y pueden reemplazarse por recursos propios desde el Inspector. La cadena es una base técnica, todavía no reproduce los comandos ni las rutas de combo exactas del juego original.

## Controles provisionales

- Jugador 1: WASD para moverse, F atacar, G guardia y Shift impulso.
- Jugador 2: flechas para moverse, K atacar, L guardia y Num 1 impulso.

El perfil puede modificarse desde código mediante `DragonLRInputProfile.rebind(action, keycode)` y persistirse con `save_to_user_config()`. La interfaz visual para reasignar teclas y el soporte completo de mandos físicos siguen pendientes.

## Correspondencia con el código original

- Muestreo y configuración de mandos: `src/battle/btl_input.c`, `src/sys/pad.c`, `include/battle/btl_input.h`.
- Estados/acciones: `src/battle/btl_char_action.c`.
- Movimiento: `src/battle/btl_char_move.c`.
- Impactos y reacciones: `src/battle/btl_char_hit.c`.
- Secuencia y reloj de ronda: `src/battle/btl_seq.c`.

La documentación verificada está en `docs/systems/input.md`, `combat.md`, `fighter.md` y `battle.md`. La arquitectura Godot toma esos límites de responsabilidad como guía; no copia estructuras binarias ni dependencias del hardware PS2.

## Límites

Esta es una base experimental, no una conversión fiel del juego original. Los luchadores siguen siendo cápsulas temporales y las animaciones actuales son procedurales de prueba, no animaciones oficiales. Todavía faltan modelos, personajes, escenarios, audio, IA, comandos, balance y pruebas de combate completas. Las hitboxes/hurtboxes son volúmenes 3D provisionales; no reproducen los datos exactos del juego original. El código C permanece intacto como referencia.
