# DragonLR completo en Godot — plan de migración experimental

Rama exclusiva: `launcher-godot`  
Proyecto Godot: `launcher-godot/project.godot`  
Versión objetivo: Godot 4.8 estable cuando el flujo de CI y exportación la soporte.

## Objetivo

Unificar progresivamente launcher y juego dentro de un único proyecto Godot. El launcher seguirá siendo la puerta de entrada; el juego tendrá escenas, recursos y sistemas propios dentro de la misma aplicación. La rama es experimental y no modifica otras ramas.

## Estado real del repositorio de origen

El árbol de esta rama contiene aproximadamente 1.243 archivos. Hay dos grupos distintos:

- Código original/reconstruido del juego: `src/`, `include/`, `config/`, `asm/` (cuando esté presente en el checkout) y herramientas de reconstrucción.
- Port de escritorio y Android: `port/`, con capas de plataforma, renderer, entrada, audio, instalador y herramientas.
- Launcher Godot: `launcher-godot/`, con escenas, servicios, plugins y puente Android.

El código C del juego no es todavía un juego Godot. Parte de él presupone MIPS/Emotion Engine, VU0/VU1, DMA, registros GS, bibliotecas Sony/CRI, formatos y estructuras dependientes de la consola. La capa de gráficos, entrada, sonido, memoria y sincronización debe traducirse a APIs de Godot o a una extensión nativa compatible.

## Arquitectura objetivo

```
DragonLR Godot
├── Launcher
│   ├── Inicio / Biblioteca / Instalación
│   ├── Mods / Opciones / Controles
│   └── Asistente DragonLR AI
├── Game
│   ├── Boot / Menús / Selección
│   ├── Match / HUD / Cámara
│   ├── Fighters / Animaciones / Hitboxes
│   ├── Stages / Colisiones / Efectos
│   └── Audio / Replays / Configuración
├── Runtime
│   ├── GameSession y estado compartido
│   ├── Adaptadores de plataforma
│   ├── Carga de recursos y guardado
│   └── Interfaz con el motor nativo mientras exista
└── Native bridge (temporal y acotado)
    ├── Núcleo C que pueda reutilizarse
    └── GDExtension / biblioteca nativa según el subsistema
```

El launcher y el juego comparten configuración, perfiles de controles, instalación activa, mods y diagnóstico mediante servicios; no deben duplicar sus propias fuentes de verdad.

## Estrategia de migración

### Fase 0 — Inventario y preservación
- [x] Inspeccionar el árbol completo de la rama y localizar el launcher Godot y las fuentes del juego.
- [x] Identificar el flujo de instalación y la dependencia de datos externos del juego.
- [ ] Inventariar los módulos del motor por responsabilidad y dependencia de hardware.
- [ ] Marcar cada módulo como reutilizable, adaptable, reemplazable o dependiente de recursos externos.

### Fase 1 — Proyecto Godot unificado
- [x] Mantener el launcher como escena principal.
- [x] Crear un punto de entrada experimental separado para el runtime 3D del juego.
- [ ] Conectar navegación launcher → runtime → regreso al launcher.
- [ ] Compartir ajustes, perfiles de entrada, mods y biblioteca entre ambos.
- [ ] Definir pruebas headless de carga de escenas y recursos.

### Fase 2 — Sistemas básicos del juego
Orden propuesto:
1. Estado de partida, flujo de combate y reloj de simulación.
2. Entrada y mapeo de controles (teclado, mando y controles táctiles).
3. Cámara de combate y encuadre de dos luchadores.
4. Escenarios, límites, colisiones y navegación.
5. Personajes, esqueleto, animaciones y estados.
6. Movimiento, ataques, hitboxes/hurtboxes, guardia y detección de impactos.
7. HUD, efectos visuales, sonido y pausas.
8. IA, selección de personajes/escenarios, resultados y repeticiones.

Cada subsistema se valida por separado antes de conectar el siguiente.

### Fase 3 — Reutilización del código C
- No convertir masivamente C a GDScript sin análisis.
- Reutilizar algoritmos independientes de hardware cuando sus tipos, memoria y comportamiento estén claros.
- Para módulos C que deban seguir siendo nativos, definir una interfaz pequeña y estable mediante GDExtension o biblioteca nativa.
- Reemplazar las operaciones GS/DMA/VU y las llamadas Sony/CRI por equivalentes de Godot o implementaciones específicas de plataforma.
- Comparar resultados con pruebas y datos de referencia; no asumir equivalencia por compilar.

### Fase 4 — Recursos y contenido
- El repositorio declara que no contiene los datos del juego: modelos, sonidos, textos y tablas ejecutables se obtienen de una imagen de disco del usuario.
- No añadir ni descargar imágenes de disco, ejecutables comerciales ni recursos protegidos al repositorio.
- El instalador debe trabajar con los archivos que el usuario tenga derecho a utilizar, mantenerlos localmente y permitir que el runtime Godot lea formatos convertidos.
- Crear importadores/conversores y validadores de recursos; documentar formatos y metadatos.

### Fase 5 — Plataformas y validación
- Primero validar el runtime en escritorio.
- Después adaptar renderer, entrada, audio, almacenamiento y carga de recursos a Android.
- Probar exportación Godot, plugins/AAR y ejecución en dispositivo; una compilación CI no equivale a una prueba de juego real.
- Mantener pruebas automatizadas para launcher, escenas de juego, recursos, entrada y ciclos de partida.

## Límites actuales

- El launcher Godot existente es funcional como base, pero no es todavía el juego.
- El port C existente está diseñado alrededor de un runtime SDL/plataforma y no se puede incrustar íntegramente en Godot sin desacoplar su bucle principal, renderer, audio e input.
- El código de reconstrucción necesita datos externos del usuario; no se debe asumir que el repositorio contiene los modelos, escenarios o sonidos.
- La primera escena de juego que se añade es un entorno de integración 3D, no una versión jugable ni una conversión del motor.

## Regla de trabajo

Toda modificación de esta migración se realiza únicamente en `launcher-godot`. Se conserva el código original como referencia hasta que una sustitución Godot esté implementada y validada. No eliminar módulos nativos por el simple hecho de que ya exista una escena Godot equivalente visualmente.
