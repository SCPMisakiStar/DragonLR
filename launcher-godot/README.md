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
2. Para esta prueba, usa Godot 4.8 RC3 e importa la carpeta `launcher-godot/`. Es una versión preliminar; conserva una copia de seguridad.
3. Selecciona su archivo `project.godot`.
4. Abre el proyecto y ejecuta con F6/F5.

## Estado real

La rama conecta el instalador PC original, la biblioteca Android, la selección de instalación, el selector SAF para ISO y el extractor JNI nativo reutilizado desde Godot. También están conectados el inicio de GameActivity y la sincronización visual de controles. **Todavía no es el port completo**: falta compilar e integrar ambos AAR en un APK Godot y validar el flujo en un dispositivo. La administración Android de Mods Lua, archivos administrados, ajustes del motor, preferencias táctiles, catálogo de idiomas y lectura del diagnóstico ya tiene conexión nativa en el código fuente. La compilación AAR y las pruebas de dispositivo siguen pendientes; el gestor de carpetas completas y el módulo remoto Dragon Environment aún requieren integración específica.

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

**Límite de plataforma:** el instalador PC admite Linux y macOS (Apple Silicon); no admite Windows ni Android. Android utiliza su propio selector SAF y extractor JNI, ahora conectados al asistente Godot mediante el plugin nativo.


## Biblioteca, mods y ajustes de escritorio conectados

El Autoload LauncherRuntimeService registra acciones en LauncherKernel y trabaja con las rutas reales de la instalación de escritorio:

- **Biblioteca:** detecta el lanzador generado por install.py (play.sh o ejecutable) y permite iniciar el juego o abrir su carpeta.
- **Mods Lua:** lee mods/*/mod.lua, conserva los estados en bt3_mods.txt, y permite activar, desactivar, importar o eliminar mods.
- **Contenido administrado:** permite importar archivos/carpetas y activar, desactivar o eliminar archivos en las carpetas de reemplazos, escenarios, canciones, personajes y extras.
- **Ajustes:** lee y escribe bt3_settings.txt de forma temporal + reemplazo, preservando las demás claves. Incluye pantalla, efectos, sonido, rendimiento e interfaz para las claves que el motor ya reconoce.
- **Diagnóstico:** informa plataforma, raíz detectada, estado de instalación y permite abrir install.log.

Los ajustes guardados en bt3_settings.txt se aplican de acuerdo con el motor: algunos en el siguiente inicio. Los cambios de mods se hacen en el sistema de archivos y requieren las rutas/formatos que el port ya admite.

**Límite Android:** las operaciones de escritorio no sustituyen al almacenamiento Android. El plugin consulta SharedPreferences, abre el selector SAF, copia temporalmente la ISO y llama al extractor JNI existente; registra la instalación terminada y permite seleccionarla/iniciar GameActivity. La compilación AAR y las pruebas de dispositivo siguen pendientes. La gestión de mods, ajustes y diagnóstico Android aún debe migrarse.

## Editor visual de controles — contrato Android (en progreso)

El editor ya no permite cambiar las asignaciones SDL ni crear botones con acciones inventadas. Trabaja con los identificadores nativos que ya utiliza `TouchControls.java`: cruceta, sticks, botones frontales, L1/L2/R1/R2, L3/R3, SELECT y START. Permite crear perfiles visuales, mover y redimensionar esos controles y cambiar colores, transparencia, borde y forma.

La exportación genera `user://controller_theme.json` con formato `dragonlr-controller-theme` versión 2. Incluye tema y posiciones normalizadas vinculadas a los IDs nativos existentes. En Android, `TouchControls.java` ya puede leer ese formato desde `getFilesDir()/controller_theme.json` y aplicar solamente posición/tamaño/estilo; las asignaciones SDL siguen fijas en Java. Si no existe el archivo privado, conserva el tema predeterminado empaquetado.

**Importante:** el código del puente escribe el JSON en getFilesDir() y TouchControls.java lo lee al iniciar el juego. La sincronización solo funcionará en el APK Godot cuando se compilen y empaqueten los AAR del plugin y del runtime SDL. La integración aún debe pasar las pruebas de compilación y dispositivo.

## Validación automática

La validación headless de GitHub desactiva temporalmente el complemento de exportación Android mientras importa escenas y analiza scripts. Esto evita cargar APIs exclusivas del editor de exportación en el proceso headless. El archivo `project.godot` original se restaura antes de iniciar la escena; el complemento sigue habilitado en el proyecto real y en el editor de Godot.


## Asistente de IA dentro del editor (primera etapa)

El complemento `addons/dragonlr_ai_assistant/` añade un panel **DragonLR AI** al dock derecho del editor Godot 4.8 RC3.

- Primera conexión con Gemini mediante HTTPS y el nodo `HTTPRequest` integrado en Godot.
- Campo para la clave API y el modelo. La clave se mantiene solamente en memoria durante la sesión del editor; no se guarda en el proyecto ni se escribe en Git.
- Puede incluir un resumen del árbol de nodos de la escena abierta y de los nodos seleccionados en la consulta.
- En esta primera etapa responde preguntas y analiza la escena; **todavía no modifica nodos, scripts ni archivos automáticamente**.
- Las futuras funciones de edición deben usar operaciones verificables y confirmación antes de aplicar cambios.

Para usarlo, abre el proyecto en Godot, comprueba que el complemento **DragonLR AI Assistant** esté habilitado en Proyecto > Ajustes del proyecto > Complementos y abre su panel en el dock derecho. Se necesita conexión a Internet y una clave válida de Gemini; el acceso gratuito depende de la elegibilidad y los límites vigentes de Google. No compartas la clave ni la incluyas en capturas o commits.

**Compatibilidad Android:** el complemento está escrito en GDScript puro y usa controles del editor y `HTTPRequest`, sin bibliotecas nativas adicionales. Aun así, su dock y la conexión HTTPS deben probarse en el editor Android real; la validación CI de escritorio no demuestra por sí sola compatibilidad física con Android.


### DragonLR AI Assistant — edición supervisada (versión 0.2)

El complemento ahora puede preparar cambios estructurales para la escena abierta y aplicarlos solo después de una confirmación explícita.

Operaciones habilitadas:
- Crear nodos de una lista permitida (por ejemplo, `Control`, `Label`, `Button`, contenedores y nodos 2D).
- Configurar propiedades editables de tipo texto, número, booleano, `Vector2`, `Vector2i` y `Color`.
- Renombrar nodos existentes.
- Eliminar nodos que no sean la raíz de la escena.
- Mostrar una vista previa de las operaciones antes de aplicarlas.
- Registrar los cambios en el sistema Deshacer/Rehacer del editor.

Uso: abre la escena que quieres editar, escribe una instrucción en el panel DragonLR AI, revisa la vista previa y pulsa **Aplicar cambios a la escena**. Guarda la escena desde Godot cuando estés conforme.

Límites de esta versión:
- No edita todavía scripts, archivos externos, recursos complejos, materiales, shaders ni animaciones.
- Solo actúa sobre la escena abierta y las propiedades compatibles.
- Las operaciones rechazadas no deben aplicarse; las eliminaciones y modificaciones importantes requieren confirmación.
- La clave API permanece en memoria durante la sesión del editor; no se guarda en archivos del proyecto.
- Se debe probar en el editor Android real antes de dar por confirmada su compatibilidad móvil.
