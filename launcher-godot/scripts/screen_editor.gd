extends Control

const SCENES := [
	["Inicio", "res://screens/editable/HomeDesign.tscn"],
	["Budokai Tenkaichi 3", "res://screens/editable/GameDesign.tscn"],
	["Empezar", "res://screens/editable/StartDesign.tscn"],
	["Instalación", "res://screens/editable/InstallDesign.tscn"],
	["Mods", "res://screens/editable/ModsDesign.tscn"],
	["Opciones", "res://screens/editable/OptionsDesign.tscn"],
	["Avanzado", "res://screens/editable/AdvancedDesign.tscn"],
	["Controles", "res://screens/editable/ControllerDesign.tscn"]
]

func _ready() -> void:
	var list := get_node("SafeArea/Root/SceneList") as VBoxContainer
	for entry in SCENES:
		var button := Button.new()
		button.text = str(entry[0]) + "  ›"
		button.custom_minimum_size = Vector2(0, 48)
		button.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		list.add_child(button)
		var scene_path := str(entry[1])
		button.pressed.connect(func(): _open_scene(scene_path))

func _open_scene(path: String) -> void:
	var error := get_tree().change_scene_to_file(path)
	if error != OK:
		push_error("No se pudo abrir la escena: " + path)
