# DragonLR Game Runtime — Godot (experimental)

El launcher sigue siendo la escena principal y abre este runtime desde **Empezar → Runtime Godot (experimental)**.

## Sistemas integrados

- `game_session.gd`: fases de ronda, reloj, salud, impactos y pausa breve compartida al conectar un golpe.
- `fighter_controller.gd`: estados IDLE, MOVING, ATTACKING, GUARDING, STUNNED y KO; movimiento, guardia, impulso, orientación, reacción y retroceso.
- `combat_rules.gd`: parámetros centralizados de daño, alcance, recuperación, guardia, aturdimiento, retroceso y hit-stop.
- `input_profile.gd`: perfil de controles reasignable y guardado en `user://dragonlr_controls.cfg`.
- `battle_camera.gd`: encuadre dinámico de ambos luchadores.
- `game_root.gd`: composición de la escena temporal, HUD y regreso al launcher.

## Controles provisionales

- Jugador 1: WASD para moverse, F atacar, G guardia y Shift impulso.
- Jugador 2: flechas para moverse, K atacar, L guardia y Num 1 impulso.

El perfil puede modificarse desde código mediante `DragonLRInputProfile.rebind(action, keycode)` y persistirse con `save_to_user_config()`. La interfaz visual para reasignar teclas y el soporte de mandos físicos se implementarán en la siguiente etapa.

## Correspondencia con el código original

- Muestreo y configuración de mandos: `src/battle/btl_input.c`, `src/sys/pad.c`, `include/battle/btl_input.h`.
- Estados/acciones: `src/battle/btl_char_action.c`.
- Movimiento: `src/battle/btl_char_move.c`.
- Impactos y reacciones: `src/battle/btl_char_hit.c`.
- Secuencia y reloj de ronda: `src/battle/btl_seq.c`.

La documentación verificada está en `docs/systems/input.md`, `combat.md`, `fighter.md` y `battle.md`. La arquitectura Godot toma esos límites de responsabilidad como guía; no copia estructuras binarias ni dependencias del hardware PS2.

## Límites

Es una base de combate experimental, no una conversión fiel del juego original. Los luchadores siguen siendo cápsulas temporales; todavía no se han integrado los datos originales de ataques, animaciones, modelos, personajes, escenarios, audio, IA ni el sistema completo de comandos y combos. La detección de impacto es provisional y usa distancia más orientación, no los volúmenes de colisión originales. El código C permanece intacto como referencia.
