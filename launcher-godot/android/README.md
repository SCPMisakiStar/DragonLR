# Puente Android de DragonLR para Godot

Este módulo contiene el plugin Android v2 de Godot 4.3. El código fuente no reemplaza
por sí solo el APK SDL existente ni genera una aplicación Godot completa.

## Conexiones implementadas en el plugin

- Verifica que GameActivity esté incluida en la aplicación anfitriona.
- Lee las entradas reales y la instalación seleccionada desde SharedPreferences.
- Comprueba el marcador gamedata/<instalación>/.installed en almacenamiento privado
  o externo de la aplicación.
- Inicia la actividad SDL original con el identificador de instalación seleccionado.
- Guarda el JSON v2 del editor de controles en getFilesDir()/controller_theme.json.
  Los IDs SDL permanecen fijos en TouchControls.java.

## Compilar e integrar el AAR

Desde launcher-godot/android/plugin:

1. Ejecuta gradle assembleRelease.
2. Copia build/outputs/aar/plugin-release.aar a
   launcher-godot/addons/dragonlr_android/bin/dragonlr_android.aar.
3. Abre Godot y activa DragonLR Android en Ajustes del proyecto > Plugins.
4. Instala la plantilla Android de Godot y usa exportación Gradle.

El módulo depende de org.godotengine:godot:4.3.0.stable y AndroidX Annotation.
La configuración del exportador añade el AAR al preset Android y registra el plugin
v2 mediante su manifest.

IMPORTANTE: el APK anfitrión también debe incluir GameActivity, TouchControls, SDL Java,
libSDL3.so, libmain.so, libbt3.so y los assets del juego. El proyecto Android actual
es una app SDL separada; el plugin por sí solo no incrusta esas clases ni bibliotecas
en la app Godot. Esa composición del APK anfitrión sigue pendiente y requiere integrar
el módulo nativo/SDL en la plantilla Gradle de Godot sin perder LauncherActivity.

## Migración que sigue pendiente

Falta migrar al host Godot el selector SAF, importación de ISO, extracción JNI con
progreso y cancelación, gestión completa de mods/ajustes Android y diagnóstico.
No quitar LauncherActivity ni cambiar el activity principal del APK original hasta
migrar y probar esos flujos en un dispositivo.
