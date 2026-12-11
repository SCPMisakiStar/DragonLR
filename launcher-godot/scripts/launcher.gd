extends Control

const GOLD := Color("#ffcf50")
const PANEL := Color("#111a29")
const PANEL_ALT := Color("#192538")
const TEXT := Color("#f2f4f7")
const MUTED := Color("#aeb8c7")
const BUTTON_SCENE: PackedScene = preload("res://components/LauncherButton.tscn")
const NOTE_SCENE: PackedScene = preload("res://components/LauncherNote.tscn")
const TOGGLE_SCENE: PackedScene = preload("res://components/LauncherToggle.tscn")
const SLIDER_ROW_SCENE: PackedScene = preload("res://components/LauncherSliderRow.tscn")
const HOME_SCREEN: PackedScene = preload("res://screens/HomeScreen.tscn")
const GAME_SCREEN: PackedScene = preload("res://screens/GameScreen.tscn")
const START_SCREEN: PackedScene = preload("res://screens/StartScreen.tscn")
const MODS_SCREEN: PackedScene = preload("res://screens/ModsScreen.tscn")
const OPTIONS_SCREEN: PackedScene = preload("res://screens/OptionsScreen.tscn")
const ADVANCED_SCREEN: PackedScene = preload("res://screens/AdvancedScreen.tscn")
const INSTALL_WIZARD: PackedScene = preload("res://screens/InstallWizard.tscn")

@onready var menu_items: VBoxContainer = $OuterMargin/RootColumn/Body/MenuPanel/MenuMargin/MenuColumn/MenuItems
@onready var screen_title: Label = $OuterMargin/RootColumn/Body/MenuPanel/MenuMargin/MenuColumn/ScreenTitle
@onready var content_title: Label = $OuterMargin/RootColumn/Body/ContentPanel/ContentMargin/ContentColumn/ContentTitle
@onready var content_description: Label = $OuterMargin/RootColumn/Body/ContentPanel/ContentMargin/ContentColumn/ContentDescription
@onready var content_items: VBoxContainer = $OuterMargin/RootColumn/Body/ContentPanel/ContentMargin/ContentColumn/ContentItems
@onready var footer_status: Label = $OuterMargin/RootColumn/Footer/FooterStatus
@onready var back_button: Button = $OuterMargin/RootColumn/Footer/BackButton

var current_screen := "home"
var current_section := ""
var history: Array[String] = []
var _suppress_history := false
var preview_settings: Dictionary = {}

var _android_mod_import_section := 0
var _android_mod_import_waiting := false
var _android_mod_import_elapsed := 0.0
var _android_mod_import_previous_state := ""

func _ready() -> void:
	_apply_theme()
	back_button.pressed.connect(_go_back)
	LauncherRuntimeService.operation_status.connect(_on_runtime_status)
	call_deferred("_show_home")

func _process(delta: float) -> void:
	if not _android_mod_import_waiting:
		return
	_android_mod_import_elapsed += delta
	if _android_mod_import_elapsed < 0.25:
		return
	_android_mod_import_elapsed = 0.0
	var state := AndroidBridge.get_mod_import_status()
	var current := str(state.get("state", "failed"))
	if current != _android_mod_import_previous_state:
		_android_mod_import_previous_state = current
		footer_status.text = str(state.get("message", "Importando contenido…"))
		if current == "completed":
			_android_mod_import_waiting = false
			_show_mod_section(_mod_section_name(_android_mod_import_section))
		elif current == "failed" or current == "idle":
			_android_mod_import_waiting = false
			_show_mod_section(_mod_section_name(_android_mod_import_section))

func _apply_theme() -> void:
	var panel_style := StyleBoxFlat.new()
	panel_style.bg_color = PANEL
	panel_style.border_color = Color("#34445a")
	panel_style.set_border_width_all(1)
	panel_style.set_corner_radius_all(10)
	$OuterMargin/RootColumn/Body/MenuPanel.add_theme_stylebox_override("panel", panel_style)
	var content_style := StyleBoxFlat.new()
	content_style.bg_color = Color("#0d1522")
	content_style.border_color = Color("#34445a")
	content_style.set_border_width_all(1)
	content_style.set_corner_radius_all(10)
	$OuterMargin/RootColumn/Body/ContentPanel.add_theme_stylebox_override("panel", content_style)
	$OuterMargin/RootColumn/Header/BrandColumn/BrandTitle.add_theme_color_override("font_color", TEXT)
	screen_title.add_theme_color_override("font_color", GOLD)
	content_title.add_theme_color_override("font_color", GOLD)
	content_description.add_theme_color_override("font_color", MUTED)

func _clear(container: Node) -> void:
	for child in container.get_children():
		child.queue_free()

func _mount_screen(scene: PackedScene) -> void:
	content_items.add_child(scene.instantiate())

func _set_screen(title: String, description: String, status: String = "DRAGONLR · FUNCIONES CONECTADAS SEGÚN PLATAFORMA") -> void:
	screen_title.text = title.to_upper()
	content_title.text = title
	content_description.text = description
	footer_status.text = status
	LauncherKernel.navigate(current_screen, title)
	LauncherKernel.publish_status(status)
	_clear(menu_items)
	_clear(content_items)
	current_section = ""

func _add_menu(label: String, action: Callable, enabled: bool = true) -> void:
	var button := BUTTON_SCENE.instantiate() as Button
	button.text = label
	button.alignment = HORIZONTAL_ALIGNMENT_LEFT
	button.disabled = not enabled
	menu_items.add_child(button)
	if enabled:
		button.pressed.connect(action)

func _add_note(text: String, emphasized: bool = false) -> void:
	var label := NOTE_SCENE.instantiate() as Label
	label.text = text
	if emphasized:
		label.add_theme_font_size_override("font_size", 14)
		label.add_theme_color_override("font_color", GOLD)
	content_items.add_child(label)

func _add_action(label: String, action: Callable) -> void:
	var button := BUTTON_SCENE.instantiate() as Button
	button.text = label
	button.custom_minimum_size = Vector2(0, 46)
	button.add_theme_color_override("font_color", GOLD)
	button.add_theme_font_size_override("font_size", 13)
	content_items.add_child(button)
	button.pressed.connect(action)

func _add_preview_toggle(label: String, default_value: bool = true) -> void:
	var toggle := TOGGLE_SCENE.instantiate() as CheckButton
	toggle.text = label
	toggle.button_pressed = bool(preview_settings.get(label, default_value))
	content_items.add_child(toggle)
	toggle.toggled.connect(func(value: bool): preview_settings[label] = value)

func _add_preview_slider(label: String, initial: float, minimum: float, maximum: float, suffix: String = "%") -> void:
	var row := SLIDER_ROW_SCENE.instantiate() as VBoxContainer
	var caption := row.get_node("Caption") as Label
	var slider := row.get_node("Slider") as HSlider
	caption.text = "%s: %s%s" % [label, str(int(preview_settings.get(label, initial))), suffix]
	slider.min_value = minimum
	slider.max_value = maximum
	slider.value = float(preview_settings.get(label, initial))
	content_items.add_child(row)
	slider.value_changed.connect(func(value: float):
		preview_settings[label] = value
		caption.text = "%s: %s%s" % [label, str(int(value)), suffix]
	)

func _show_home() -> void:
	current_screen = "home"
	_set_screen("Inicio", "Selecciona el juego que deseas preparar. Esta interfaz sustituirá progresivamente al launcher existente y conservará sus funciones reales.")
	_add_menu("Budokai Tenkaichi 3", _show_game_menu)
	_add_menu("Budokai 3 HD (Beta)", func(): _show_message("No disponible", "Esta opción todavía no está habilitada en la versión de referencia."), false)
	_mount_screen(HOME_SCREEN)
	back_button.visible = false

func _show_game_menu() -> void:
	if not _suppress_history:
		history.append(current_screen)
	current_screen = "game"
	_set_screen("Budokai Tenkaichi 3", "Administración del juego, mods, preferencias y herramientas.")
	_add_menu("Empezar", _show_start_menu)
	_add_menu("Mods", _show_mods_menu)
	_add_menu("Opciones", _show_settings_menu)
	_add_menu("Avanzado", _show_advanced_menu)
	_add_menu("Registro de actualización", func(): _show_message("Registro de actualización", "Aquí se mostrará el historial de versiones del launcher y del port."))
	_mount_screen(GAME_SCREEN)
	back_button.visible = true

func _show_start_menu() -> void:
	if not _suppress_history:
		history.append(current_screen)
	current_screen = "start"
	_set_screen("Empezar", "Prepara la instalación del juego y consulta tu biblioteca.")
	_add_menu("Instalar / preparar", _show_install_wizard)
	_add_menu("Biblioteca", _show_library)
	_add_menu("Jugar", _launch_selected_game)
	_add_menu("Runtime Godot (experimental)", _open_godot_runtime)
	_add_menu("Misc", _show_misc)
	_mount_screen(START_SCREEN)
	_add_action("ABRIR ASISTENTE DE INSTALACIÓN", _show_install_wizard)
	_add_action("ABRIR RUNTIME GODOT · EXPERIMENTAL", _open_godot_runtime)

func _open_godot_runtime() -> void:
	var error := get_tree().change_scene_to_file("res://game/scenes/GameRoot.tscn")
	if error != OK:
		_show_message("Runtime Godot", "No se pudo abrir la escena experimental. Código: %s" % error)

func _show_install_wizard() -> void:
	if not _suppress_history:
		history.append(current_screen)
	current_screen = "install"
	var description := "Importa una ISO desde Android y prepara la instalación con el extractor nativo." if OS.get_name() == "Android" else "Asistente conectado al instalador PC original del repositorio."
	var status := "ANDROID · SAF + EXTRACTOR JNI" if OS.get_name() == "Android" else "INSTALADOR ORIGINAL · install.py"
	_set_screen("Instalación del juego", description, status)
	_mount_screen(INSTALL_WIZARD)

func _show_library() -> void:
	_show_section("Biblioteca", "Instalaciones registradas y disponibles para iniciar.")
	LauncherKernel.dispatch_action("library.refresh", {})
	var state := LauncherRuntimeService.get_library_state()
	_add_note(str(state.get("message", "No se pudo consultar la biblioteca.")), true)
	if not state.get("available", false):
		_add_action("ABRIR ASISTENTE DE INSTALACIÓN", _show_install_wizard)
		return

	if OS.get_name() == "Android":
		var entries: Array = state.get("entries", [])
		if entries.is_empty():
			_add_note("Todavía no hay instalaciones. Importa una ISO para comenzar.")
		else:
			for entry in entries:
				if typeof(entry) != TYPE_DICTIONARY:
					continue
				var folder := str(entry.get("folder", ""))
				var entry_name := str(entry.get("name", folder))
				var ready := bool(entry.get("installed", false))
				var selected := bool(entry.get("selected", false))
				_add_note(("%s  ·  %s" % [entry_name, folder]) + ("  ·  LISTA" if ready else "  ·  INCOMPLETA"))
				if ready and not selected:
					_add_action("SELECCIONAR " + entry_name, _select_android_library_entry.bind(folder))
				elif selected and ready:
					_add_note("✓ Instalación seleccionada para jugar.", true)
			if bool(state.get("installed", false)):
				_add_action("INICIAR JUEGO", _launch_selected_game)
		_add_action("IMPORTAR OTRA ISO", _show_install_wizard)
		return

	_add_note("Carpeta del juego: " + str(state.get("root", "")))
	_add_note("Datos extraídos: " + ("Sí" if state.get("data_exists", false) else "No"))
	if state.get("installed", false):
		_add_action("INICIAR JUEGO", _launch_selected_game)
	else:
		_add_action("ABRIR ASISTENTE DE INSTALACIÓN", _show_install_wizard)
	_add_action("ABRIR CARPETA DEL JUEGO", func(): LauncherKernel.dispatch_action("system.open_folder", {}))
	_add_action("ABRIR REGISTRO DE INSTALACIÓN", func(): LauncherKernel.dispatch_action("system.open_log", {}))

func _select_android_library_entry(folder: String) -> void:
	LauncherRuntimeService.select_library_entry(folder)
	_show_library()

func _launch_selected_game() -> void:
	LauncherKernel.dispatch_action("game.launch", {})

func _show_misc() -> void:
	_show_section("Misc", "Accesos a las carpetas y registros reales de DragonLR.")
	if OS.get_name() == "Android" and AndroidBridge.is_ready():
		_add_note(LauncherRuntimeService.get_debug_report(), true)
		_add_note(AndroidBridge.get_diagnostic_report().right(8000))
		_add_action("ACTUALIZAR DIAGNÓSTICO", _show_misc)
	elif LauncherRuntimeService.can_use_desktop_files():
		_add_action("ABRIR CARPETA DE DATOS", func(): LauncherKernel.dispatch_action("system.open_folder", {}))
		_add_action("ABRIR REGISTRO install.log", func(): LauncherKernel.dispatch_action("system.open_log", {}))
		_add_note("La carpeta abierta corresponde a la raíz detectada del proyecto o instalación.")
	else:
		_add_note("El acceso a biblioteca, selección de instalación e inicio del juego ya está conectado. La gestión de carpetas privadas y registros Android aún se está migrando.", true)

func _show_mods_menu() -> void:
	if not _suppress_history:
		history.append(current_screen)
	current_screen = "mods"
	_set_screen("Mods", "Selecciona una categoría para consultar o administrar su contenido.")
	var sections := ["Mods Lua", "Texturas", "Modelos", "Voces", "Escenarios", "Músicas", "Personajes", "Extra"]
	for section in sections:
		_add_menu(section, func(): _show_mod_section(section))
	_mount_screen(MODS_SCREEN)

func _mod_section_id(section: String) -> int:
	var ids := {"Mods Lua": 1, "Texturas": 2, "Modelos": 3, "Voces": 4, "Escenarios": 5, "Músicas": 6, "Personajes": 7, "Extra": 8}
	return int(ids.get(section, 0))

func _show_mod_section(section: String) -> void:
	_show_section(section, "Contenido detectado en las carpetas reales del juego. Los cambios se guardan en disco.")
	var section_id := _mod_section_id(section)
	if OS.get_name() == "Android":
		if not AndroidBridge.is_ready():
			_add_note("El plugin Android no está disponible en este APK.", true)
			return
		_add_note("Biblioteca privada de DragonLR · cambios aplicados al próximo inicio.")
		var android_entries := AndroidBridge.get_mod_entries(section_id)
		if android_entries.is_empty():
			_add_note("No se encontraron elementos administrados en esta categoría.")
		for item in android_entries:
			var relative := str(item.get("relative", ""))
			var item_name := str(item.get("name", relative))
			var enabled := bool(item.get("enabled", true))
			var state_text := "ACTIVADO" if enabled else "DESACTIVADO"
			if section_id >= 7:
				if section_id == 7:
					_add_note(item_name + (" · paquete válido" if bool(item.get("valid", true)) else " · falta character.json"))
				else:
					_add_note(item_name)
				_add_action("ELIMINAR " + item_name, _confirm_delete_android_mod.bind(section, section_id, relative, enabled))
			else:
				_add_mod_row(item_name + (" · " + relative if item_name != relative else ""), state_text, "DESACTIVAR" if enabled else "ACTIVAR", func(): _toggle_android_mod(section, section_id, relative, enabled), func(): _confirm_delete_android_mod(section, section_id, relative, enabled))
		_add_action("AÑADIR ARCHIVO", func(): _start_android_mod_import(section_id))
		_add_action("AÑADIR CARPETA COMPLETA", func(): _start_android_mod_folder_import(section_id))
		return
	if not LauncherRuntimeService.can_use_desktop_files():
		_add_note("Esta plataforma no ofrece acceso al sistema de archivos de escritorio.", true)
		return
	_add_note("Raíz: " + LauncherRuntimeService.get_game_root())
	if section_id == 1:
		var lua_mods := LauncherRuntimeService.get_lua_mods()
		_add_note("Carpeta: mods/ · Estado: bt3_mods.txt")
		if lua_mods.is_empty():
			_add_note("No se encontraron carpetas que contengan mod.lua.")
		for item in lua_mods:
			var mod_name := str(item.get("name", ""))
			var enabled := bool(item.get("enabled", false))
			_add_mod_row(mod_name, "ACTIVADO" if enabled else "DESACTIVADO", "DESACTIVAR" if enabled else "ACTIVAR",
				func():
					LauncherKernel.dispatch_action("mods.toggle_lua", {"name": mod_name, "enabled": not enabled})
					_show_mod_section(section),
				func(): _confirm_delete_mod(section_id, mod_name, section))
	else:
		var files := LauncherRuntimeService.get_managed_mod_files(section_id)
		_add_note("Archivos activos y desactivados · máximo 100 elementos mostrados.")
		if files.is_empty():
			_add_note("No se encontraron archivos administrados en esta categoría.")
		for item in files:
			var relative := str(item.get("relative", ""))
			var enabled := bool(item.get("enabled", true))
			_add_mod_row(relative, "ACTIVO" if enabled else "DESACTIVADO", "DESACTIVAR" if enabled else "ACTIVAR",
				func():
					LauncherKernel.dispatch_action("mods.toggle_file", {"section": section_id, "relative": relative})
					_show_mod_section(section),
				func(): _confirm_delete_mod(section_id, relative, section))
	_add_action("AÑADIR ARCHIVO", func(): _open_mod_file_dialog(section, section_id))
	_add_action("AÑADIR CARPETA COMPLETA", func(): _open_mod_folder_dialog(section, section_id))
	if section_id == 8:
		_add_note("El descargador/verificador de Dragon Environment es un servicio Android separado y todavía no se ha migrado.")

func _mod_section_name(section_id: int) -> String:
	var names := {1: "Mods Lua", 2: "Texturas", 3: "Modelos", 4: "Voces", 5: "Escenarios", 6: "Músicas", 7: "Personajes", 8: "Extra"}
	return str(names.get(section_id, "Mods"))

func _toggle_android_mod(section: String, section_id: int, relative: String, enabled: bool) -> void:
	if AndroidBridge.toggle_mod_entry(section_id, relative, enabled):
		_show_mod_section(section)
	else:
		footer_status.text = "No se pudo cambiar el estado del elemento."

func _confirm_delete_android_mod(section: String, section_id: int, relative: String, enabled: bool) -> void:
	var dialog := ConfirmationDialog.new()
	dialog.title = "Eliminar contenido"
	dialog.dialog_text = "¿Eliminar definitivamente %s? Esta acción no se puede deshacer." % relative
	dialog.ok_button_text = "ELIMINAR"
	dialog.confirmed.connect(func():
		if not AndroidBridge.delete_mod_entry(section_id, relative, enabled):
			footer_status.text = "No se pudo eliminar el contenido."
		_show_mod_section(section)
	)
	add_child(dialog)
	dialog.popup_centered()

func _start_android_mod_import(section_id: int) -> void:
	if AndroidBridge.start_mod_file_import(section_id):
		_android_mod_import_section = section_id
		_android_mod_import_waiting = true
		_android_mod_import_elapsed = 0.0
		_android_mod_import_previous_state = "waiting"
		footer_status.text = "Selecciona uno o varios archivos en Android…"
	else:
		footer_status.text = "No se pudo abrir el selector de archivos Android."

func _start_android_mod_folder_import(section_id: int) -> void:
	if AndroidBridge.start_mod_folder_import(section_id):
		_android_mod_import_section = section_id
		_android_mod_import_waiting = true
		_android_mod_import_elapsed = 0.0
		_android_mod_import_previous_state = "waiting"
		footer_status.text = "Selecciona una carpeta en Android…"
	else:
		footer_status.text = "No se pudo abrir el selector de carpetas Android."

func _add_mod_row(item_name: String, state: String, action_text: String, on_action: Callable, on_delete: Callable) -> void:
	var row := HBoxContainer.new()
	row.add_theme_constant_override("separation", 8)
	var title := Label.new()
	title.text = item_name + " · " + state
	title.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	title.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	row.add_child(title)
	var toggle := Button.new()
	toggle.text = action_text
	toggle.custom_minimum_size = Vector2(105, 44)
	toggle.pressed.connect(on_action)
	row.add_child(toggle)
	var remove := Button.new()
	remove.text = "ELIMINAR"
	remove.custom_minimum_size = Vector2(95, 44)
	remove.pressed.connect(on_delete)
	row.add_child(remove)
	content_items.add_child(row)

func _confirm_delete_mod(section_id: int, item_name: String, section: String) -> void:
	var dialog := ConfirmationDialog.new()
	dialog.title = "Eliminar contenido"
	dialog.dialog_text = "¿Eliminar definitivamente %s? Esta acción no se puede deshacer." % item_name
	dialog.ok_button_text = "ELIMINAR"
	dialog.confirmed.connect(func():
		if section_id == 1:
			LauncherKernel.dispatch_action("mods.delete_lua", {"name": item_name})
		else:
			LauncherKernel.dispatch_action("mods.delete_file", {"section": section_id, "relative": item_name})
		_show_mod_section(section)
	)
	add_child(dialog)
	dialog.popup_centered()

func _open_mod_file_dialog(section: String, section_id: int) -> void:
	var dialog := FileDialog.new()
	dialog.title = "Seleccionar archivo para " + section
	dialog.file_mode = FileDialog.FILE_MODE_OPEN_FILE
	dialog.access = FileDialog.ACCESS_FILESYSTEM
	match section_id:
		1: dialog.add_filter("*.lua", "Scripts Lua")
		5: dialog.add_filter("*.unk,*.txt", "Escenarios y maps.txt")
		6: dialog.add_filter("*.mp3,*.wav,*.flac,*.adx,*.m4a,*.ogg", "Audio")
		7: dialog.add_filter("*.pak", "Paquetes de personajes")
	dialog.file_selected.connect(func(path: String):
		LauncherKernel.dispatch_action("mods.import_file", {"path": path, "section": section_id})
		_show_mod_section(section)
	)
	add_child(dialog)
	dialog.popup_centered_ratio(0.85)

func _open_mod_folder_dialog(section: String, section_id: int) -> void:
	var dialog := FileDialog.new()
	dialog.title = "Seleccionar carpeta para " + section
	dialog.file_mode = FileDialog.FILE_MODE_OPEN_DIR
	dialog.access = FileDialog.ACCESS_FILESYSTEM
	dialog.dir_selected.connect(func(path: String):
		LauncherKernel.dispatch_action("mods.import_folder", {"path": path, "section": section_id})
		_show_mod_section(section)
	)
	add_child(dialog)
	dialog.popup_centered_ratio(0.85)

func _show_settings_menu() -> void:
	if not _suppress_history:
		history.append(current_screen)
	current_screen = "settings"
	_set_screen("Opciones", "Preferencias del juego. Estos controles cambian únicamente la vista previa local.")
	_mount_screen(OPTIONS_SCREEN)
	var categories := ["Pantalla", "Efectos", "Sonido", "Controles", "Rendimiento", "Interfaz", "Idioma"]
	for category in categories:
		_add_menu(category, func(): _show_settings_section(category))

func _show_settings_section(category: String) -> void:
	_show_section(category, "Ajustes del motor guardados en bt3_settings.txt. Algunas opciones requieren reiniciar el juego.")
	if OS.get_name() == "Android" and not AndroidBridge.is_ready():
		_add_note("El plugin Android no está disponible en este APK.", true)
		return
	if not LauncherRuntimeService.can_use_desktop_files() and OS.get_name() != "Android":
		_add_note("Los ajustes nativos no están disponibles en esta plataforma.", true)
		return
	match category:
		"Pantalla":
			_add_internal_resolution_slider()
			_add_engine_slider("Calidad de escenarios", "stage_quality", 0, 100, 100, 1, "%")
			_add_engine_choice("Relación de aspecto", "aspect_milli", ["4:3 · Original", "16:10", "16:9 · Panorámica", "21:9", "32:9"], [1333, 1600, 1778, 2389, 3556], 1333)
			_add_engine_toggle("Filtrado 2D suave", "smooth_2d", 1)
			_add_engine_toggle("Pantalla completa", "fullscreen", 0)
			_add_engine_toggle("Sincronización vertical (V-Sync)", "vsync", 0)
		"Efectos":
			_add_engine_slider("Reducción de efectos de combate", "fx_reduction", 0, 100, 100, 1, "%")
			var effects := ["Contorno", "Tinte translúcido", "Tinte de profundidad", "Resplandor y brillo", "Desenfoque de distancia", "Desenfoque de movimiento", "Clima"]
			var masks := [1, 2, 4, 8, 16, 32, 64]
			for i in range(effects.size()):
				_add_effect_toggle(effects[i], masks[i])
			_add_engine_slider("Intensidad del resplandor", "glow", 0, 200, 60, 1, "%")
			_add_engine_slider("Intensidad del brillo", "glare", 0, 200, 60, 1, "%")
			_add_engine_toggle("Desenfoque de escenario nítido", "sharp_blur", 1)
		"Sonido":
			_add_engine_slider("Música", "music", 0, 200, 100, 1, "%")
			_add_engine_slider("Efectos", "effects", 0, 200, 100, 1, "%")
			_add_engine_slider("Voces", "voices", 0, 200, 100, 1, "%")
			_add_engine_slider("Sonidos del escenario", "stage_sounds", 0, 200, 100, 1, "%")
			_add_engine_toggle("La música sigue la velocidad del juego", "music_follows_speed", 0)
			_add_note("Los niveles de sonido usan la escala real de 0 a 200 %.")
		"Controles":
			if OS.get_name() == "Android":
				_add_engine_toggle("Mostrar controles táctiles", "touch_visible", 1)
				_add_engine_slider("Tamaño de botones", "touch_size", 80, 120, 100, 1, "%")
				_add_engine_slider("Opacidad", "touch_opacity", 20, 90, 48, 1, "%")
				_add_note("Estas preferencias visuales se guardan en SharedPreferences. Las asignaciones SDL de botones y ejes permanecen fijas.")
			else:
				_add_note("Las asignaciones de teclado y mandos se editan en el menú nativo del juego. Este panel no cambia los mapeos.")
			_add_note("El editor Godot exporta el tema visual que TouchControls.java lee al iniciar el juego. La sincronización requiere que los AAR estén compilados e incluidos en el APK.", true)
			_add_action("ABRIR EDITOR VISUAL DE CONTROLES", _open_controller_editor)
		"Rendimiento":
			_add_engine_toggle("Salto de fotogramas", "frame_skip", 1)
			if OS.get_name() == "Android":
				_add_engine_choice("Renderizador", "gpu_api", ["Vulkan", "OpenGL ES"], [0, 1], 0)
			else:
				_add_engine_choice("Renderizador", "gpu_api", ["Vulkan", "OpenGL", "Automático"], [0, 1, 2], 0)
			_add_engine_toggle("Renderizado en segundo núcleo", "render_thread", 1)
			_add_engine_toggle("Medir el tiempo de GPU (diagnóstico)", "gpu_time_probe", 0)
			_add_engine_choice("Movimiento fluido", "interp", ["Desactivado · 30 imágenes", "60 imágenes", "120 imágenes", "240 imágenes"], [0, 1, 2, 3], 0)
			_add_engine_toggle("Caché persistente de texturas", "tex_cache", 0)
			_add_note("El renderizador, el hilo de renderizado y la caché pueden requerir reiniciar el juego. El diagnóstico de GPU puede provocar pequeños tirones.")
		"Interfaz":
			_add_engine_choice("Estilo del HUD", "hud_layout", ["En los bordes", "Barras de vida extendidas", "Centrado · estilo 4:3"], [0, 1, 2], 0)
			_add_menu_layout_choice()
			_add_engine_choice("Barras laterales", "side_bars", ["Negras", "Borde", "Paneles de personajes"], [0, 1, 2], 0)
			_add_note("Las opciones de fuentes y tipografías dependen del catálogo nativo del juego.")
		"Idioma":
			_add_language_choice()
			if OS.get_name() == "Android":
				_add_engine_toggle("Mostrar selector de idioma al iniciar", "language_prompt_always", 0)
func _add_internal_resolution_slider() -> void:
	var steps := [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 20, 24, 28, 32]
	var legacy := LauncherRuntimeService.get_setting_int("scale", 1)
	var saved := LauncherRuntimeService.get_setting_int("scale_q", legacy * 4)
	var selected := 0
	var distance := 999999
	for i in range(steps.size()):
		var current_distance: int = abs(steps[i] - saved)
		if current_distance < distance:
			distance = current_distance
			selected = i
	var row := VBoxContainer.new()
	var caption := Label.new()
	caption.text = "Resolución interna: %.2fx" % (float(steps[selected]) / 4.0)
	row.add_child(caption)
	var slider := HSlider.new()
	slider.min_value = 0
	slider.max_value = steps.size() - 1
	slider.step = 1
	slider.value = selected
	slider.custom_minimum_size.y = 36
	row.add_child(slider)
	content_items.add_child(row)
	slider.value_changed.connect(func(value: float):
		var q: int = int(steps[clampi(int(round(value)), 0, steps.size() - 1)])
		caption.text = "Resolución interna: %.2fx" % (float(q) / 4.0)
		LauncherKernel.dispatch_action("settings.save", {"key": "scale_q", "value": q})
		LauncherKernel.dispatch_action("settings.save", {"key": "scale", "value": maxi(1, int(q / 4))})
	)

func _add_menu_layout_choice() -> void:
	var wide := LauncherRuntimeService.get_setting_int("menus_wide", 0)
	var four_three := LauncherRuntimeService.get_setting_int("menus_43", 0)
	var current := 2 if wide != 0 else (1 if four_three != 0 else 0)
	var row := VBoxContainer.new()
	var caption := Label.new()
	caption.text = "Presentación de los menús"
	row.add_child(caption)
	var picker := OptionButton.new()
	picker.custom_minimum_size.y = 44
	for option in ["Estirados", "Proporción 4:3", "Panorámicos · beta"]:
		picker.add_item(option)
	picker.select(current)
	row.add_child(picker)
	content_items.add_child(row)
	picker.item_selected.connect(func(index: int):
		LauncherKernel.dispatch_action("settings.save", {"key": "menus_43", "value": 1 if index == 1 else 0})
		LauncherKernel.dispatch_action("settings.save", {"key": "menus_wide", "value": 1 if index == 2 else 0})
	)

func _add_language_choice() -> void:
	var saved := str(LauncherRuntimeService.get_engine_settings().get("menu_lang", '"en"')).replace('"', "")
	var languages := LauncherRuntimeService.get_available_ui_languages()
	var row := VBoxContainer.new()
	var caption := Label.new()
	caption.text = "Idioma del juego"
	row.add_child(caption)
	var picker := OptionButton.new()
	picker.custom_minimum_size.y = 44
	picker.add_item("English · original")
	var locales := ["en"]
	var selected := 0
	for language in languages:
		var locale := str(language.get("locale", ""))
		if locale.is_empty() or locales.has(locale):
			continue
		locales.append(locale)
		picker.add_item(str(language.get("name", locale)))
		if locale == saved:
			selected = locales.size() - 1
	picker.select(selected)
	row.add_child(picker)
	content_items.add_child(row)
	picker.item_selected.connect(func(index: int):
		if index >= 0 and index < locales.size():
			LauncherKernel.dispatch_action("settings.save_text", {"key": "menu_lang", "value": locales[index]})
	)
	if languages.is_empty():
		_add_note("No se encontraron paquetes de idioma adicionales en gamedata/translations/ui.")

func _add_engine_slider(label: String, key: String, minimum: int, maximum: int, fallback: int, step: int = 1, suffix: String = "", quarter_scale: bool = false) -> void:
	var row := VBoxContainer.new()
	row.add_theme_constant_override("separation", 4)
	var caption := Label.new()
	var current := LauncherRuntimeService.get_setting_int(key, fallback)
	caption.text = "%s: %d%s" % [label, current, suffix]
	row.add_child(caption)
	var slider := HSlider.new()
	slider.min_value = minimum
	slider.max_value = maximum
	slider.step = step
	slider.value = clampi(current, minimum, maximum)
	slider.custom_minimum_size.y = 36
	row.add_child(slider)
	content_items.add_child(row)
	slider.value_changed.connect(func(value: float):
		var selected := int(round(value))
		caption.text = "%s: %d%s" % [label, selected, suffix]
		if quarter_scale:
			LauncherKernel.dispatch_action("settings.save", {"key": "scale_q", "value": selected})
			LauncherKernel.dispatch_action("settings.save", {"key": "scale", "value": maxi(1, int(selected / 4))})
		else:
			LauncherKernel.dispatch_action("settings.save", {"key": key, "value": selected})
	)

func _add_engine_toggle(label: String, key: String, fallback: int) -> void:
	var toggle := CheckButton.new()
	toggle.text = label
	toggle.button_pressed = LauncherRuntimeService.get_setting_int(key, fallback) != 0
	toggle.custom_minimum_size.y = 44
	content_items.add_child(toggle)
	toggle.toggled.connect(func(enabled: bool):
		LauncherKernel.dispatch_action("settings.save", {"key": key, "value": 1 if enabled else 0})
	)

func _add_effect_toggle(label: String, mask: int) -> void:
	var flags := LauncherRuntimeService.get_setting_int("fx_off", 0)
	var toggle := CheckButton.new()
	toggle.text = label
	toggle.button_pressed = (flags & mask) == 0
	toggle.custom_minimum_size.y = 44
	content_items.add_child(toggle)
	toggle.toggled.connect(func(enabled: bool):
		var current := LauncherRuntimeService.get_setting_int("fx_off", 0)
		current = (current & ~mask) if enabled else (current | mask)
		LauncherKernel.dispatch_action("settings.save", {"key": "fx_off", "value": current})
	)

func _add_engine_choice(label: String, key: String, options: Array, values: Array, fallback: int) -> void:
	var row := VBoxContainer.new()
	var caption := Label.new()
	caption.text = label
	row.add_child(caption)
	var picker := OptionButton.new()
	picker.custom_minimum_size.y = 44
	var current := LauncherRuntimeService.get_setting_int(key, fallback)
	var selected := 0
	for i in range(options.size()):
		picker.add_item(str(options[i]))
		if i < values.size() and int(values[i]) == current:
			selected = i
	picker.select(selected)
	row.add_child(picker)
	content_items.add_child(row)
	picker.item_selected.connect(func(index: int):
		if index >= 0 and index < values.size():
			LauncherKernel.dispatch_action("settings.save", {"key": key, "value": int(values[index])})
	)

func _add_engine_text_input(label: String, key: String, fallback: String) -> void:
	var caption := Label.new()
	caption.text = label
	content_items.add_child(caption)
	var input := LineEdit.new()
	var values := LauncherRuntimeService.get_engine_settings()
	input.text = str(values.get(key, '"' + fallback + '"')).trim_prefix('"').trim_suffix('"')
	input.custom_minimum_size.y = 44
	content_items.add_child(input)
	var save := Button.new()
	save.text = "GUARDAR"
	save.custom_minimum_size.y = 44
	content_items.add_child(save)
	save.pressed.connect(func(): LauncherKernel.dispatch_action("settings.save_text", {"key": key, "value": input.text}))

func _on_runtime_status(message: String, success: bool) -> void:
	footer_status.text = message
	footer_status.add_theme_color_override("font_color", Color("#8fe0a6") if success else Color("#ff9a91"))
	LauncherKernel.publish_status(message)

func _show_advanced_menu() -> void:
	if not _suppress_history:
		history.append(current_screen)
	current_screen = "advanced"
	_set_screen("Avanzado", "Información, diagnóstico y registros.")
	_add_menu("Info", func(): _show_section("Info", "Información del launcher Godot y del port DragonLR."))
	_add_menu("Debug", _show_debug)
	_add_menu("Historial", _show_install_history)
	_mount_screen(ADVANCED_SCREEN)

func _show_install_history() -> void:
	_show_section("Historial", "Registro real del instalador de PC.")
	var log_path := LauncherRuntimeService.get_game_root().path_join("install.log")
	if not FileAccess.file_exists(log_path):
		_add_note("Todavía no existe install.log. Se creará cuando se ejecute el instalador.")
		return
	var file_text := FileAccess.get_file_as_string(log_path)
	var preview := file_text.right(12000)
	var label := Label.new()
	label.text = preview
	label.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	label.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	content_items.add_child(label)
	_add_action("ABRIR REGISTRO COMPLETO", func(): LauncherKernel.dispatch_action("system.open_log", {}))

func _show_debug() -> void:
	_show_section("Debug", "Diagnóstico de la instalación y del entorno de ejecución.")
	_add_note(LauncherRuntimeService.get_debug_report())
	_add_action("COPIAR INFORME", func():
		DisplayServer.clipboard_set(LauncherRuntimeService.get_debug_report())
		_add_note("Informe copiado al portapapeles.", true)
	)
	if LauncherRuntimeService.can_use_desktop_files():
		_add_action("ABRIR CARPETA DEL JUEGO", func(): LauncherKernel.dispatch_action("system.open_folder", {}))

func _show_section(title: String, description: String) -> void:
	current_section = title
	content_title.text = title
	content_description.text = description
	_clear(content_items)

func _show_message(title: String, message: String) -> void:
	content_title.text = title
	content_description.text = message
	_clear(content_items)
	_add_note("Esta acción todavía no está disponible en la plataforma actual.", true)
	_add_action("ENTENDIDO", _restore_current_screen)

func _restore_current_screen() -> void:
	_suppress_history = true
	match current_screen:
		"home": _show_home()
		"game": _show_game_menu()
		"start": _show_start_menu()
		"install": _show_install_wizard()
		"mods": _show_mods_menu()
		"settings": _show_settings_menu()
		"advanced": _show_advanced_menu()
		_: _show_game_menu()
	_suppress_history = false

func _go_back() -> void:
	if current_screen == "home":
		return
	if current_section != "":
		current_section = ""
		_restore_current_screen()
		return
	if history.is_empty():
		_show_home()
		return
	var previous: String = history.pop_back()
	_suppress_history = true
	match previous:
		"home": _show_home()
		"game": _show_game_menu()
		"start": _show_start_menu()
		"install": _show_install_wizard()
		"mods": _show_mods_menu()
		"settings": _show_settings_menu()
		"advanced": _show_advanced_menu()
		_: _show_game_menu()
	_suppress_history = false


func _open_controller_editor() -> void:
	get_tree().change_scene_to_file("res://screens/ControllerEditor.tscn")
