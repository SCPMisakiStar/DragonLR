# DragonLR Game Runtime — Godot (experimental)

El launcher sigue siendo la escena principal y abre este runtime desde **Empezar → Runtime Godot (experimental)**.

## Sistemas integrados

- `game_session.gd`: fases de ronda, reloj, salud, resolución de impactos y hit-stop compartido.
- `fighter_controller.gd`: estados IDLE, MOVING, ATTACKING, GUARDING, STUNNED y KO; movimiento, guardia, impulso, orientación, reacción y retroceso.
- `combat_rules.gd`: parámetros centrales de daño, guardia, aturdimiento, retroceso y hit-stop.
- `attack_data.gd`: datos editables del ataque (startup, active, recovery, daño y geometría).
- `hitbox.gd`: volumen ofensivo Area3D que solo detecta durante la ventana activa y limita cada golpe a un impacto.
- `input_profile.gd`: perfil de controles reasignable y guardado en `user://dragonlr_controls.cfg`.
- `battle_camera.gd`: encuadre dinámico de ambos luchadores.
- `game_root.gd`: composición de la escena temporal, HUD y regreso al launcher.

## Controles provisionales

- Jugador 1: WASD para moverse, F atacar, G guardia y Shift impulso.
- Jugador 2: flechas para moverse, K atacar, L guardia y Num 1 impulso.

El perfil puede modificarse desde código mediante `DragonLRInputProfile.rebind(action, keycode)` y persistirse con `save_to_user_config()`. La interfaz visual para reasignar teclas y el soporte de mandos físicos siguen pendientes.

## Correspondencia con el código original

- Muestreo y configuración de mandos: `src/battle/btl_input.c`, `src/sys/pad.c`, `include/battle/btl_input.h`.
- Estados/acciones: `src/battle/btl_char_action.c`.
- Movimiento: `src/battle/btl_char_move.c`.
- Impactos y reacciones: `src/battle/btl_char_hit.c`.
- Secuencia y reloj de ronda: `src/battle/btl_seq.c`.

La documentación verificada está en `docs/systems/input.md`, `combat.md`, `fighter.md` y `battle.md`. La arquitectura Godot toma esos límites de responsabilidad como guía; no copia estructuras binarias ni dependencias del hardware PS2.

## Límites

Esta es una base experimental, no una conversión fiel del juego original. Los luchadores siguen siendo cápsulas temporales; todavía faltan animaciones, modelos, personajes, escenarios, audio, IA, comandos y combos. La nueva detección usa volúmenes 3D temporales y ventanas startup/active/recovery; aún no reproduce las cajas ni los datos exactos del juego original. El código C permanece intacto como referencia.
