@tool
extends EditorPlugin

func _enter_tree() -> void:
	add_autoload_singleton("DragonLRAndroidBridge", "res://scripts/platform/android_bridge.gd")

func _exit_tree() -> void:
	remove_autoload_singleton("DragonLRAndroidBridge")
