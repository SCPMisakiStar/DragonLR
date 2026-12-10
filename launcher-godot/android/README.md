# Puente Android de DragonLR para Godot

Este módulo contiene el código fuente del plugin DragonLRAndroid. No reemplaza por sí
solo el APK SDL existente ni genera un APK Godot terminado.

## Conexiones implementadas en el plugin

- Verifica que GameActivity esté incluida en la aplicación anfitriona.
- Lee las entradas reales de SharedPreferences usadas por LauncherActivity.
- Comprueba el marcador gamedata/<instalación>/.installed en almacenamiento privado
  o externo de la aplicación.
- Inicia la actividad SDL original con el identificador de instalación seleccionado.
- Guarda el JSON v2 del editor de controles en getFilesDir()/controller_theme.json.
  Los IDs SDL permanecen fijos en TouchControls.java.

## Compilación del AAR

1. Usa los Android export templates de la misma versión Godot 4.3.x del proyecto.
2. Localiza godot-lib.release.aar.
3. Compila este módulo pasando -PgodotAndroidLibrary=/ruta/godot-lib.release.aar.
4. Integra el AAR en el preset Android del proyecto Godot y activa DragonLR Android.

El APK anfitrión también debe incluir GameActivity, TouchControls, SDL Java,
libSDL3.so, libmain.so, libbt3.so y los assets del juego. La actividad SDL debe
permanecer declarada en el manifest con el mismo applicationId. Este módulo todavía
no se ha compilado contra el AAR real de Godot ni probado en un dispositivo.

## Migración que sigue pendiente

Falta migrar al host Godot el selector SAF, importación de ISO, extracción JNI con
progreso y cancelación, gestión completa de mods/ajustes Android y diagnóstico.
No quitar LauncherActivity ni cambiar el activity principal del APK original hasta
migrar y probar esos flujos.
