extends Node
## Detección de capacidades. No ejecuta operaciones ni inventa puentes nativos.

enum Platform {
	WINDOWS,
	LINUX,
	MACOS,
	ANDROID,
	IOS,
	WEB,
	UNKNOWN
}

func get_platform() -> Platform:
	match OS.get_name():
		"Windows":
			return Platform.WINDOWS
		"Linux", "FreeBSD", "NetBSD", "OpenBSD", "BSD":
			return Platform.LINUX
		"macOS":
			return Platform.MACOS
		"Android":
			return Platform.ANDROID
		"iOS":
			return Platform.IOS
		"Web":
			return Platform.WEB
		_:
			return Platform.UNKNOWN

func get_platform_label() -> String:
	match get_platform():
		Platform.WINDOWS:
			return "Windows"
		Platform.LINUX:
			return "Linux"
		Platform.MACOS:
			return "macOS"
		Platform.ANDROID:
			return "Android"
		Platform.IOS:
			return "iOS"
		Platform.WEB:
			return "Web"
		_:
			return "Desconocida"

func can_access_pc_installer_script() -> bool:
	return get_platform() in [Platform.WINDOWS, Platform.LINUX, Platform.MACOS]

func has_android_document_picker_bridge() -> bool:
	# Se activará cuando el plugin Godot ↔ Android esté implementado y registrado.
	return false

func has_android_game_activity_bridge() -> bool:
	# LauncherActivity.java existe, pero aún no está conectado a esta aplicación Godot.
	return false

func get_repository_root() -> String:
	return ProjectSettings.globalize_path("res://..").simplify_path()
