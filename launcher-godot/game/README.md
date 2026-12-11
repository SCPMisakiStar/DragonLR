# DragonLR Game Runtime — Godot (experimental)

Este directorio es el inicio del runtime de juego dentro del mismo proyecto Godot que contiene el launcher.

- Escena de entrada experimental: `scenes/GameRoot.tscn`.
- Script de composición: `scripts/game_root.gd`.
- La escena crea un escenario 3D temporal, cámara y dos marcadores de luchador para validar el renderizado y la composición de combate.

**No es todavía una versión jugable.** No implementa movimiento, ataques, hitboxes, animaciones, IA, escenarios originales ni carga de personajes. Es una base de integración para desarrollar esos sistemas en fases y conectarlos con el launcher.

El motor original en C y el port de escritorio/Android permanecen intactos como referencia. Consulta `docs/FULL_GODOT_PORT_ROADMAP.md` para el plan completo.
