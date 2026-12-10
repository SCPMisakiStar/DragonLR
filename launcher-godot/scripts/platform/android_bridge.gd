extends Node
## Adaptador tipado al plugin Android DragonLR. No simula capacidades ausentes.

const SINGLETON_NAME := "DragonLRAndroid"

func is_available() -> bool:
	return OS.get_name() == "Android" and Engine.has_singleton(SINGLETON_NAME)

func _plugin() -> Object:
	if not is_available():
		return null
	return Engine.get_singleton(SINGLETON_NAME)

func is_ready() -> bool:
	var plugin := _plugin()
	return plugin != null and bool(plugin.call("isReady"))

func get_library_entries() -> Array[Dictionary]:
	var result: Array[Dictionary] = []
	var plugin := _plugin()
	if plugin == null:
		return result
	var parsed = JSON.parse_string(str(plugin.call("getLibraryEntries")))
	if parsed is Array:
		for item in parsed:
			if item is Dictionary:
				result.append(item)
	return result

func get_selected_folder() -> String:
	var plugin := _plugin()
	return str(plugin.call("getSelectedFolder")) if plugin != null else ""

func select_library_entry(folder: String) -> bool:
	var plugin := _plugin()
	return plugin != null and bool(plugin.call("selectLibraryEntry", folder))

func is_install_ready(folder: String) -> bool:
	var plugin := _plugin()
	return plugin != null and not folder.is_empty() and bool(plugin.call("isInstallReady", folder))

func launch_game(folder: String = "") -> bool:
	var plugin := _plugin()
	if plugin == null:
		return false
	var selected := folder if not folder.is_empty() else get_selected_folder()
	return not selected.is_empty() and is_install_ready(selected) and bool(plugin.call("launchGame", selected))

func start_iso_import() -> bool:
	var plugin := _plugin()
	return plugin != null and bool(plugin.call("startIsoImport"))

func get_iso_import_status() -> Dictionary:
	var plugin := _plugin()
	if plugin == null:
		return {"state": "unavailable", "progress": 0, "message": "El plugin Android no está disponible.", "busy": false}
	var parsed = JSON.parse_string(str(plugin.call("getIsoImportStatus")))
	return parsed if parsed is Dictionary else {"state": "failed", "progress": 0, "message": "Respuesta inválida del plugin Android.", "busy": false}

func write_controller_theme(json_text: String) -> bool:
	var plugin := _plugin()
	return plugin != null and bool(plugin.call("writeControllerTheme", json_text))
