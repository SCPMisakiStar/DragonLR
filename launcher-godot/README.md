# DragonLR Launcher — Godot 4

Rama de trabajo: `launcher-godot`.

Este proyecto es la migración del launcher real de DragonLR. No es una segunda aplicación de demostración: Godot será la interfaz editable que reemplazará progresivamente las pantallas originales, conectándose a las funciones y servicios existentes del proyecto.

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

El adaptador Android y el plugin v2 ya tienen código fuente. La biblioteca SDL se prepara como AAR para que Godot pueda iniciar GameActivity sin reemplazar el motor nativo.

## Abrir el proyecto

1. Descarga la rama `launcher-godot`.
2. En Godot 4.3 o superior, importa la carpeta `launcher-godot/`.
3. Selecciona su archivo `project.godot`.
4. Abre el proyecto y ejecuta con F6/F5.

## Estado real

La rama ya conecta el instalador PC original, la detección/lanzamiento del juego en escritorio, la gestión de Mods Lua y archivos administrados, y los ajustes persistentes reconocidos por el motor. **Todavía no es el port completo**: el código fuente del plugin Android y del AAR SDL está añadido; la biblioteca, la instalación seleccionada, el inicio de GameActivity y la sincronización visual de controles están conectados en el adaptador. Falta compilar e integrar ambos AAR en un APK Godot y validar el flujo en dispositivo. También faltan SAF, importación de ISO, extracción JNI desde Godot y gestión completa de mods/ajustes Android.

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


## Biblioteca, mods y ajustes de escritorio conectados

El Autoload LauncherRuntimeService registra acciones en LauncherKernel y trabaja con las rutas reales de la instalación de escritorio:

- **Biblioteca:** detecta el lanzador generado por install.py (play.sh o ejecutable) y permite iniciar el juego o abrir su carpeta.
- **Mods Lua:** lee mods/*/mod.lua, conserva los estados en bt3_mods.txt, y permite activar, desactivar, importar o eliminar mods.
- **Contenido administrado:** permite importar archivos/carpetas y activar, desactivar o eliminar archivos en las carpetas de reemplazos, escenarios, canciones, personajes y extras.
- **Ajustes:** lee y escribe bt3_settings.txt de forma temporal + reemplazo, preservando las demás claves. Incluye pantalla, efectos, sonido, rendimiento e interfaz para las claves que el motor ya reconoce.
- **Diagnóstico:** informa plataforma, raíz detectada, estado de instalación y permite abrir install.log.

Los ajustes guardados en bt3_settings.txt se aplican de acuerdo con el motor: algunos en el siguiente inicio. Los cambios de mods se hacen en el sistema de archivos y requieren las rutas/formatos que el port ya admite.

**Límite Android:** estas operaciones de escritorio no se presentan como sustituto de la biblioteca Android. La actividad original utiliza SharedPreferences, getExternalFilesDir, el selector SAF y el extractor JNI. El puente ya consulta la biblioteca y la instalación seleccionada, comprueba el marcador de extracción y puede iniciar GameActivity cuando ambos AAR estén integrados. SAF, extracción JNI desde Godot y gestión completa de mods/ajustes Android siguen pendientes.

## Editor visual de controles — contrato Android (en progreso)

El editor ya no permite cambiar las asignaciones SDL ni crear botones con acciones inventadas. Trabaja con los identificadores nativos que ya utiliza `TouchControls.java`: cruceta, sticks, botones frontales, L1/L2/R1/R2, L3/R3, SELECT y START. Permite crear perfiles visuales, mover y redimensionar esos controles y cambiar colores, transparencia, borde y forma.

La exportación genera `user://controller_theme.json` con formato `dragonlr-controller-theme` versión 2. Incluye tema y posiciones normalizadas vinculadas a los IDs nativos existentes. En Android, `TouchControls.java` ya puede leer ese formato desde `getFilesDir()/controller_theme.json` y aplicar solamente posición/tamaño/estilo; las asignaciones SDL siguen fijas en Java. Si no existe el archivo privado, conserva el tema predeterminado empaquetado.

**Importante:** el código del puente escribe el JSON en getFilesDir() y TouchControls.java lo lee al iniciar el juego. La sincronización solo funcionará en el APK Godot cuando se compilen y empaqueten los AAR del plugin y del runtime SDL. La integración aún debe pasar las pruebas de compilación y dispositivo.
