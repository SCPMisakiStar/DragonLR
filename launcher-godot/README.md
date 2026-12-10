# DragonLR Launcher - Godot Edition

Proyecto independiente de launcher para Godot 4.

- Rama: launcher-godot
- Carpeta: launcher-godot/
- Escena principal: Main.tscn
- Script de navegación: scripts/launcher.gd

## Abrir en Godot

1. Descarga o clona la rama launcher-godot.
2. En Godot 4, elige Importar.
3. Selecciona la carpeta launcher-godot, donde está project.godot.
4. Abre Main.tscn para editar visualmente la distribución.
5. Pulsa F6 para ejecutar la escena o F5 para ejecutar el proyecto.

## Estado de esta primera etapa

Ya existe una base navegable para rediseñar la interfaz:

- Inicio y selección de juego.
- Menú principal de Budokai Tenkaichi 3.
- Empezar, Biblioteca y Misc.
- Categorías de Mods.
- Categorías de Opciones con controles de vista previa.
- Avanzado, Info, Debug e Historial.
- Navegación entre pantallas y paneles.

## Lo que todavía no está portado

Esta primera entrega es la conversión de la estructura visual y navegación. No se simulan operaciones que todavía no existen. Quedan pendientes los puentes Android y la conversión de servicios:

- Selector de documentos Android e importación de ISO.
- Extracción nativa de ISO (nativeStartExtraction, nativePollExtraction).
- Persistencia de la biblioteca y carpetas privadas.
- Importación de archivos y carpetas de mods.
- Descarga y verificación de Dragon Environment.
- Lectura/escritura de bt3_settings.txt.
- Diagnósticos, logs y exportación/compartición de registros.
- Apertura de la actividad del juego SDL3 (se añadirá cuando el launcher independiente ya esté estable).

Los controles de Opciones son de demostración: guardan valores en memoria durante la ejecución, pero todavía no cambian la configuración real del juego.

## Decisión de arquitectura

Godot es la aplicación del launcher. El juego DragonLR no se convierte a Godot: se mantiene como aplicación/port separado. La comunicación para iniciar el juego y administrar archivos se añadirá posteriormente mediante un plugin Android de Godot y una integración Android específica.

La escena Main.tscn contiene la estructura visual principal para que puedas ajustar márgenes, tamaños, paneles y distribución desde el editor. Los botones y el contenido dinámico se generan desde scripts/launcher.gd.
