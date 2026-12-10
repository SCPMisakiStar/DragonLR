extends Control

@export var previous_scene: String = ""
@export var next_scene: String = ""
@export var return_scene: String = "res://ScreenEditor.tscn"

func _ready() -> void:
	var previous_button := get_node_or_null("SafeArea/Root/Footer/Previous") as Button
	var next_button := get_node_or_null("SafeArea/Root/Footer/Next") as Button
	var return_button := get_node_or_null("SafeArea/Root/Footer/Return") as Button
	if previous_button:
		previous_button.disabled = previous_scene.is_empty()
		previous_button.pressed.connect(func(): _open_scene(previous_scene))
	if next_button:
		next_button.disabled = next_scene.is_empty()
		next_button.pressed.connect(func(): _open_scene(next_scene))
	if return_button:
		return_button.pressed.connect(func(): _open_scene(return_scene))

func _open_scene(path: String) -> void:
	if path.is_empty():
		return
	var error := get_tree().change_scene_to_file(path)
	if error != OK:
		push_error("No se pudo abrir la escena de diseño: " + path)
