# Integración Android de DragonLR con Godot

La integración se compone de dos Android Libraries (AAR) y un plugin Godot v2:

- **dragonlr_android:** API Java para biblioteca, selección de instalación, importación SAF de ISO, extracción nativa, lanzamiento del juego y exportación de tema táctil.
- **dragonlr_runtime:** empaqueta las clases Java actuales de DragonLR, SDL Java, recursos, assets y bibliotecas nativas.
- **addons/dragonlr_android:** export plugin Godot que añade ambos AAR al APK Android.

## Compilar las bibliotecas

Usa JDK 17, Android SDK/NDK y Gradle 8.9.

1. Ejecuta `bash port/android/build.sh` para generar SDL Java, bibliotecas nativas y assets.
2. Ejecuta `gradle -p launcher-godot/android/runtime assembleRelease`.
3. Ejecuta `gradle -p launcher-godot/android/plugin assembleRelease`.
4. Copia `launcher-godot/android/runtime/build/outputs/aar/dragonlr_runtime-release.aar` a `launcher-godot/addons/dragonlr_android/bin/dragonlr_runtime-release.aar`.
5. Copia `launcher-godot/android/plugin/build/outputs/aar/dragonlr_android-release.aar` a `launcher-godot/addons/dragonlr_android/bin/dragonlr_android-release.aar`.
6. Abre Godot, activa DragonLR Android en Ajustes del proyecto > Plugins.
7. Instala la plantilla Android de Godot, crea un preset Android y activa Gradle Build.
8. Configura el applicationId del preset como `com.dragonlr.bt3` para conservar el acceso a los datos privados y SharedPreferences del port existente.

## Funciones conectadas

- Verifica que GameActivity esté incluida en la aplicación anfitriona.
- Lee las entradas y la carpeta seleccionada desde SharedPreferences.
- Muestra y selecciona instalaciones preparadas desde la biblioteca Android.
- Abre el selector SAF de Android para elegir una ISO desde el asistente Godot.
- Copia la ISO de forma temporal a la caché de la aplicación y reutiliza los métodos JNI existentes de `LauncherActivity` / `loader.cpp` para extraerla en `files/gamedata/iso N`.
- Lee el progreso del extractor nativo y registra la instalación completada en SharedPreferences.
- Elimina la copia temporal de la ISO al terminar; el juego utiliza los datos extraídos.
- Comprueba `gamedata/<instalación>/.installed` antes de iniciar el juego.
- Inicia GameActivity con `dragonlr.iso.install` y `dragonlr.diagnostic.path`.
- Guarda `controller_theme.json` en `getFilesDir()` mediante escritura atómica.
- TouchControls.java aplica solo apariencia, tamaño y posición; los IDs SDL siguen fijos.

## Límites y validación pendiente

El APK Godot debe conservar Godot como actividad principal y GameActivity como actividad secundaria SDL en el proceso `:game`. No se modifica el APK SDL original ni se reemplaza el motor nativo.

El flujo SAF/importación/extracción ya está conectado en el código fuente del plugin y el asistente Godot. La compilación AAR, la exportación final de Godot y la ejecución real en dispositivo todavía deben pasar CI y pruebas manuales. La importación usa el extractor JNI existente mediante sus métodos nativos reflejados; se conserva LauncherActivity como clase de compatibilidad para esos entry points, sin usar su interfaz.

## Gestión Android adicional conectada

- Lista Mods Lua y categorías de archivos desde `getExternalFilesDir`, incluidos elementos activos y desactivados.
- Activa/desactiva Mods Lua mediante `bt3_mods.txt` y mueve archivos administrados entre sus carpetas activas/desactivadas.
- Elimina contenido dentro de las raíces permitidas, validando rutas canónicas.
- Importa varios archivos o carpetas completas mediante SAF; los Mods Lua se instalan como carpetas con `mod.lua`, los paquetes de personaje requieren `character.json` y los `.pak` se aceptan únicamente si son contenedores ZIP compatibles con límites de extracción.
- Lee y escribe `bt3_settings.txt` y las preferencias táctiles `dragonlr_game_settings`.
- Lee el catálogo de traducciones instalado y muestra el registro de diagnóstico unificado más reciente.

El descargador remoto Dragon Environment y la exportación/compartición de registros todavía requieren integración específica. La compilación AAR, exportación Godot y pruebas reales en dispositivo siguen pendientes. No se debe considerar el launcher Android terminado hasta probar instalación limpia, actualización sobre instalación previa con firma compatible, permisos, extracción, selección de biblioteca y lanzamiento en un dispositivo real.
