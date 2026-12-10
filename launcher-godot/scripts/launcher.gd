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

func _ready() -> void:
	_apply_theme()
	back_button.pressed.connect(_go_back)
	LauncherRuntimeService.operation_status.connect(_on_runtime_status)
	_show_home()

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

func _set_screen(title: String, description: String, status: String = "VISTA PREVIA · FUNCIONES NATIVAS AÚN NO CONECTADAS") -> void:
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
	_add_menu("Misc", _show_misc)
	_mount_screen(START_SCREEN)
	_add_action("ABRIR ASISTENTE DE INSTALACIÓN", _show_install_wizard)

func _show_install_wizard() -> void:
	if not _suppress_history:
		history.append(current_screen)
	current_screen = "install"
	_set_screen("Instalación del juego", "Asistente conectado al instalador PC original del repositorio.", "INSTALADOR ORIGINAL · install.py")
	_mount_screen(INSTALL_WIZARD)

func _show_library() -> void:
	_show_section("Biblioteca", "Estado de la instalación que utiliza el launcher.")
	var state := LauncherRuntimeService.get_library_state()
	_add_note(str(state.get("message", "No se pudo consultar la biblioteca.")), true)
	if state.get("available", false):
		_add_note("Carpeta del juego: " + str(state.get("root", "")))
		_add_note("Datos extraídos: " + ("Sí" if state.get("data_exists", false) else "No"))
		if state.get("installed", false):
			_add_action("JUGAR · INICIAR INSTALACIÓN ACTUAL", _launch_selected_game)
		else:
			_add_action("ABRIR ASISTENTE DE INSTALACIÓN", _show_install_wizard)
		_add_action("ABRIR CARPETA DEL JUEGO", func(): LauncherRuntimeService.open_game_folder())
		_add_action("ABRIR REGISTRO DE INSTALACIÓN", func(): LauncherRuntimeService.open_install_log())
	else:
		_add_note("En Android, la biblioteca original usa SharedPreferences, almacenamiento privado y el extractor JNI. Falta conectar ese puente a Godot.")
		_add_action("VOLVER AL ASISTENTE DE INSTALACIÓN", _show_install_wizard)

func _launch_selected_game() -> void:
	LauncherKernel.dispatch_action("game.launch", {})

func _show_misc() -> void:
	_show_section("Misc", "Accesos a las carpetas y registros reales de DragonLR.")
	_add_action("ABRIR CARPETA DE DATOS", func(): LauncherRuntimeService.open_data_folder())
	_add_action("ABRIR REGISTRO install.log", func(): LauncherRuntimeService.open_install_log())
	_add_note("La carpeta abierta corresponde a la raíz detectada del proyecto o instalación.")

func _show_mods_menu() -> void:
	if not _suppress_history:
		history.append(current_screen)
	current_screen = "mods"
	_set_screen("Mods", "Selecciona una categoría para consultar o administrar su contenido.")
	var sections := ["Mods Lua", "Texturas", "Modelos", "Voces", "Escenarios", "Músicas", "Personajes", "Extra"]
	for section in sections:
		_add_menu(section, func(): _show_mod_section(section))
	_mount_screen(MODS_SCREEN)

func _show_mod_section(section: String) -> void:
	_show_section(section, "Administración de contenido de la categoría %s." % section)
	_add_note("Carpeta de destino prevista: gamedata/mods")
	match section:
		"Mods Lua":
			_add_note("Formato esperado: archivos .lua y carpetas de mods con mod.lua.")
		"Texturas":
			_add_note("Se esperan recursos binarios compatibles con el cargador nativo; PNG/JPG no se convierten automáticamente.")
		"Modelos", "Personajes":
			_add_note("Los recursos deben respetar los formatos y manifiestos admitidos por DragonLR.")
		"Voces":
			_add_note("Se requieren recursos de audio compatibles con las rutas del juego.")
		"Escenarios":
			_add_note("Formatos previstos: .unk y manifiesto maps.txt.")
		"Músicas":
			_add_note("Formatos previstos: MP3, WAV, FLAC, ADX y M4A.")
		"Extra":
			_add_note("Módulos adicionales y herramientas opcionales.")
			_add_action("DRAGON ENVIRONMENT", func(): _show_message("Dragon Environment", "El listado de versiones, descarga y verificación SHA-1 se conectarán después."))
	_add_action("AÑADIR ARCHIVO(S)", func(): _show_message("Importar archivos", "Pendiente: ACTION_OPEN_DOCUMENT de Android y copia segura a la carpeta de mods."))
	_add_action("AÑADIR CARPETA COMPLETA", func(): _show_message("Importar carpeta", "Pendiente: ACTION_OPEN_DOCUMENT_TREE y permisos persistentes de Android."))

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
	_show_section(category, "Vista previa de los ajustes de %s." % category.to_lower())
	match category:
		"Pantalla":
			_add_preview_slider("Calidad de escenarios", 100, 0, 100)
			_add_preview_toggle("Filtrado 2D suave")
			_add_preview_toggle("Sincronización vertical")
			_add_note("Resolución interna y proporción se conectarán al archivo de ajustes del motor.")
		"Efectos":
			_add_preview_slider("Reducción de efectos", 100, 0, 100)
			for item in ["Contorno", "Tinte translúcido", "Tinte de profundidad", "Resplandor", "Desenfoque de distancia", "Desenfoque de movimiento", "Clima"]:
				_add_preview_toggle(item)
		"Sonido":
			for item in ["Música", "Efectos", "Voces", "Sonidos del escenario"]:
				_add_preview_slider(item, 100, 0, 200)
		"Controles":
			_add_preview_toggle("Mostrar controles táctiles")
			_add_preview_slider("Tamaño de botones", 100, 80, 120)
			_add_preview_slider("Opacidad", 48, 20, 90)
			_add_note("Puedes diseñar distribuciones táctiles para distintos mandos desde el editor visual.", true)
			_add_action("ABRIR EDITOR VISUAL DE CONTROLES", _open_controller_editor)
		"Rendimiento":
			_add_preview_toggle("Salto de fotogramas")
			_add_preview_toggle("Hilo de renderizado")
			_add_preview_toggle("Caché persistente de texturas", false)
			_add_note("Renderizador, interpolación y diagnósticos requieren integración con el motor nativo.")
		"Interfaz":
			_add_preview_toggle("Mostrar indicadores")
			_add_preview_toggle("Menú compacto")
		"Idioma":
			_add_note("Español", true)
			_add_note("La selección de idioma se implementará con archivos de traducción.")

func _show_advanced_menu() -> void:
	if not _suppress_history:
		history.append(current_screen)
	current_screen = "advanced"
	_set_screen("Avanzado", "Información, diagnóstico y registros.")
	_add_menu("Info", func(): _show_section("Info", "Información del launcher Godot y del port DragonLR."))
	_add_menu("Debug", _show_debug)
	_add_menu("Historial", func(): _show_section("Historial", "Los registros de sesión aparecerán aquí al conectar DiagnosticsManager."))
	_mount_screen(ADVANCED_SCREEN)

func _show_debug() -> void:
	_show_section("Debug", "Información de diagnóstico de la aplicación.")
	_add_note("Motor de interfaz: Godot 4")
	_add_note("Plataforma: " + OS.get_name())
	_add_note("Versión Godot: " + Engine.get_version_info().string)
	_add_action("COPIAR INFORME", func(): _show_message("Diagnóstico", "El informe completo de dispositivo se implementará en la integración Android."))

func _show_section(title: String, description: String) -> void:
	current_section = title
	content_title.text = title
	content_description.text = description
	_clear(content_items)

func _show_message(title: String, message: String) -> void:
	content_title.text = title
	content_description.text = message
	_clear(content_items)
	_add_note("Esta acción todavía no está conectada al sistema Android.", true)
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
