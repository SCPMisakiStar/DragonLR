extends Control

const CONTROL_BUTTON: PackedScene = preload("res://components/VirtualControlButton.tscn")
const PROFILE_FILE := "user://dragonlr_controller_profiles.json"
const DESIGN_SIZE := Vector2(660.0, 430.0)

@onready var profile_select: OptionButton = $Margin/Root/Header/ProfileSelect
@onready var control_type: OptionButton = $Margin/Root/MainArea/Palette/PaletteMargin/PaletteColumn/ControlType
@onready var canvas: Control = $Margin/Root/MainArea/CanvasPanel/CanvasMargin/ControlCanvas
@onready var profile_name: LineEdit = $Margin/Root/MainArea/Palette/PaletteMargin/PaletteColumn/NewProfileName
@onready var selected_info: Label = $Margin/Root/Footer/SelectedInfo

var profiles: Dictionary = {}
var themes: Dictionary = {}
var active_profile := ""
var theme_select: OptionButton
var fill_picker: ColorPickerButton
var border_picker: ColorPickerButton
var pressed_picker: ColorPickerButton
var opacity_slider: HSlider
var border_slider: HSlider
var shape_select: OptionButton
var selected_button: Button
var drag_offset := Vector2.ZERO
var is_dragging := false
var control_definitions := {
	"FLECHA ARRIBA": {"label":"↑", "action":"dpad_up", "button":11, "axis":-1, "stick":false, "size":Vector2(46,46)},
	"FLECHA ABAJO": {"label":"↓", "action":"dpad_down", "button":12, "axis":-1, "stick":false, "size":Vector2(46,46)},
	"FLECHA IZQUIERDA": {"label":"←", "action":"dpad_left", "button":13, "axis":-1, "stick":false, "size":Vector2(46,46)},
	"FLECHA DERECHA": {"label":"→", "action":"dpad_right", "button":14, "axis":-1, "stick":false, "size":Vector2(46,46)},
	"STICK IZQ.": {"label":"L", "action":"left_stick", "button":-1, "axis":0, "stick":true, "size":Vector2(76,76)},
	"STICK DER.": {"label":"R", "action":"right_stick", "button":-1, "axis":2, "stick":true, "size":Vector2(76,76)},
	"□ CUADRADO": {"label":"□", "action":"square", "button":2, "axis":-1, "stick":false, "size":Vector2(58,58)},
	"△ TRIÁNGULO": {"label":"△", "action":"triangle", "button":3, "axis":-1, "stick":false, "size":Vector2(58,58)},
	"○ CÍRCULO": {"label":"○", "action":"circle", "button":1, "axis":-1, "stick":false, "size":Vector2(58,58)},
	"× EQUIS": {"label":"×", "action":"cross", "button":0, "axis":-1, "stick":false, "size":Vector2(58,58)},
	"L1": {"label":"L1", "action":"l1", "button":9, "axis":-1, "stick":false, "size":Vector2(58,46)},
	"R1": {"label":"R1", "action":"r1", "button":10, "axis":-1, "stick":false, "size":Vector2(58,46)},
	"L2": {"label":"L2", "action":"l2", "button":-1, "axis":4, "stick":false, "size":Vector2(58,46)},
	"R2": {"label":"R2", "action":"r2", "button":-1, "axis":5, "stick":false, "size":Vector2(58,46)},
	"L3": {"label":"L3", "action":"l3", "button":7, "axis":-1, "stick":false, "size":Vector2(58,46)},
	"R3": {"label":"R3", "action":"r3", "button":8, "axis":-1, "stick":false, "size":Vector2(58,46)},
	"SELECT": {"label":"SELECT", "action":"select", "button":4, "axis":-1, "stick":false, "size":Vector2(76,42)},
	"START": {"label":"START", "action":"start", "button":6, "axis":-1, "stick":false, "size":Vector2(76,42)}
}

func _ready() -> void:
	_style_panels()
	_setup_control_palette()
	_setup_theme_editor()
	_load_profiles()
	_seed_profiles()
	_refresh_profile_list()
	profile_select.item_selected.connect(_on_profile_selected)
	$Margin/Root/MainArea/Palette/PaletteMargin/PaletteColumn/AddControl.pressed.connect(_add_selected_control)
	$Margin/Root/MainArea/Palette/PaletteMargin/PaletteColumn/CreateProfile.pressed.connect(_create_profile)
	$Margin/Root/Footer/Smaller.pressed.connect(func(): _resize_selected(0.9))
	$Margin/Root/Footer/Larger.pressed.connect(func(): _resize_selected(1.1))
	$Margin/Root/Footer/DeleteControl.pressed.connect(_delete_selected)
	$Margin/Root/Footer/CopyProfile.pressed.connect(_copy_theme)
	$Margin/Root/Footer/ExportTheme.pressed.connect(_export_theme)
	$Margin/Root/Footer/SaveProfile.pressed.connect(_save_profiles)
	$Margin/Root/Footer/Back.pressed.connect(func(): get_tree().change_scene_to_file("res://Main.tscn"))
	if not profiles.is_empty():
		active_profile = "DualShock 2" if profiles.has("DualShock 2") else profiles.keys()[0]
		_refresh_profile_list()
	call_deferred("_refresh_canvas")

func _style_panels() -> void:
	for path in ["Margin/Root/MainArea/Palette", "Margin/Root/MainArea/CanvasPanel"]:
		var panel := get_node(path) as PanelContainer
		var style := StyleBoxFlat.new()
		style.bg_color = Color("#101a29")
		style.border_color = Color("#34445a")
		style.set_border_width_all(1)
		style.set_corner_radius_all(9)
		panel.add_theme_stylebox_override("panel", style)

func _setup_control_palette() -> void:
	for key in control_definitions.keys():
		control_type.add_item(key)

func _seed_profiles() -> void:
	var presets := {
		"DragonLR Style": {"fill":"#173B2D", "border":"#4FE39A", "pressed":"#2A8C61", "text":"#E8FFF3", "opacity":0.72, "border_width":3.0, "shape":"circle"},
		"DualShock clásico": {"fill":"#263246", "border":"#A8B7CB", "pressed":"#4B607A", "text":"#F4F6FA", "opacity":0.55, "border_width":2.0, "shape":"circle"},
		"Minimalista": {"fill":"#101318", "border":"#E4E8EF", "pressed":"#303946", "text":"#FFFFFF", "opacity":0.38, "border_width":1.5, "shape":"rounded"}
	}
	for preset in presets:
		if not themes.has(preset):
			themes[preset] = presets[preset].duplicate(true)
	if profiles.is_empty():
		profiles["DualShock 1"] = _make_dualshock_profile(false)
		profiles["DualShock 2"] = _make_dualshock_profile(false)
		profiles["DualShock 4"] = _make_dualshock_profile(true)
		profiles["DragonLR Style"] = _make_dualshock_profile(true)
	if not themes.has("DragonLR Style"):
		themes["DragonLR Style"] = presets["DragonLR Style"].duplicate(true)
	for profile in profiles:
		if not themes.has(profile):
			themes[profile] = presets["DragonLR Style"].duplicate(true)

func _make_dualshock_profile(_modern: bool) -> Array:
	var layout: Array = []
	layout.append(_entry("FLECHA ARRIBA", 0.143, 0.245))
	layout.append(_entry("FLECHA ABAJO", 0.143, 0.435))
	layout.append(_entry("FLECHA IZQUIERDA", 0.081, 0.340))
	layout.append(_entry("FLECHA DERECHA", 0.205, 0.340))
	layout.append(_entry("STICK IZQ.", 0.236, 0.740))
	layout.append(_entry("STICK DER.", 0.635, 0.800))
	layout.append(_entry("□ CUADRADO", 0.824, 0.500))
	layout.append(_entry("△ TRIÁNGULO", 0.824, 0.370))
	layout.append(_entry("○ CÍRCULO", 0.908, 0.500))
	layout.append(_entry("× EQUIS", 0.824, 0.630))
	layout.append(_entry("L2", 0.078, 0.090))
	layout.append(_entry("L1", 0.196, 0.090))
	layout.append(_entry("R2", 0.922, 0.090))
	layout.append(_entry("R1", 0.804, 0.090))
	layout.append(_entry("L3", 0.065, 0.900))
	layout.append(_entry("R3", 0.935, 0.900))
	layout.append(_entry("SELECT", 0.409, 0.920))
	layout.append(_entry("START", 0.591, 0.920))
	return layout

func _entry(kind: String, x: float, y: float) -> Dictionary:
	var definition: Dictionary = control_definitions[kind]
	return {"kind":kind, "x":x, "y":y, "w":definition.size.x, "h":definition.size.y, "action":definition.action, "button":definition.button, "axis":definition.axis, "stick":definition.stick}

func _refresh_profile_list() -> void:
	profile_select.clear()
	for name in profiles.keys():
		profile_select.add_item(name)
	var index := profiles.keys().find(active_profile)
	if index >= 0:
		profile_select.select(index)
	_sync_theme_editor()

func _on_profile_selected(index: int) -> void:
	if index < 0 or index >= profile_select.item_count:
		return
	_capture_canvas()
	active_profile = profile_select.get_item_text(index)
	_sync_theme_editor()
	_refresh_canvas()

func _refresh_canvas() -> void:
	for child in canvas.get_children():
		if child.name != "CanvasLabel":
			child.queue_free()
	selected_button = null
	if not profiles.has(active_profile):
		return
	var layout: Array = profiles[active_profile]
	for item in layout:
		if not control_definitions.has(str(item.get("kind", ""))):
			continue
		_create_control_node(item)
	_update_selected_info()

func _create_control_node(item: Dictionary) -> void:
	var button := CONTROL_BUTTON.instantiate() as Button
	button.text = str(control_definitions[item.kind].label)
	button.tooltip_text = str(item.kind) + " · acción: " + str(item.action)
	button.custom_minimum_size = Vector2(float(item.w), float(item.h))
	button.size = button.custom_minimum_size
	button.position = Vector2(float(item.x) * canvas.size.x, float(item.y) * canvas.size.y)
	button.set_meta("kind", item.kind)
	button.set_meta("action", item.action)
	canvas.add_child(button)
	_apply_theme_to_button(button)
	button.gui_input.connect(_on_control_gui_input.bind(button))
	button.pressed.connect(_select_control.bind(button))

func _select_control(button: Button) -> void:
	selected_button = button
	_update_selected_info()

func _on_control_gui_input(event: InputEvent, button: Button) -> void:
	if event is InputEventMouseButton and event.button_index == MOUSE_BUTTON_LEFT:
		if event.pressed:
			_begin_drag(button, button.get_global_mouse_position())
		else:
			is_dragging = false
	elif event is InputEventMouseMotion and is_dragging and selected_button == button:
		_move_drag(button, button.get_global_mouse_position())
	elif event is InputEventScreenTouch:
		if event.pressed:
			_begin_drag(button, event.position)
		else:
			is_dragging = false
	elif event is InputEventScreenDrag and is_dragging and selected_button == button:
		_move_drag(button, event.position)

func _begin_drag(button: Button, pointer_position: Vector2) -> void:
	selected_button = button
	is_dragging = true
	var local_pointer := canvas.get_global_transform().affine_inverse() * pointer_position
	drag_offset = local_pointer - button.position
	_update_selected_info()

func _move_drag(button: Button, pointer_position: Vector2) -> void:
	var local_pointer := canvas.get_global_transform().affine_inverse() * pointer_position
	button.position = Vector2(
		clampf(local_pointer.x - drag_offset.x, 0.0, maxf(0.0, canvas.size.x - button.size.x)),
		clampf(local_pointer.y - drag_offset.y, 0.0, maxf(0.0, canvas.size.y - button.size.y))
	)
	_capture_canvas()

func _add_selected_control() -> void:
	if active_profile == "":
		return
	var kind := control_type.get_item_text(control_type.selected)
	if not control_definitions.has(kind):
		return
	for existing in profiles[active_profile]:
		if str(existing.get("kind", "")) == kind:
			selected_info.text = "Ese control nativo ya está en este perfil."
			return
	var item := _entry(kind, 0.46, 0.50)
	var layout: Array = profiles[active_profile]
	layout.append(item)
	profiles[active_profile] = layout
	_refresh_canvas()
	if canvas.get_child_count() > 1:
		_select_control(canvas.get_child(canvas.get_child_count() - 1) as Button)

func _resize_selected(factor: float) -> void:
	if selected_button == null or not is_instance_valid(selected_button):
		return
	var new_size := selected_button.size * factor
	new_size.x = clampf(new_size.x, 32.0, 150.0)
	new_size.y = clampf(new_size.y, 32.0, 150.0)
	selected_button.custom_minimum_size = new_size
	selected_button.size = new_size
	_capture_canvas()

func _delete_selected() -> void:
	selected_info.text = "Las asignaciones nativas no se eliminan ni se cambian desde este editor."

func _capture_canvas() -> void:
	if active_profile == "":
		return
	var layout: Array = []
	for child in canvas.get_children():
		if child is Button and child.has_meta("kind"):
			var button := child as Button
			layout.append({
				"kind":button.get_meta("kind"),
				"action":button.get_meta("action"),
				"x":button.position.x / maxf(canvas.size.x, 1.0),
				"y":button.position.y / maxf(canvas.size.y, 1.0),
				"w":button.size.x,
				"h":button.size.y,
				"button":control_definitions[str(button.get_meta("kind"))].button,
				"axis":control_definitions[str(button.get_meta("kind"))].axis,
				"stick":control_definitions[str(button.get_meta("kind"))].stick
			})
	profiles[active_profile] = layout

func _setup_theme_editor() -> void:
	var column := $Margin/Root/MainArea/Palette/PaletteMargin/PaletteColumn
	var title := Label.new()
	title.text = "DISEÑO VISUAL"
	title.add_theme_color_override("font_color", Color("#4FE39A"))
	column.add_child(title)
	theme_select = OptionButton.new()
	for preset in ["DragonLR Style", "DualShock clásico", "Minimalista"]:
		theme_select.add_item(preset)
	column.add_child(theme_select)
	fill_picker = ColorPickerButton.new()
	fill_picker.text = "Color del botón"
	column.add_child(fill_picker)
	border_picker = ColorPickerButton.new()
	border_picker.text = "Color del borde"
	column.add_child(border_picker)
	pressed_picker = ColorPickerButton.new()
	pressed_picker.text = "Color al pulsar"
	column.add_child(pressed_picker)
	var opacity_label := Label.new()
	opacity_label.text = "Transparencia"
	column.add_child(opacity_label)
	opacity_slider = HSlider.new()
	opacity_slider.min_value = 0.15
	opacity_slider.max_value = 1.0
	opacity_slider.step = 0.05
	column.add_child(opacity_slider)
	var border_label := Label.new()
	border_label.text = "Grosor del borde"
	column.add_child(border_label)
	border_slider = HSlider.new()
	border_slider.min_value = 1.0
	border_slider.max_value = 8.0
	border_slider.step = 0.5
	column.add_child(border_slider)
	shape_select = OptionButton.new()
	shape_select.add_item("Circular")
	shape_select.add_item("Cuadrado")
	shape_select.add_item("Redondeado")
	column.add_child(shape_select)
	for control in [title, theme_select, fill_picker, border_picker, pressed_picker, opacity_label, opacity_slider, border_label, border_slider, shape_select]:
		column.move_child(control, column.get_node("Hint").get_index())
	theme_select.item_selected.connect(_on_theme_preset_selected)
	fill_picker.color_changed.connect(_on_theme_color_changed)
	border_picker.color_changed.connect(_on_theme_color_changed)
	pressed_picker.color_changed.connect(_on_theme_color_changed)
	opacity_slider.value_changed.connect(_on_theme_opacity_changed)
	border_slider.value_changed.connect(_on_theme_border_changed)
	shape_select.item_selected.connect(_on_theme_shape_changed)

func _active_theme() -> Dictionary:
	if not themes.has(active_profile):
		themes[active_profile] = themes["DragonLR Style"].duplicate(true)
	return themes[active_profile]

func _sync_theme_editor() -> void:
	if theme_select == null or not themes.has(active_profile):
		return
	var theme: Dictionary = _active_theme()
	fill_picker.color = Color.from_string(str(theme.fill), Color("#173B2D"))
	border_picker.color = Color.from_string(str(theme.border), Color("#4FE39A"))
	pressed_picker.color = Color.from_string(str(theme.pressed), Color("#2A8C61"))
	opacity_slider.value = float(theme.opacity)
	border_slider.value = float(theme.border_width)
	var shape_names := ["circle", "square", "rounded"]
	shape_select.select(maxi(0, shape_names.find(str(theme.shape))))

func _on_theme_preset_selected(index: int) -> void:
	var preset := theme_select.get_item_text(index)
	if not themes.has(preset):
		return
	themes[active_profile] = themes[preset].duplicate(true)
	_sync_theme_editor()
	_refresh_canvas()

func _on_theme_color_changed(_color: Color) -> void:
	var theme := _active_theme()
	theme.fill = fill_picker.color.to_html(false)
	theme.border = border_picker.color.to_html(false)
	theme.pressed = pressed_picker.color.to_html(false)
	themes[active_profile] = theme
	_refresh_canvas()

func _on_theme_opacity_changed(value: float) -> void:
	var theme := _active_theme()
	theme.opacity = value
	themes[active_profile] = theme
	_refresh_canvas()

func _on_theme_border_changed(value: float) -> void:
	var theme := _active_theme()
	theme.border_width = value
	themes[active_profile] = theme
	_refresh_canvas()

func _on_theme_shape_changed(index: int) -> void:
	var theme := _active_theme()
	theme.shape = ["circle", "square", "rounded"][index]
	themes[active_profile] = theme
	_refresh_canvas()

func _apply_theme_to_button(button: Button) -> void:
	var theme := _active_theme()
	var normal := StyleBoxFlat.new()
	var fill_color := Color.from_string(str(theme.fill), Color("#173B2D"))
	fill_color.a = float(theme.opacity)
	normal.bg_color = fill_color
	normal.border_color = Color.from_string(str(theme.border), Color("#4FE39A"))
	normal.set_border_width_all(int(float(theme.border_width)))
	normal.corner_radius_top_left = 24 if theme.shape == "rounded" else (0 if theme.shape == "square" else 40)
	normal.corner_radius_top_right = normal.corner_radius_top_left
	normal.corner_radius_bottom_left = normal.corner_radius_top_left
	normal.corner_radius_bottom_right = normal.corner_radius_top_left
	var pressed := normal.duplicate()
	pressed.bg_color = Color.from_string(str(theme.pressed), Color("#2A8C61"))
	button.add_theme_stylebox_override("normal", normal)
	button.add_theme_stylebox_override("hover", pressed)
	button.add_theme_stylebox_override("pressed", pressed)
	button.add_theme_color_override("font_color", Color.from_string(str(theme.text), Color.WHITE))
	button.add_theme_color_override("font_hover_color", Color.WHITE)
	button.add_theme_color_override("font_pressed_color", Color.WHITE)

func _export_theme() -> void:
	var layout: Array = []
	_capture_canvas()
	for item in profiles.get(active_profile, []):
		layout.append({"button":int(item.get("button", -1)), "axis":int(item.get("axis", -1)), "stick":bool(item.get("stick", false)), "x":float(item.get("x", 0.5)), "y":float(item.get("y", 0.5)), "r":maxf(float(item.get("w", 58.0)), float(item.get("h", 58.0))) / (2.0 * DESIGN_SIZE.y)})
	var payload := {"format":"dragonlr-controller-theme", "version":2, "profile":active_profile, "theme":_active_theme().duplicate(true), "layout":layout}
	var file := FileAccess.open("user://controller_theme.json", FileAccess.WRITE)
	if file == null:
		selected_info.text = "No se pudo exportar el tema."
		return
	var json_text := JSON.stringify(payload, "\t")
	file.store_string(json_text)
	file.close()
	if OS.get_name() == "Android":
		if not AndroidBridge.is_ready():
			selected_info.text = "Tema guardado localmente. Falta integrar el plugin Android en el APK."
			return
		if not AndroidBridge.write_controller_theme(json_text):
			selected_info.text = "No se pudo sincronizar el tema con el almacenamiento privado Android."
			return
		selected_info.text = "Tema exportado y sincronizado con TouchControls."
	else:
		selected_info.text = "Tema exportado: user://controller_theme.json"

func _copy_theme() -> void:
	var payload := {"format":"dragonlr-controller-theme", "version":1, "profile":active_profile, "theme":_active_theme()}
	DisplayServer.clipboard_set(JSON.stringify(payload, "\t"))
	selected_info.text = "Diseño visual copiado al portapapeles."

func _create_profile() -> void:
	var name := profile_name.text.strip_edges()
	if name.is_empty():
		selected_info.text = "Escribe un nombre para el perfil nuevo."
		return
	if profiles.has(name):
		selected_info.text = "Ya existe un perfil con ese nombre."
		return
	_capture_canvas()
	var source_theme := _active_theme().duplicate(true)
	profiles[name] = profiles[active_profile].duplicate(true)
	active_profile = name
	themes[name] = source_theme
	profile_name.clear()
	_refresh_profile_list()
	_refresh_canvas()
	selected_info.text = "Perfil creado. Puedes personalizarlo y guardarlo."

func _save_profiles() -> void:
	_capture_canvas()
	var file := FileAccess.open(PROFILE_FILE, FileAccess.WRITE)
	if file == null:
		selected_info.text = "No se pudo guardar el archivo de perfiles."
		return
	file.store_string(JSON.stringify({"version":2, "profiles":profiles, "themes":themes}, "\t"))
	file.close()
	selected_info.text = "Perfiles guardados en " + PROFILE_FILE

func _load_profiles() -> void:
	if not FileAccess.file_exists(PROFILE_FILE):
		return
	var file := FileAccess.open(PROFILE_FILE, FileAccess.READ)
	if file == null:
		return
	var parsed = JSON.parse_string(file.get_as_text())
	file.close()
	if parsed is Dictionary and parsed.get("profiles") is Dictionary:
		profiles = parsed.profiles
		if parsed.get("themes") is Dictionary:
			themes = parsed.themes

func _update_selected_info() -> void:
	if selected_button == null or not is_instance_valid(selected_button):
		selected_info.text = "Selecciona un control para moverlo, cambiar su tamaño o eliminarlo."
	else:
		selected_info.text = str(selected_button.get_meta("kind")) + " · acción: " + str(selected_button.get_meta("action"))
