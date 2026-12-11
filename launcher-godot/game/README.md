# DragonLR Game Runtime — Godot (experimental)

El launcher sigue siendo la escena principal y abre este runtime desde **Empezar → Runtime Godot (experimental)**.

## Sistemas integrados en esta etapa

- game_session.gd: fase de ronda, reloj, vida de ambos jugadores y resolución de victoria.
- fighter_controller.gd: movimiento 3D local, orientación hacia el rival y ataque de corto alcance con enfriamiento.
- battle_camera.gd: encuadre dinámico del punto medio y separación de los dos luchadores.
- game_root.gd: composición del escenario temporal, controles, HUD, barras de vida y navegación al launcher.

## Controles provisionales

- Jugador 1: W/A/S/D para moverse y F para atacar.
- Jugador 2: flechas para moverse y K para atacar.
- El botón Nueva ronda reinicia tiempo, vida y posiciones.

## Límites

Es un prototipo funcional de la estructura de combate, no una conversión fiel del juego original. Los personajes siguen siendo cápsulas temporales; el ataque usa distancia simple, sin animación, hitboxes/hurtboxes ni lógica original. Todavía faltan guardia, combos, físicas y estados fieles, IA, escenarios, recursos, audio y menús del juego. El código C original permanece intacto como referencia.
