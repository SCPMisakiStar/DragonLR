@tool
extends EditorPlugin

var _android_export_plugin: EditorExportPlugin

func _enter_tree() -> void:
	_android_export_plugin = DragonLRAndroidExportPlugin.new()
	add_export_plugin(_android_export_plugin)

func _exit_tree() -> void:
	if _android_export_plugin != null:
		remove_export_plugin(_android_export_plugin)
		_android_export_plugin = null

class DragonLRAndroidExportPlugin extends EditorExportPlugin:
	func _supports_platform(platform: EditorExportPlatform) -> bool:
		return platform is EditorExportPlatformAndroid

	func _get_name() -> String:
		return "DragonLRAndroid"

	func _get_android_libraries(_platform: EditorExportPlatform, debug: bool) -> PackedStringArray:
		var aar := "res://addons/dragonlr_android/bin/dragonlr_android.aar"
		if not FileAccess.file_exists(aar):
			push_warning("DragonLR Android: falta compilar android/plugin y copiar el AAR a addons/dragonlr_android/bin.")
			return PackedStringArray()
		return PackedStringArray([aar])
