# DragonLR Launcher — arquitectura por capas (Godot 4)

## Fuente de verdad encontrada en el repositorio

La rama `launcher-godot` contiene una interfaz Godot preliminar, pero el comportamiento real del launcher está repartido en dos implementaciones existentes:

- **PC:** `port/setup/setup.cpp` presenta el asistente de instalación y consume el protocolo de eventos de `install.py --machine`. `install.py` comprueba requisitos, lee y valida la ISO propia del usuario, extrae datos, prepara los ejecutables, compila y ejecuta el autotest.
- **Android:** `port/android/app/src/main/java/com/dragonlr/bt3/LauncherActivity.java` contiene navegación, biblioteca, importación y administración de mods, ajustes, selector de ISO, extracción nativa, diagnóstico y apertura del juego. La extracción se comunica con `port/setup/native.cpp` mediante métodos JNI.

Por tanto, no hay que reemplazar esas funciones con botones de demostración. Godot debe convertirse progresivamente en la capa visual real y llamar a los servicios existentes mediante adaptadores de plataforma. El juego/port nativo permanece separado.

## Capas conectadas

| Capa | Responsabilidad | Fuente / contrato |
|---|---|---|
| 1. Presentación | Escenas, paneles, tipografía, imágenes, animaciones y temas | `Main.tscn`, escenas en `screens/` y `components/` |
| 2. Componentes | Controles reutilizables, con señales y propiedades editables | `components/*.tscn` |
| 3. Navegación y estado | Pantalla activa, historial, selección, estado visible y enrutamiento de acciones | `scripts/core/launcher_kernel.gd` |
| 4. Casos de uso | Instalar, abrir juego, administrar biblioteca, mods, ajustes, diagnósticos | Se migran desde `setup.cpp` y `LauncherActivity.java` |
| 5. Adaptadores de plataforma | Selector de archivos, almacenamiento, procesos y actividad Android | PC: `install.py`; Android: plugin/puente hacia JNI y almacenamiento |
| 6. Sistemas reales | Instalador, extractor, archivos del juego y ejecutable | `install.py`, `native.cpp`, `LauncherActivity.java`, port nativo |

Las dependencias deben apuntar hacia abajo: una escena solicita una acción al coordinador; el caso de uso elige el adaptador de plataforma; el adaptador llama al sistema real. Los servicios no deben depender de nodos visuales.

## Contratos de conexión ya creados

- `LauncherKernel` es un Autoload compartido. Publica cambios de pantalla, estado, solicitudes de acción y eventos de progreso/resultado.
- `PlatformCapabilities` identifica el sistema y declara explícitamente qué puentes existen. Los puentes Android devuelven `false` hasta que estén implementados; no se presentan como disponibles por anticipado.
- `LauncherRuntimeService` conecta casos de uso de escritorio: biblioteca/inicio de juego, Mods Lua, archivos administrados, ajustes del motor y registros. La UI envía mutaciones mediante `LauncherKernel`; el servicio lee/escribe los archivos reales del juego.
- `launcher.gd` publica la pantalla y el estado actual en `LauncherKernel`. La navegación visual existente ya usa ese coordinador como fuente común de estado.

## Inventario funcional para migración

### PC — asistente de instalación

1. Selección de ISO y validación.
2. Comprobación de herramientas y dependencias.
3. Extracción de datos del disco.
4. Preparación de datos ejecutables.
5. Compilación.
6. Autotest.
7. Instalación desde carpeta de lanzamiento sin herramientas de compilación, usando el extractor nativo.
8. Selección opcional de ISO europea para idiomas.

El protocolo de `install.py --machine` (`@step`, `@note`, `@ok`, `@skip`, `@fail`, `@missing`, `@stopped`, `@done`) debe conservarse para que la interfaz Godot muestre progreso y errores reales.

### Android — launcher de juego

1. Menús principales y navegación por controles táctiles/teclado.
2. Biblioteca de instalaciones y selección de instalación activa.
3. Importación de ISO y extracción nativa con progreso/cancelación.
4. Lanzamiento de la actividad SDL3 del juego.
5. Categorías de mods, importación de archivos/carpetas, activación/desactivación y eliminación administrada.
6. Importación de música y conversión compatible de M4A.
7. Ajustes del motor y preferencias del launcher.
8. Diagnósticos, registros e informes.

## Estado honesto de esta etapa

- [x] Inspección de las fuentes reales PC y Android.
- [x] Definición de capas y contratos comunes.
- [x] Autoload de coordinación para navegación, acciones y eventos de operación.
- [x] Detección explícita de plataforma y puentes todavía ausentes.
- [x] Migrar a escritorio biblioteca/inicio del juego, Mods Lua, archivos administrados y ajustes persistentes compatibles.
- [x] Conectar biblioteca Android, selector SAF, importación de ISO y extracción JNI mediante el plugin Godot.
- [x] Implementar adaptador de procesos para el protocolo del instalador PC (`install.py`).
- [x] Implementar plugin Godot Android para SAF, extracción JNI y apertura del juego.
- [x] Conectar biblioteca, mods y ajustes a los archivos persistentes reales de escritorio.
- [x] Conectar administración de Mods Lua/archivos, ajustes nativos, preferencias táctiles, idiomas y lectura del diagnóstico Android.
- [ ] Migrar importación de carpetas completas SAF, Dragon Environment remoto y exportación de registros.
- [ ] Validar builds y pruebas funcionales en PC y Android.

La etapa de escritorio ya contiene operaciones funcionales conectadas. La migración Android de importación/instalación y lanzamiento ya está conectada en el código fuente. La gestión de mods/ajustes Android y la validación de AAR/APK en dispositivo siguen pendientes; esto no se presenta como un port completo. No se modifica `main`, `Optimization`, ni el motor del juego.


## Primera operación migrada: instalador PC

La escena `launcher-godot/screens/InstallWizard.tscn` invoca la acción `pc.install` o `pc.check_requirements` del `LauncherKernel`. El Autoload `PCInstallerService` atiende esas acciones y ejecuta el `install.py` original mediante un proceso independiente.

Se agregó un canal opcional `--event-log` al instalador. Escribe las mismas líneas del protocolo de máquina a un archivo, además de stdout. Godot lee ese archivo y actualiza la pantalla con progreso y requisitos faltantes. El canal es optativo para conservar la compatibilidad con el asistente SDL/ImGui existente.

La migración cubre Linux y macOS porque son los sistemas admitidos por `install.py`. El instalador PC no se ejecuta en Android; el port Android ya tiene su propio flujo nativo en `LauncherActivity.java` y `native.cpp`, pendiente de adaptar como siguiente caso de uso.


## Segunda operación migrada: biblioteca, mods y ajustes de escritorio

El Autoload LauncherRuntimeService registra acciones en LauncherKernel y proporciona una implementación de escritorio:

- Detecta el juego instalado a partir de play.sh o de los ejecutables de la distribución y lo inicia mediante un proceso.
- Administra Mods Lua con mods/<carpeta>/mod.lua y estados en bt3_mods.txt, igual que el cargador documentado en docs/port/mods.md.
- Importa archivos y carpetas a las rutas correspondientes; lista, activa/desactiva y elimina contenido administrado con validación de rutas para evitar salir de las carpetas permitidas.
- Lee y escribe las claves nativas de bt3_settings.txt preservando el resto de los ajustes. La interfaz solo ofrece las opciones con claves conocidas por el motor.
- Muestra el informe de diagnóstico y el registro real install.log.

**La migración Android de instalación está implementada en código.** El plugin Godot lee SharedPreferences, abre ACTION_OPEN_DOCUMENT, copia la ISO a caché, reutiliza los métodos JNI de LauncherActivity/loader.cpp, refleja el progreso y registra la instalación en la biblioteca. La selección de instalación y el inicio de GameActivity también están conectados. Falta compilar los AAR, exportar el APK Godot y validar el flujo en un dispositivo. La gestión de mods y ajustes Android todavía no se ha migrado.

## Editor de controles — contrato visual nativo

El editor de Godot debe limitarse a modificar la presentación de los controles SDL que ya existen en `TouchControls.java`. No puede cambiar IDs de botones/ejes ni inventar asignaciones. Los controles visuales exportados se identifican por el par `button`/`axis` y el indicador `stick`; las posiciones `x`/`y` y el radio `r` se expresan normalizados respecto a la pantalla.

El archivo `dragonlr-controller-theme` v2 contiene `theme` y `layout`. `TouchControls.java` busca primero `getFilesDir()/controller_theme.json`, y si no existe usa el recurso empaquetado `assets/controller_theme.json`. Los valores guardados por el editor nativo del juego en SharedPreferences conservan prioridad sobre las posiciones importadas, de modo que los ajustes manuales existentes no se pisan. Los IDs SDL continúan definidos por el código Java y no proceden del JSON.

Este cambio prepara el lado nativo para recibir el archivo, pero **no completa todavía el puente**: falta que el launcher Godot Android escriba el JSON en el directorio privado común y que Godot se integre como interfaz real de la actividad launcher actual.
