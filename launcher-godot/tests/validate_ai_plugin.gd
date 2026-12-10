extends SceneTree

func _initialize() -> void:
	var plugin_script: Script = load("res://addons/dragonlr_ai_assistant/plugin.gd")
	if plugin_script == null:
		push_error("DragonLR AI Assistant: no se pudo cargar el script del complemento.")
		quit(1)
		return
	print("DragonLR AI Assistant: script GDScript cargado correctamente.")
	quit(0)
