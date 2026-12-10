extends Node
## Servicios reales de datos del launcher para escritorio y Android.
## Las operaciones Android se delegan al plugin nativo y al runtime SDL existentes.

signal data_changed(kind: String)
signal operation_status(message: String, success: bool)

const SETTINGS_FILE := "bt3_settings.txt"
const LUA_MODS_DIR := "mods"
const LUA_SETTINGS_FILE := "bt3_mods.txt"
const REPLACEMENTS_DIR := "gamedata/mods"
const STAGES_DIR := "stages"
const SONGS_DIR := "songs"

var _root_cache := ""

func _ready() -> void:
	LauncherKernel.register_action("game.launch", _action_launch_game)
	LauncherKernel.register_action("library.refresh", _action_refresh_library)
	LauncherKernel.register_action("settings.save", _action_save_setting)
	LauncherKernel.register_action("settings.save_text", _action_save_text_setting)
	LauncherKernel.register_action("mods.toggle_lua", _action_toggle_lua)
	LauncherKernel.register_action("mods.delete_lua", _action_delete_lua)
	LauncherKernel.register_action("mods.toggle_file", _action_toggle_file)
	LauncherKernel.register_action("mods.delete_file", _action_delete_file)
	LauncherKernel.register_action("mods.import_file", _action_import_file)
	LauncherKernel.register_action("mods.import_folder", _action_import_folder)
	LauncherKernel.register_action("system.open_folder", _action_open_folder)
	LauncherKernel.register_action("system.open_log", _action_open_log)

func _action_launch_game(payload: Dictionary) -> void:
	launch_game(str(payload.get("folder", "")))

func _action_refresh_library(_payload: Dictionary) -> void:
	data_changed.emit("library")

func _action_save_setting(payload: Dictionary) -> void:
	save_engine_setting(str(payload.get("key", "")), int(payload.get("value", 0)))

func _action_save_text_setting(payload: Dictionary) -> void:
	save_engine_text_setting(str(payload.get("key", "")), str(payload.get("value", "")))

func _action_toggle_lua(payload: Dictionary) -> void:
	set_lua_mod_enabled(str(payload.get("name", "")), bool(payload.get("enabled", false)))

func _action_delete_lua(payload: Dictionary) -> void:
	delete_lua_mod(str(payload.get("name", "")))

func _action_toggle_file(payload: Dictionary) -> void:
	toggle_managed_mod_file(int(payload.get("section", 0)), str(payload.get("relative", "")))

func _action_delete_file(payload: Dictionary) -> void:
	delete_managed_mod_file(int(payload.get("section", 0)), str(payload.get("relative", "")))

func _action_import_file(payload: Dictionary) -> void:
	import_mod_file(str(payload.get("path", "")), int(payload.get("section", 0)))

func _action_import_folder(payload: Dictionary) -> void:
	import_mod_folder(str(payload.get("path", "")), int(payload.get("section", 0)))

func _action_open_folder(_payload: Dictionary) -> void:
	open_data_folder()

func _action_open_log(_payload: Dictionary) -> void:
	open_install_log()


func is_desktop() -> bool:
	return OS.get_name() in ["Windows", "Linux", "macOS", "FreeBSD", "NetBSD", "OpenBSD", "BSD"]

func get_game_root() -> String:
	if not _root_cache.is_empty():
		return _root_cache
	var candidate := PlatformCapabilities.get_repository_root()
	if DirAccess.dir_exists_absolute(candidate):
		_root_cache = candidate
	else:
		_root_cache = OS.get_executable_path().get_base_dir()
	return _root_cache

func can_use_desktop_files() -> bool:
	return is_desktop() and DirAccess.dir_exists_absolute(get_game_root())

func get_settings_path() -> String:
	return get_game_root().path_join(SETTINGS_FILE)

func _read_pairs(path: String) -> Dictionary:
	var values: Dictionary = {}
	if not FileAccess.file_exists(path):
		return values
	var source := FileAccess.get_file_as_string(path)
	for line in source.split("\n"):
		var at := line.find("=")
		if at <= 0:
			continue
		values[line.substr(0, at).strip_edges()] = line.substr(at + 1).strip_edges()
	return values

func get_engine_settings() -> Dictionary:
	if OS.get_name() == "Android":
		return AndroidBridge.get_android_settings()
	if not can_use_desktop_files():
		return {}
	return _read_pairs(get_settings_path())

func get_setting_int(key: String, fallback: int = 0) -> int:
	var values := get_engine_settings()
	if not values.has(key):
		return fallback
	var raw := str(values[key]).trim_prefix('"').trim_suffix('"')
	if not raw.is_valid_int():
		return fallback
	return int(raw)

func save_engine_setting(key: String, value: int) -> bool:
	if OS.get_name() == "Android":
		var saved := AndroidBridge.save_android_preference(key, value) if key.begins_with("touch_") or key == "language_prompt_always" else AndroidBridge.save_engine_setting(key, value)
		if saved:
			data_changed.emit("settings")
			operation_status.emit("Ajuste guardado para el próximo inicio.", true)
		else:
			operation_status.emit("No se pudo guardar el ajuste Android.", false)
		return saved
	if not can_use_desktop_files() or key.is_empty() or not key.is_valid_identifier():
		operation_status.emit("No se pueden guardar ajustes nativos en esta plataforma.", false)
		return false
	var values := get_engine_settings()
	values[key] = str(value)
	return _write_pairs(get_settings_path(), values)

func save_engine_text_setting(key: String, value: String) -> bool:
	if OS.get_name() == "Android":
		var saved := AndroidBridge.save_engine_text_setting(key, value)
		if saved:
			data_changed.emit("settings")
			operation_status.emit("Ajuste guardado para el próximo inicio.", true)
		return saved
	if not can_use_desktop_files() or key.is_empty() or not key.is_valid_identifier():
		return false
	var clean := value.replace('"', "'").replace("\n", " ").replace("\r", " ")
	var values := get_engine_settings()
	values[key] = '"' + clean.left(63) + '"'
	return _write_pairs(get_settings_path(), values)

func _write_pairs(path: String, values: Dictionary) -> bool:
	var keys: Array = values.keys()
	keys.sort()
	var body := ""
	for key in keys:
		body += str(key) + "=" + str(values[key]) + "\n"
	var temporary := path + ".godot-tmp"
	var file := FileAccess.open(temporary, FileAccess.WRITE)
	if file == null:
		operation_status.emit("No se pudo abrir el archivo de ajustes: " + error_string(FileAccess.get_open_error()), false)
		return false
	file.store_string(body)
	file.flush()
	file.close()
	if FileAccess.file_exists(path):
		var backup := path + ".godot-backup"
		if FileAccess.file_exists(backup):
			DirAccess.remove_absolute(backup)
		var backup_error := DirAccess.rename_absolute(path, backup)
		if backup_error != OK:
			operation_status.emit("No se pudo proteger el archivo de ajustes anterior.", false)
			return false
		var replace_error := DirAccess.rename_absolute(temporary, path)
		if replace_error != OK:
			DirAccess.rename_absolute(backup, path)
			operation_status.emit("No se pudo reemplazar bt3_settings.txt.", false)
			return false
		DirAccess.remove_absolute(backup)
	else:
		var create_error := DirAccess.rename_absolute(temporary, path)
		if create_error != OK:
			operation_status.emit("No se pudo guardar bt3_settings.txt.", false)
			return false
	data_changed.emit("settings")
	operation_status.emit("Guardado: " + path.get_file() + ".", true)
	return true

func get_library_state() -> Dictionary:
	if OS.get_name() == "Android":
		if not AndroidBridge.is_ready():
			return {"available": false, "installed": false, "message": "El plugin Android o GameActivity no está integrado en este APK."}
		var entries := AndroidBridge.get_library_entries()
		var selected_folder := AndroidBridge.get_selected_folder()
		var selected_installed := false
		for index in range(entries.size()):
			var entry: Dictionary = entries[index].duplicate(true)
			var folder := str(entry.get("folder", ""))
			var ready := AndroidBridge.is_install_ready(folder)
			entry["installed"] = ready
			entry["selected"] = folder == selected_folder
			entries[index] = entry
			if folder == selected_folder:
				selected_installed = ready
		return {
			"available": true,
			"installed": selected_installed,
			"entries": entries,
			"selected_folder": selected_folder,
			"message": "Biblioteca Android conectada." if not entries.is_empty() else "Todavía no hay ISOs registradas en la biblioteca."
		}
	if not can_use_desktop_files():
		return {"available": false, "installed": false, "message": "La biblioteca de escritorio no está disponible en esta plataforma."}
	var root := get_game_root()
	var play := root.path_join("play.sh")
	var exe := root.path_join("Tenkaichi3Decomp")
	var exe_win := root.path_join("Tenkaichi3Decomp.exe")
	var data_exists := DirAccess.dir_exists_absolute(root.path_join("gamedata"))
	var has_unix_exe := FileAccess.file_exists(exe) and FileAccess.file_exists(root.path_join("Tenkaichi3Decomp.dat"))
	var has_windows_exe := FileAccess.file_exists(exe_win) and FileAccess.file_exists(root.path_join("Tenkaichi3Decomp.dat"))
	var installed := FileAccess.file_exists(play) or has_unix_exe or has_windows_exe
	var chosen_path := exe_win if OS.get_name() == "Windows" and has_windows_exe else (play if FileAccess.file_exists(play) else (exe if has_unix_exe else exe_win))
	return {
		"available": true,
		"installed": installed,
		"name": "Budokai Tenkaichi 3",
		"root": root,
		"play_path": chosen_path,
		"data_exists": data_exists,
		"message": "Instalación preparada." if installed else "Todavía no se ha generado play.sh ni el ejecutable del juego."
	}

func select_library_entry(folder: String) -> bool:
	if OS.get_name() != "Android":
		return false
	if not AndroidBridge.select_library_entry(folder):
		operation_status.emit("No se pudo seleccionar esa instalación de la biblioteca.", false)
		return false
	data_changed.emit("library")
	operation_status.emit("Instalación seleccionada.", true)
	return true

func launch_game(folder: String = "") -> bool:
	if OS.get_name() == "Android":
		var target := folder if not folder.is_empty() else AndroidBridge.get_selected_folder()
		if target.is_empty() or not AndroidBridge.is_install_ready(target):
			operation_status.emit("Selecciona una instalación extraída antes de iniciar el juego.", false)
			return false
		if AndroidBridge.launch_game(target):
			operation_status.emit("DragonLR se está iniciando mediante GameActivity.", true)
			return true
		operation_status.emit("No se pudo iniciar GameActivity. Comprueba que el runtime SDL esté incluido en el APK Godot.", false)
		return false
	var state := get_library_state()
	if not bool(state.get("installed", false)):
		operation_status.emit("No hay una instalación lista. Completa primero el asistente de instalación.", false)
		return false
	var play_path := str(state.get("play_path", ""))
	if OS.get_name() in ["Linux", "macOS"] and play_path.ends_with(".sh"):
		var unix_pid := OS.create_process("/bin/sh", PackedStringArray([play_path]))
		if unix_pid >= 0:
			operation_status.emit("DragonLR se está iniciando.", true)
			return true
	elif OS.get_name() == "Windows" and play_path.to_lower().ends_with(".exe"):
		var windows_pid := OS.create_process(play_path, PackedStringArray())
		if windows_pid >= 0:
			operation_status.emit("DragonLR se está iniciando.", true)
			return true
	operation_status.emit("No se encontró un ejecutable compatible para " + OS.get_name() + ".", false)
	return false

func open_game_folder() -> bool:
	if not can_use_desktop_files():
		return false
	return OS.shell_open(get_game_root()) == OK

func open_install_log() -> bool:
	var path := get_game_root().path_join("install.log")
	if not FileAccess.file_exists(path):
		operation_status.emit("Todavía no existe install.log.", false)
		return false
	return OS.shell_open(path) == OK

func get_available_ui_languages() -> Array[Dictionary]:
	var result: Array[Dictionary] = []
	if OS.get_name() == "Android":
		return AndroidBridge.get_available_ui_languages()
	if not can_use_desktop_files():
		return result
	var directory := get_game_root().path_join("gamedata/translations/ui")
	if not DirAccess.dir_exists_absolute(directory):
		return result
	var files := DirAccess.get_files_at(directory)
	files.sort()
	for filename in files:
		if not filename.to_lower().ends_with(".json"):
			continue
		var parsed = JSON.parse_string(FileAccess.get_file_as_string(directory.path_join(filename)))
		if typeof(parsed) != TYPE_DICTIONARY:
			continue
		var locale := str(parsed.get("locale", ""))
		var display_name := str(parsed.get("name", ""))
		if not locale.is_empty() and not display_name.is_empty() and parsed.has("labels"):
			result.append({"locale": locale, "name": display_name})
	return result

func get_debug_report() -> String:
	var state := get_library_state()
	var android_bridge_status := "no aplica"
	if OS.get_name() == "Android":
		android_bridge_status = "conectado" if AndroidBridge.is_ready() else "no disponible"
	return "DRAGONLR LAUNCHER · DIAGNÓSTICO\nPlataforma: %s\nGodot: %s\nRaíz detectada: %s\nInstalación lista: %s\nArchivo de ajustes: %s\nPuente Android: %s\n" % [
		OS.get_name(), Engine.get_version_info().string, get_game_root(),
		"Sí" if state.get("installed", false) else "No", get_settings_path(), android_bridge_status
	]

func _lua_root() -> String:
	return get_game_root().path_join(LUA_MODS_DIR)

func _lua_settings_path() -> String:
	return get_game_root().path_join(LUA_SETTINGS_FILE)

func get_lua_mods() -> Array[Dictionary]:
	var result: Array[Dictionary] = []
	if not can_use_desktop_files():
		return result
	var root := _lua_root()
	if not DirAccess.dir_exists_absolute(root):
		return result
	var enabled_values := _read_pairs(_lua_settings_path())
	var dirs := DirAccess.get_directories_at(root)
	dirs.sort()
	for folder in dirs:
		var mod_file := root.path_join(folder).path_join("mod.lua")
		if FileAccess.file_exists(mod_file):
			result.append({"name": folder, "enabled": float(str(enabled_values.get(folder, "0"))) != 0.0, "path": mod_file})
	return result

func set_lua_mod_enabled(folder: String, enabled: bool) -> bool:
	if not _valid_name(folder) or not can_use_desktop_files():
		return false
	var mod_file := _lua_root().path_join(folder).path_join("mod.lua")
	if not FileAccess.file_exists(mod_file):
		operation_status.emit("No se encontró mod.lua para " + folder, false)
		return false
	var values := _read_pairs(_lua_settings_path())
	values[folder] = "1" if enabled else "0"
	var ok := _write_pairs(_lua_settings_path(), values)
	if ok:
		data_changed.emit("mods")
		operation_status.emit("Mod Lua " + ("activado" if enabled else "desactivado") + ".", true)
	return ok

func delete_lua_mod(folder: String) -> bool:
	if not _valid_name(folder) or not can_use_desktop_files():
		return false
	var target := _lua_root().path_join(folder)
	if not _is_inside(_lua_root(), target) or not DirAccess.dir_exists_absolute(target):
		return false
	if not _remove_tree(target):
		operation_status.emit("No se pudo eliminar la carpeta del mod.", false)
		return false
	var values := _read_pairs(_lua_settings_path())
	values.erase(folder)
	for key in values.keys():
		if str(key).begins_with(folder + "."):
			values.erase(key)
	_write_pairs(_lua_settings_path(), values)
	data_changed.emit("mods")
	operation_status.emit("Mod Lua eliminado.", true)
	return true

func _section_active_root(section: int) -> String:
	var root := get_game_root()
	match section:
		2, 3, 4:
			return root.path_join(REPLACEMENTS_DIR)
		5:
			var nearby := root.path_join(STAGES_DIR)
			return nearby if DirAccess.dir_exists_absolute(nearby) else root.path_join("gamedata/stages")
		6:
			return root.path_join(SONGS_DIR)
		7:
			return root.path_join(REPLACEMENTS_DIR).path_join("characters")
		8:
			return root.path_join(REPLACEMENTS_DIR).path_join("Extra")
		_:
			return ""

func _section_disabled_root(section: int) -> String:
	var folder := "replacements" if section in [2, 3, 4] else ("stages" if section == 5 else ("songs" if section == 6 else "extra"))
	return get_game_root().path_join(".dragonlr-disabled").path_join(folder)

func _valid_name(value: String) -> bool:
	return not value.is_empty() and value != "." and value != ".." and not value.contains("/") and not value.contains("\\") and not value.contains("=") and not value.contains("\n") and not value.contains("\r")

func _is_inside(base: String, target: String) -> bool:
	var normalized_base := base.simplify_path().trim_suffix("/")
	var normalized_target := target.simplify_path()
	return normalized_target.begins_with(normalized_base + "/")

func _safe_join(base: String, relative: String) -> String:
	if relative.is_empty() or relative.begins_with("/") or relative.contains(":"):
		return ""
	var pieces := relative.replace("\\", "/").split("/")
	for piece in pieces:
		if piece == ".." or piece == "." or piece.is_empty():
			return ""
	var target := base.path_join(relative).simplify_path()
	return target if _is_inside(base, target) else ""

func _collect_files(base: String, current: String, output: Array[Dictionary], depth: int = 0) -> void:
	if depth > 12:
		return
	var dir := DirAccess.open(current)
	if dir == null:
		return
	for filename in dir.get_files():
		var full := current.path_join(filename)
		var relative := full.trim_prefix(base.trim_suffix("/") + "/")
		output.append({"relative": relative, "path": full})
	for folder in dir.get_directories():
		_collect_files(base, current.path_join(folder), output, depth + 1)

func get_managed_mod_files(section: int) -> Array[Dictionary]:
	var result: Array[Dictionary] = []
	if not can_use_desktop_files() or section < 2 or section > 8:
		return result
	var active := _section_active_root(section)
	var disabled := _section_disabled_root(section)
	var found: Array[Dictionary] = []
	_collect_files(active, active, found)
	for item in found:
		item["enabled"] = true
		result.append(item)
	found.clear()
	_collect_files(disabled, disabled, found)
	for item in found:
		item["enabled"] = false
		result.append(item)
	result.sort_custom(func(a: Dictionary, b: Dictionary) -> bool: return str(a["relative"]).naturalnocasecmp_to(str(b["relative"])) < 0)
	if result.size() > 100:
		result.resize(100)
	return result

func toggle_managed_mod_file(section: int, relative: String) -> bool:
	if section < 2 or section > 8 or not can_use_desktop_files():
		return false
	var active := _section_active_root(section)
	var disabled := _section_disabled_root(section)
	var from_root := active if FileAccess.file_exists(_safe_join(active, relative)) else disabled
	var to_root := disabled if from_root == active else active
	var source := _safe_join(from_root, relative)
	var destination := _safe_join(to_root, relative)
	if source.is_empty() or destination.is_empty() or not FileAccess.file_exists(source):
		operation_status.emit("No se encontró el archivo que quieres cambiar.", false)
		return false
	if FileAccess.file_exists(destination):
		operation_status.emit("Ya existe un archivo con ese nombre en la carpeta de destino.", false)
		return false
	var parent := destination.get_base_dir()
	if DirAccess.make_dir_recursive_absolute(parent) != OK:
		return false
	var err := DirAccess.rename_absolute(source, destination)
	if err == OK:
		data_changed.emit("mods")
		operation_status.emit("Contenido " + ("desactivado" if to_root == disabled else "activado") + ".", true)
		return true
	operation_status.emit("No se pudo mover el archivo: " + error_string(err), false)
	return false

func delete_managed_mod_file(section: int, relative: String) -> bool:
	if section < 2 or section > 8 or not can_use_desktop_files():
		return false
	var active := _safe_join(_section_active_root(section), relative)
	var disabled := _safe_join(_section_disabled_root(section), relative)
	var target := active if not active.is_empty() and FileAccess.file_exists(active) else disabled
	if target.is_empty() or not FileAccess.file_exists(target):
		return false
	var err := DirAccess.remove_absolute(target)
	if err == OK:
		data_changed.emit("mods")
		operation_status.emit("Archivo eliminado.", true)
		return true
	operation_status.emit("No se pudo eliminar el archivo: " + error_string(err), false)
	return false

func import_mod_file(source: String, section: int) -> bool:
	if not can_use_desktop_files() or not FileAccess.file_exists(source):
		operation_status.emit("No se puede leer el archivo seleccionado.", false)
		return false
	var filename := source.get_file()
	var ext := filename.get_extension().to_lower()
	if not _is_allowed_extension(ext, filename, section):
		operation_status.emit("Ese formato no corresponde a la categoría seleccionada.", false)
		return false
	var destination_root := _lua_root() if section == 1 else _section_active_root(section)
	if destination_root.is_empty() or DirAccess.make_dir_recursive_absolute(destination_root) != OK:
		operation_status.emit("No se pudo preparar la carpeta de destino.", false)
		return false
	var destination := ""
	if section == 1:
		var folder := filename.get_basename()
		if not _valid_name(folder):
			return false
		var target_folder := _unique_destination(destination_root.path_join(folder))
		if DirAccess.make_dir_recursive_absolute(target_folder) != OK:
			return false
		destination = target_folder.path_join("mod.lua")
	else:
		destination = _unique_destination(destination_root.path_join(filename))
	var err := DirAccess.copy_absolute(source, destination)
	if err != OK:
		operation_status.emit("No se pudo copiar el archivo: " + error_string(err), false)
		return false
	data_changed.emit("mods")
	operation_status.emit("Archivo importado correctamente.", true)
	return true

func import_mod_folder(source: String, section: int) -> bool:
	if not can_use_desktop_files() or not DirAccess.dir_exists_absolute(source):
		return false
	var destination_root := _lua_root() if section == 1 else _section_active_root(section)
	if destination_root.is_empty():
		return false
	if section == 1 and not FileAccess.file_exists(source.path_join("mod.lua")):
		operation_status.emit("La carpeta seleccionada no contiene mod.lua en su raíz.", false)
		return false
	if DirAccess.make_dir_recursive_absolute(destination_root) != OK:
		return false
	var target := _unique_destination(destination_root.path_join(source.get_file()))
	var copied := [0]
	var err := _copy_tree(source, target, 0, copied)
	if err != OK:
		if DirAccess.dir_exists_absolute(target):
			_remove_tree(target)
		operation_status.emit("No se pudo copiar la carpeta o superó el límite de seguridad: " + error_string(err), false)
		return false
	data_changed.emit("mods")
	operation_status.emit("Carpeta importada correctamente.", true)
	return true

func _is_allowed_extension(ext: String, filename: String, section: int) -> bool:
	match section:
		1:
			return ext == "lua"
		5:
			return ext == "unk" or (ext == "txt" and filename.to_lower() == "maps.txt")
		6:
			return ext in ["mp3", "wav", "flac", "adx", "m4a", "ogg"]
		7:
			return ext == "pak"
		2, 3, 4, 8:
			return true
		_:
			return false

func _unique_destination(path: String) -> String:
	if not FileAccess.file_exists(path) and not DirAccess.dir_exists_absolute(path):
		return path
	var base := path.get_base_dir()
	var name := path.get_file()
	var stem := name.get_basename()
	var ext := name.get_extension()
	var index := 2
	while true:
		var suffix := " (%d)" % index
		var candidate := base.path_join(stem + suffix + (("." + ext) if not ext.is_empty() else ""))
		if not FileAccess.file_exists(candidate) and not DirAccess.dir_exists_absolute(candidate):
			return candidate
		index += 1
	return path

func _copy_tree(source: String, destination: String, depth: int, copied: Array) -> Error:
	if depth > 20 or int(copied[0]) >= 5000:
		return ERR_INVALID_DATA
	var make_err := DirAccess.make_dir_recursive_absolute(destination)
	if make_err != OK:
		return make_err
	var dir := DirAccess.open(source)
	if dir == null:
		return ERR_CANT_OPEN
	for filename in dir.get_files():
		copied[0] = int(copied[0]) + 1
		if int(copied[0]) > 5000:
			return ERR_INVALID_DATA
		var err := DirAccess.copy_absolute(source.path_join(filename), destination.path_join(filename))
		if err != OK:
			return err
	for folder in dir.get_directories():
		var err := _copy_tree(source.path_join(folder), destination.path_join(folder), depth + 1, copied)
		if err != OK:
			return err
	return OK

func _remove_tree(path: String) -> bool:
	if not DirAccess.dir_exists_absolute(path):
		return false
	var dir := DirAccess.open(path)
	if dir == null:
		return false
	for filename in dir.get_files():
		if DirAccess.remove_absolute(path.path_join(filename)) != OK:
			return false
	for folder in dir.get_directories():
		if not _remove_tree(path.path_join(folder)):
			return false
	return DirAccess.remove_absolute(path) == OK

func open_data_folder() -> bool:
	return open_game_folder()
