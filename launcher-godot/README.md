# DragonLR Launcher — Godot 4

Rama de trabajo: `launcher-godot`.

Este proyecto es la migración del launcher real de DragonLR, no un producto de demostración separado. La interfaz preliminar que ya estaba en esta carpeta todavía no reemplaza las funciones reales; se está convirtiendo por etapas para que Godot sea la capa visual editable y las operaciones sigan usando los sistemas existentes del proyecto.

## Fuentes reales que deben conservarse

- **PC:** `port/setup/setup.cpp` y `install.py` (asistente de instalación, selección/validación de ISO, extracción, preparación, compilación y autotest).
- **Android:** `port/android/app/src/main/java/com/dragonlr/bt3/LauncherActivity.java` y `port/setup/native.cpp` (biblioteca, mods, preferencias, extracción nativa, diagnóstico y apertura del juego).
- **Juego:** el port nativo permanece separado; Godot no reemplaza el motor de DragonLR.

## Capas conectadas

Consulta [docs/launcher_godot_layers.md](../docs/launcher_godot_layers.md) para el mapa de arquitectura, inventario funcional y estado de migración.

1. Presentación: escenas editables en Godot.
2. Componentes: controles reutilizables de `components/`.
3. Navegación/estado: Autoload `LauncherKernel`.
4. Casos de uso: operaciones reales del launcher, migradas gradualmente.
5. Adaptadores: procesos PC y puente nativo Android.
6. Sistemas reales: instalador, extractor, biblioteca, archivos y juego.

## Contratos comunes implementados

- `scripts/core/launcher_kernel.gd`: estado de navegación, registro/enrutamiento de acciones y señales de progreso/resultado.
- `scripts/platform/platform_capabilities.gd`: detección de plataforma y declaración explícita de puentes disponibles.
- `scripts/launcher.gd`: publica cada cambio de pantalla y estado en `LauncherKernel`.

Los puentes Android todavía informan que no están disponibles: se activarán únicamente cuando el plugin Godot ↔ Android esté implementado y probado.

## Abrir el proyecto

1. Descarga la rama `launcher-godot`.
2. En Godot 4.3 o superior, importa la carpeta `launcher-godot/`.
3. Selecciona su archivo `project.godot`.
4. Abre el proyecto y ejecuta con F6/F5.

## Estado real

Esta entrega establece la arquitectura conectada y documenta las funciones originales que deben preservarse. **Todavía no es el port completo**: faltan migrar los casos de uso, implementar el adaptador del instalador PC y el plugin Android, conectar almacenamiento persistente y validar las acciones en dispositivos/plataformas reales.

No se han modificado `main`, `Optimization`, ni el motor del juego.


## Instalador PC conectado

La pantalla `screens/InstallWizard.tscn` utiliza `scripts/services/pc_installer_service.gd` y el Autoload `PCInstallerService`.

- Selección de ISO USA y de ISO europea opcional.
- Comprobación real de requisitos mediante `install.py --check --machine`.
- Ejecución real de `install.py --machine --iso ...`.
- Progreso basado en el protocolo `@step`, `@note`, `@ok`, `@skip`, `@missing`, `@stopped` y `@done` del instalador original.
- Cancelación del proceso y apertura de `install.log`.
- La opción de rehacer pasos pasa `--force` al instalador original.

Se añadió a `install.py` el argumento opcional `--event-log` para que Godot lea los mismos eventos sin bloquear la interfaz. Sin ese argumento, el comportamiento normal del instalador permanece igual.

**Límite de plataforma:** el instalador PC admite Linux y macOS (Apple Silicon); no admite Windows ni Android. Android requiere su flujo nativo de instalación/extracción, que es la siguiente migración.
