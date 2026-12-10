# Biblioteca de acciones del launcher

Esta carpeta guarda comportamientos reutilizables para botones y otros controles. Los recursos `.tres` se pueden asignar al campo **Action** del nodo `LauncherActionButton` desde el Inspector.

## Acciones disponibles

### system/
- `game_launch.tres`: iniciar el juego.
- `library_refresh.tres`: actualizar la biblioteca.
- `system_open_folder.tres`: abrir la carpeta del juego.
- `system_open_log.tres`: abrir el registro de instalación.

### settings/
- `settings_save.tres`: guardar un ajuste numérico o booleano (editar `key` y `value` en el Inspector).
- `settings_save_text.tres`: guardar un ajuste de texto (editar `key` y `value`).

### mods/
- `mods_toggle_lua.tres`: activar/desactivar un mod Lua.
- `mods_delete_lua.tres`: eliminar un mod Lua.
- `mods_toggle_file.tres`: activar/desactivar un archivo administrado.
- `mods_delete_file.tres`: eliminar un archivo administrado.
- `mods_import_file.tres`: importar un archivo.
- `mods_import_folder.tres`: importar una carpeta.

Los recursos de mods contienen valores de ejemplo. Antes de asignarlos a un botón, reemplaza el nombre, ruta, sección y estado por los datos adecuados.

## Cómo reutilizar una acción

1. Abre la escena donde quieres poner el botón.
2. Añade un nodo `LauncherActionButton` (puedes instanciar `shared/LauncherActionButton.tscn`).
3. Selecciona el botón y busca el campo **Action** en el Inspector.
4. Asigna el recurso `.tres` correspondiente.
5. Ajusta su diccionario `payload` si la acción necesita datos.
6. Ejecuta el proyecto con Play y comprueba el resultado.

## Cómo crear una acción nueva

1. Confirma que el identificador está registrado mediante `LauncherKernel.register_action()`.
2. Crea un recurso basado en `shared/launcher_action.gd`.
3. Define `action_id` y el diccionario `payload`.
4. Asigna ese recurso al botón.

## Estructura prevista

- `navigation/`: navegación entre escenas y regreso.
- `settings/`: preferencias.
- `mods/`: administración de contenido.
- `system/`: biblioteca, carpetas, registros e inicio del juego.
- `shared/`: botón y recurso genéricos.

## Escenas del launcher

Las escenas visuales actuales están en `screens/`:
- `HomeScreen.tscn`: Inicio.
- `GameScreen.tscn`: menú principal del juego.
- `StartScreen.tscn`: preparar y jugar.
- `ModsScreen.tscn`: mods.
- `OptionsScreen.tscn`: opciones.
- `AdvancedScreen.tscn`: avanzado.
- `InstallWizard.tscn`: asistente de instalación.
- `ControllerEditor.tscn`: editor de controles.

**Importante:** hoy varias de estas escenas todavía se muestran dentro del panel de contenido de `Main.tscn`; aún no son todas pantallas completas que se abren como escenas independientes. La siguiente etapa de arquitectura debe convertirlas en pantallas completas y conectarlas con navegación, conservando la lógica funcional existente.


## Modo de diseño: escenas independientes

Se añadió un espacio de trabajo visual separado para editar cada pantalla sin alterar el launcher de ejecución:

- `ScreenEditor.tscn`: galería para abrir las pantallas en secuencia.
- `screens/editable/HomeDesign.tscn`: Inicio.
- `screens/editable/GameDesign.tscn`: Budokai Tenkaichi 3.
- `screens/editable/StartDesign.tscn`: Empezar.
- `screens/editable/InstallDesign.tscn`: Instalación.
- `screens/editable/ModsDesign.tscn`: Mods.
- `screens/editable/OptionsDesign.tscn`: Opciones.
- `screens/editable/AdvancedDesign.tscn`: Avanzado.
- `screens/editable/ControllerDesign.tscn`: Controles.

### Cómo abrirlo

1. En Godot, abre `ScreenEditor.tscn` desde el panel Sistema de archivos.
2. Pulsa **Ejecutar escena actual** para abrir la galería y navegar con sus botones.
3. Para modificar una pantalla, abre su archivo `.tscn` dentro de `screens/editable/` y trabaja en el editor 2D.
4. Los elementos dentro de contenedores se ordenan automáticamente; cambia sus márgenes, separación y tamaño desde el Inspector.

Estas escenas son plantillas visuales independientes para trabajar el diseño. `Main.tscn` sigue siendo la entrada del launcher funcional; esta primera etapa no sustituye todavía sus pantallas dinámicas ni conecta las plantillas a sus acciones reales. El asistente real de instalación y el editor real de controles permanecen intactos.

## Reglas

- Mantener una acción por responsabilidad siempre que sea posible.
- Usar nombres claros y comentarios en español.
- No duplicar una acción que ya exista.
- Las acciones de interfaz llaman a `LauncherKernel`; los servicios conservan la lógica de plataforma.
- No guardar datos privados ni rutas personales dentro de esta carpeta.
- Probar cada cambio con Godot antes de darlo por terminado.
