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
	func _supports_platform(platform) -> bool:
		return platform is EditorExportPlatformAndroid

	func _get_name() -> String:
		return "DragonLRAndroid"

	func _get_android_libraries(_platform, _debug: bool) -> PackedStringArray:
		var paths := PackedStringArray()
		var plugin_aar := "res://addons/dragonlr_android/bin/dragonlr_android-release.aar"
		var runtime_aar := "res://addons/dragonlr_android/bin/dragonlr_runtime-release.aar"
		for aar in [plugin_aar, runtime_aar]:
			if FileAccess.file_exists(aar):
				paths.append("dragonlr_android/bin/" + aar.get_file())
			else:
				push_warning("DragonLR Android: falta " + aar + ". Compila android/plugin y android/runtime.")
		return paths
