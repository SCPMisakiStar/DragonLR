# Integración Android de DragonLR con Godot

La integración se compone de dos Android Libraries (AAR) y un plugin Godot v2:

- dragonlr_android: API Java expuesta a GDScript para biblioteca, selección actual,
  comprobación de instalación, lanzamiento del juego y exportación de tema táctil.
- dragonlr_runtime: empaqueta las clases Java actuales de DragonLR, SDL Java, recursos,
  assets y bibliotecas nativas para que Godot pueda iniciar GameActivity.
- addons/dragonlr_android: export plugin Godot que añade ambos AAR al APK Android.

## Compilar las bibliotecas

Usa JDK 17, Android SDK/NDK y Gradle 8.9.

1. Ejecuta bash port/android/build.sh para generar SDL Java, bibliotecas nativas y assets.
2. Ejecuta gradle -p launcher-godot/android/runtime assembleRelease.
3. Ejecuta gradle -p launcher-godot/android/plugin assembleRelease.
4. Copia launcher-godot/android/runtime/build/outputs/aar/dragonlr_runtime-release.aar
   a launcher-godot/addons/dragonlr_android/bin/dragonlr_runtime-release.aar.
5. Copia launcher-godot/android/plugin/build/outputs/aar/dragonlr_android-release.aar
   a launcher-godot/addons/dragonlr_android/bin/dragonlr_android-release.aar.
6. Abre Godot, activa DragonLR Android en Ajustes del proyecto > Plugins.
7. Instala la plantilla Android de Godot, crea un preset Android y activa Gradle Build.
8. Configura el applicationId del preset como com.dragonlr.bt3 para conservar el acceso
   a los datos privados y SharedPreferences del port existente.

## Funciones conectadas

- Verifica que GameActivity esté incluida en la aplicación anfitriona.
- Lee entradas y carpeta seleccionada desde SharedPreferences de LauncherActivity.
- Comprueba gamedata/<instalación>/.installed en almacenamiento privado o externo.
- Inicia GameActivity con dragonlr.iso.install y dragonlr.diagnostic.path.
- Guarda controller_theme.json en getFilesDir() mediante escritura atómica.
- TouchControls.java aplica solo apariencia, tamaño y posición; los IDs SDL siguen fijos.

## Estado y límites importantes

El runtime AAR reutiliza los fuentes y binarios actuales de port/android. La actividad
principal del APK exportado pasa a ser Godot; GameActivity se conserva como actividad
secundaria SDL en el proceso :game. No se modifica el APK SDL original ni su LauncherActivity.

Aún falta migrar el selector SAF, importación de ISO, extracción JNI con progreso/cancelación,
gestión de mods y ajustes Android y diagnóstico al flujo Godot. El launcher Android no
debe considerarse completo hasta implementar esas operaciones y probar actualización,
permisos, extracción y lanzamiento en un dispositivo real.
