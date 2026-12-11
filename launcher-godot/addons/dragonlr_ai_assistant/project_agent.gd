@tool
extends RefCounted
class_name DragonLRProjectAgent

const MAX_FILE_BYTES := 60000
const MAX_TOTAL_CHARS := 70000
const MAX_FILES := 140
const TEXT_EXTENSIONS := [
	"gd", "tscn", "tres", "godot", "cfg", "json", "md", "txt", "yaml", "yml",
	"toml", "xml", "gradle", "java", "kt", "cpp", "h", "hpp", "c", "py",
	"gdshader", "cs", "csproj", "sln", "sh", "bat", "properties", "ini", "csv"
]
const BLOCKED_DIRS := [".git", ".godot", ".import", "node_modules", "build", "bin", "obj", ".gradle"]
const BLOCKED_NAME_PARTS := [".env", "secret", "credential", "api_key", "apikey", "private_key", "keystore", "token", "id_rsa", "id_ed25519"]
const BLOCKED_EXTENSIONS := ["pem", "p12", "pfx", "jks", "key"]
var _undo_stack: Array[Dictionary] = []


func collect_project_context(user_request: String = "") -> String:
	var lines := PackedStringArray(["Estructura del proyecto DragonLR (rutas relativas a res://):"])
	var tree_state := {"files": 0, "chars": 0}
	_scan_directory("res://", "", lines, tree_state)
	lines.append("\nContenido de archivos de texto relevantes. Se priorizan los archivos mencionados en la petición y los componentes centrales. Se omiten binarios, secretos y archivos de más de " + str(MAX_FILE_BYTES) + " bytes.")
	var all_paths: Array[String] = []
	_collect_text_paths("res://", "", all_paths)
	var ordered_paths: Array[String] = []
	var requested_regex := RegEx.new()
	requested_regex.compile("([A-Za-z0-9_./-]+\\.(?:gd|tscn|tres|godot|cfg|json|md|txt|yaml|yml|toml|xml|gradle|java|kt|cpp|h|hpp|c|py|gdshader|cs|csproj|sln|sh|bat|properties|ini|csv))")
	for match_result in requested_regex.search_all(user_request):
		var requested_path := match_result.get_string(1).trim_prefix("res://")
		while requested_path.begins_with("/"):
			requested_path = requested_path.trim_prefix("/")
		var matched_path := ""
		for candidate in all_paths:
			if candidate == requested_path or candidate.ends_with("/" + requested_path):
				matched_path = candidate
				break
		if not matched_path.is_empty() and not ordered_paths.has(matched_path):
			ordered_paths.append(matched_path)
	if user_request.to_lower().contains("dragonlr ai") or user_request.to_lower().contains("asistente") or user_request.to_lower().contains("plugin"):
		for candidate in all_paths:
			if candidate.begins_with("addons/dragonlr_ai_assistant/") and not ordered_paths.has(candidate):
				ordered_paths.append(candidate)
	if user_request.to_lower().contains("android"):
		for candidate in all_paths:
			if candidate.begins_with("android/") and not ordered_paths.has(candidate):
				ordered_paths.append(candidate)
	var priority_paths := [
		"project.godot", "Main.tscn", "scripts/launcher.gd",
		"scripts/core/launcher_kernel.gd", "scripts/services/launcher_runtime_service.gd",
		"scripts/services/pc_installer_service.gd", "scripts/controller_editor.gd",
		"scripts/screen_editor.gd", "scripts/screen_preview.gd"
	]
	for priority_path in priority_paths:
		if all_paths.has(priority_path) and not ordered_paths.has(priority_path):
			ordered_paths.append(priority_path)
	for candidate in all_paths:
		if not ordered_paths.has(candidate):
			ordered_paths.append(candidate)
	var total_chars := 0
	for relative_path in ordered_paths:
		if total_chars >= MAX_TOTAL_CHARS:
			break
		var file := FileAccess.open("res://" + relative_path, FileAccess.READ)
		if file == null or file.get_length() > MAX_FILE_BYTES:
			continue
		var content := file.get_as_text()
		if content.is_empty():
			continue
		var remaining := MAX_TOTAL_CHARS - total_chars
		if content.length() > remaining:
			content = content.substr(0, remaining) + "\n[CONTENIDO RECORTADO POR LÍMITE DE CONTEXTO]"
		lines.append("\n--- " + relative_path + " ---\n" + content)
		total_chars += content.length()
	return "\n".join(lines)


func _collect_text_paths(base_path: String, relative: String, paths: Array[String]) -> void:
	var dir := DirAccess.open(base_path)
	if dir == null:
		return
	dir.list_dir_begin()
	var name := dir.get_next()
	while not name.is_empty():
		if name == "." or name == "..":
			name = dir.get_next()
			continue
		var child_rel := name if relative.is_empty() else relative.path_join(name)
		if dir.current_is_dir():
			if not BLOCKED_DIRS.has(name) and not _is_sensitive_path(child_rel):
				_collect_text_paths(base_path.path_join(name) + "/", child_rel, paths)
		elif not _is_sensitive_path(child_rel) and TEXT_EXTENSIONS.has(child_rel.get_extension().to_lower()):
			paths.append(child_rel)
		name = dir.get_next()
	dir.list_dir_end()
	paths.sort()


func _scan_directory(base_path: String, relative: String, lines: PackedStringArray, state: Dictionary) -> void:
	if int(state.files) >= MAX_FILES:
		return
	var dir := DirAccess.open(base_path)
	if dir == null:
		return
	dir.list_dir_begin()
	var name := dir.get_next()
	while not name.is_empty() and int(state.files) < MAX_FILES:
		if name == "." or name == "..":
			name = dir.get_next()
			continue
		var child_rel := name if relative.is_empty() else relative.path_join(name)
		if dir.current_is_dir():
			if not BLOCKED_DIRS.has(name) and not _is_sensitive_path(child_rel):
				lines.append("[DIR] " + child_rel + "/")
				_scan_directory(base_path.path_join(name) + "/", child_rel, lines, state)
		else:
			if not _is_sensitive_path(child_rel):
				lines.append("[FILE] " + child_rel)
				state.files = int(state.files) + 1
		name = dir.get_next()
	dir.list_dir_end()


func _append_text_files(base_path: String, relative: String, lines: PackedStringArray, state: Dictionary) -> void:
	if int(state.files) >= MAX_FILES or int(state.chars) >= MAX_TOTAL_CHARS:
		return
	var dir := DirAccess.open(base_path)
	if dir == null:
		return
	dir.list_dir_begin()
	var name := dir.get_next()
	while not name.is_empty() and int(state.files) < MAX_FILES and int(state.chars) < MAX_TOTAL_CHARS:
		if name == "." or name == "..":
			name = dir.get_next()
			continue
		var child_rel := name if relative.is_empty() else relative.path_join(name)
		if dir.current_is_dir():
			if not BLOCKED_DIRS.has(name) and not _is_sensitive_path(child_rel):
				_append_text_files(base_path.path_join(name) + "/", child_rel, lines, state)
		elif not _is_sensitive_path(child_rel) and TEXT_EXTENSIONS.has(child_rel.get_extension().to_lower()):
			var full_path := base_path.path_join(name)
			var file := FileAccess.open(full_path, FileAccess.READ)
			if file != null and file.get_length() <= MAX_FILE_BYTES:
				var content := file.get_as_text()
				var remaining := MAX_TOTAL_CHARS - int(state.chars)
				if not content.is_empty() and remaining > 0:
					if content.length() > remaining:
						content = content.substr(0, remaining) + "\n[CONTENIDO RECORTADO]"
					lines.append("\n--- " + child_rel + " ---\n" + content)
					state.chars = int(state.chars) + content.length()
					state.files = int(state.files) + 1
		name = dir.get_next()
	dir.list_dir_end()


func prepare_operations(operations: Array) -> Dictionary:
	var prepared: Array[Dictionary] = []
	for raw in operations:
		if not raw is Dictionary:
			return {"ok": false, "error": "Una operación de archivo no es un objeto válido."}
		var kind := str(raw.get("type", ""))
		var path_result := _validate_path(str(raw.get("path", "")))
		if not path_result.ok:
			return {"ok": false, "error": str(path_result.error)}
		var path: String = path_result.path
		match kind:
			"write_file":
				var content: Variant = raw.get("content", null)
				if not content is String:
					return {"ok": false, "error": "write_file necesita content de tipo texto."}
				if content.length() > 100000:
					return {"ok": false, "error": "El archivo propuesto supera 100 000 caracteres."}
				prepared.append({"type": kind, "path": path, "content": content, "existed": FileAccess.file_exists(path)})
			"delete_file":
				if not FileAccess.file_exists(path):
					return {"ok": false, "error": "No existe el archivo que se quiere eliminar: " + path}
				prepared.append({"type": kind, "path": path, "existed": true})
			"move_file":
				var dest_result := _validate_path(str(raw.get("destination", "")))
				if not dest_result.ok:
					return {"ok": false, "error": str(dest_result.error)}
				if not FileAccess.file_exists(path):
					return {"ok": false, "error": "No existe el archivo de origen: " + path}
				if FileAccess.file_exists(dest_result.path) or DirAccess.dir_exists_absolute(ProjectSettings.globalize_path(dest_result.path)):
					return {"ok": false, "error": "El destino ya existe: " + dest_result.path}
				prepared.append({"type": kind, "path": path, "destination": dest_result.path, "existed": true})
			"create_directory":
				prepared.append({"type": kind, "path": path, "existed": DirAccess.dir_exists_absolute(ProjectSettings.globalize_path(path))})
			_:
				return {"ok": false, "error": "Tipo de operación de archivo no permitido: " + kind}
	return {"ok": true, "items": prepared}


func apply_operations(items: Array[Dictionary]) -> Dictionary:
	var batch: Array[Dictionary] = []
	for item in items:
		var path: String = item.path
		var kind: String = item.type
		var backup_path := ""
		if bool(item.existed) and kind in ["write_file", "delete_file", "move_file"]:
			backup_path = _backup_file(path)
			if backup_path.is_empty():
				_rollback_batch(batch)
				return {"ok": false, "error": "No se pudo crear una copia de seguridad de " + path}
		var result := OK
		match kind:
			"write_file":
				result = _write_text(path, str(item.content))
			"delete_file":
				result = DirAccess.remove_absolute(ProjectSettings.globalize_path(path))
			"move_file":
				var destination: String = item.destination
				var destination_dir := destination.get_base_dir()
				result = DirAccess.make_dir_recursive_absolute(ProjectSettings.globalize_path(destination_dir))
				if result == ERR_ALREADY_EXISTS:
					result = OK
				if result == OK:
					result = DirAccess.rename_absolute(ProjectSettings.globalize_path(path), ProjectSettings.globalize_path(destination))
			"create_directory":
				result = OK if bool(item.existed) else DirAccess.make_dir_recursive_absolute(ProjectSettings.globalize_path(path))
		if result != OK:
			if not backup_path.is_empty():
				_restore_backup(path, backup_path)
			_rollback_batch(batch)
			return {"ok": false, "error": "Falló la operación " + kind + " sobre " + path + " (código " + str(result) + ")."}
		batch.append({"type": kind, "path": path, "destination": str(item.get("destination", "")), "backup": backup_path, "existed": bool(item.existed)})
	_undo_stack.append({"items": batch})
	return {"ok": true, "count": batch.size()}


func undo_last_batch() -> Dictionary:
	if _undo_stack.is_empty():
		return {"ok": false, "error": "No hay cambios de archivos para deshacer en esta sesión."}
	var batch: Array = _undo_stack.pop_back().items
	var result := _rollback_batch(batch)
	return {"ok": result == OK, "error": "No se pudo completar la restauración (código " + str(result) + ")." if result != OK else ""}


func _rollback_batch(batch: Array) -> int:
	var final_error := OK
	for i in range(batch.size() - 1, -1, -1):
		var item: Dictionary = batch[i]
		var path: String = item.path
		match str(item.type):
			"write_file":
				if bool(item.existed):
					var restore_result := _restore_backup(path, str(item.backup))
					if restore_result != OK:
						final_error = restore_result
				else:
					var remove_result := DirAccess.remove_absolute(ProjectSettings.globalize_path(path))
					if remove_result != OK and remove_result != ERR_DOES_NOT_EXIST:
						final_error = remove_result
			"delete_file":
				var restore_result := _restore_backup(path, str(item.backup))
				if restore_result != OK:
					final_error = restore_result
			"move_file":
				var move_back := DirAccess.rename_absolute(ProjectSettings.globalize_path(str(item.destination)), ProjectSettings.globalize_path(path))
				if move_back != OK:
					final_error = move_back
			"create_directory":
				if not bool(item.existed):
					DirAccess.remove_absolute(ProjectSettings.globalize_path(path))
	return final_error


func _write_text(path: String, content: String) -> int:
	var parent := path.get_base_dir()
	var mkdir_result := DirAccess.make_dir_recursive_absolute(ProjectSettings.globalize_path(parent))
	if mkdir_result != OK and mkdir_result != ERR_ALREADY_EXISTS:
		return mkdir_result
	var file := FileAccess.open(path, FileAccess.WRITE)
	if file == null:
		return FileAccess.get_open_error()
	file.store_string(content)
	file.flush()
	return OK if file.get_error() == OK else file.get_error()


func _backup_file(path: String) -> String:
	var backup_root := "user://DragonLR_AI/backups"
	var relative := path.trim_prefix("res://")
	var backup_path := backup_root.path_join(Time.get_datetime_string_from_system().replace(":", "-").replace("T", "_") + "_" + str(Time.get_ticks_usec())).path_join(relative)
	var mkdir_result := DirAccess.make_dir_recursive_absolute(ProjectSettings.globalize_path(backup_path.get_base_dir()))
	if mkdir_result != OK and mkdir_result != ERR_ALREADY_EXISTS:
		return ""
	var source := FileAccess.open(path, FileAccess.READ)
	if source == null:
		return ""
	var target := FileAccess.open(backup_path, FileAccess.WRITE)
	if target == null:
		return ""
	target.store_buffer(source.get_buffer(source.get_length()))
	target.flush()
	return backup_path if target.get_error() == OK else ""


func _restore_backup(path: String, backup_path: String) -> int:
	if backup_path.is_empty() or not FileAccess.file_exists(backup_path):
		return ERR_FILE_NOT_FOUND
	var parent_result := DirAccess.make_dir_recursive_absolute(ProjectSettings.globalize_path(path.get_base_dir()))
	if parent_result != OK and parent_result != ERR_ALREADY_EXISTS:
		return parent_result
	var source := FileAccess.open(backup_path, FileAccess.READ)
	if source == null:
		return FileAccess.get_open_error()
	var target := FileAccess.open(path, FileAccess.WRITE)
	if target == null:
		return FileAccess.get_open_error()
	target.store_buffer(source.get_buffer(source.get_length()))
	target.flush()
	return target.get_error()


func _validate_path(raw_path: String) -> Dictionary:
	var path := raw_path.strip_edges().replace("\\", "/")
	if path.begins_with("res://"):
		path = path.trim_prefix("res://")
	if path.is_empty() or path.begins_with("/") or path.contains(":"):
		return {"ok": false, "error": "La ruta debe ser relativa al proyecto."}
	var parts := path.split("/", false)
	for part in parts:
		if part == "." or part == ".." or part.is_empty():
			return {"ok": false, "error": "La ruta contiene un segmento no permitido."}
	if _is_sensitive_path(path):
		return {"ok": false, "error": "La ruta parece contener credenciales o información sensible; se ha bloqueado."}
	for part in parts:
		if BLOCKED_DIRS.has(part):
			return {"ok": false, "error": "No se permite modificar carpetas internas como " + part + "."}
	return {"ok": true, "path": "res://" + path}


func _is_sensitive_path(path: String) -> bool:
	var lower := path.to_lower()
	if BLOCKED_EXTENSIONS.has(lower.get_extension()):
		return true
	for token in BLOCKED_NAME_PARTS:
		if lower.contains(token):
			return true
	return false
