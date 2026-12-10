extends Node
## Adaptador de plataforma para el instalador PC original (install.py).
## No replica extracción ni compilación: ejecuta el instalador oficial del repositorio.

signal step_updated(index: int, total: int, title: String, state: String, detail: String)
signal status_updated(message: String)
signal missing_requirement(name: String, purpose: String, package: String)
signal installation_finished(success: bool, message: String, exit_code: int)

var running := false
var current_step := 0
var total_steps := 0
var last_message := ""
var error_message := ""
var missing_items: Array[Dictionary] = []

var _pid := -1
var _event_log_path := ""
var _read_offset := 0
var _step_rows: Array[Dictionary] = []
var _done_event := false
var _check_only := false

func _ready() -> void:
	LauncherKernel.register_action("pc.install", _handle_install_action)
	LauncherKernel.register_action("pc.check_requirements", _handle_check_action)
	set_process(true)

func _handle_install_action(payload: Dictionary) -> void:
	start_install(
		str(payload.get("iso", "")),
		str(payload.get("eu_iso", "")),
		bool(payload.get("force", false))
	)

func _handle_check_action(_payload: Dictionary) -> void:
	check_requirements()

func can_run() -> bool:
	return PlatformCapabilities.get_platform() in [
		PlatformCapabilities.Platform.LINUX,
		PlatformCapabilities.Platform.MACOS
	]

func get_installer_path() -> String:
	return ProjectSettings.globalize_path("res://../install.py").simplify_path()

func start_install(iso_path: String, eu_iso_path: String = "", force: bool = false) -> bool:
	if running:
		status_updated.emit("Ya hay una operación en curso.")
		return false
	if not can_run():
		status_updated.emit("El instalador PC original solo admite Linux y macOS. La integración del flujo Android sigue pendiente de migrar.")
		return false
	if iso_path.strip_edges().is_empty() or not FileAccess.file_exists(iso_path):
		status_updated.emit("Selecciona una imagen ISO existente.")
		return false
	if not iso_path.to_lower().ends_with(".iso"):
		status_updated.emit("El instalador PC espera una imagen .iso.")
		return false
	var script := get_installer_path()
	if not FileAccess.file_exists(script):
		status_updated.emit("No se encontró install.py junto al proyecto. Abre la rama completa del repositorio.")
		return false
	return _launch_process(iso_path, eu_iso_path, force, false)

func check_requirements() -> bool:
	if running:
		status_updated.emit("Ya hay una operación en curso.")
		return false
	if not can_run():
		status_updated.emit("La comprobación de requisitos de PC solo está disponible en Linux y macOS.")
		return false
	var script := get_installer_path()
	if not FileAccess.file_exists(script):
		status_updated.emit("No se encontró install.py.")
		return false
	return _launch_process("", "", false, true)

func _launch_process(iso_path: String, eu_iso_path: String, force: bool, check_only: bool) -> bool:
	_check_only = check_only
	_done_event = false
	_read_offset = 0
	_current_reset()
	_event_log_path = ProjectSettings.globalize_path("user://dragonlr_installer_events.log")
	var event_file := FileAccess.open(_event_log_path, FileAccess.WRITE)
	if event_file == null:
		status_updated.emit("No se pudo crear el registro de eventos del instalador.")
		return false
	event_file.close()

	var args := PackedStringArray([get_installer_path(), "--machine", "--event-log", _event_log_path])
	if check_only:
		args.append("--check")
	else:
		args.append_array(["--iso", iso_path])
		if not eu_iso_path.strip_edges().is_empty():
			if not FileAccess.file_exists(eu_iso_path) or not eu_iso_path.to_lower().ends_with(".iso"):
				status_updated.emit("La ISO europea opcional no existe o no es .iso.")
				return false
			args.append_array(["--eu-iso", eu_iso_path])
		if force:
			args.append("--force")

	_pid = OS.create_process("python3", args)
	if _pid < 0:
		status_updated.emit("No se pudo iniciar python3. Comprueba que Python 3 esté instalado y disponible en PATH.")
		return false

	running = true
	LauncherKernel.report_operation_started("pc.requirements" if check_only else "pc.install")
	LauncherKernel.publish_status("Instalador PC en ejecución")
	status_updated.emit("Instalador iniciado. Los pasos se actualizarán desde install.py.")
	return true

func _current_reset() -> void:
	current_step = 0
	total_steps = 0
	last_message = ""
	error_message = ""
	missing_items.clear()
	_step_rows.clear()

func cancel_install() -> void:
	if not running or _pid < 0:
		return
	OS.kill(_pid)
	running = false
	error_message = "Operación cancelada desde Godot."
	status_updated.emit(error_message)
	LauncherKernel.report_operation_failed("pc.requirements" if _check_only else "pc.install", error_message)
	installation_finished.emit(false, error_message, -1)

func _process(_delta: float) -> void:
	if not running:
		return
	_read_new_events()
	if not OS.is_process_running(_pid):
		var code := OS.get_process_exit_code(_pid)
		_read_new_events()
		running = false
		if code == 0:
			var message := last_message if not last_message.is_empty() else ("Requisitos comprobados." if _check_only else "Instalación completada.")
			LauncherKernel.report_operation_finished("pc.requirements" if _check_only else "pc.install", message)
			LauncherKernel.publish_status(message)
			installation_finished.emit(true, message, code)
		else:
			if error_message.is_empty():
				error_message = "El instalador terminó con código %d. Revisa install.log en la raíz del repositorio." % code
			LauncherKernel.report_operation_failed("pc.requirements" if _check_only else "pc.install", error_message)
			LauncherKernel.publish_status(error_message)
			installation_finished.emit(false, error_message, code)

func _read_new_events() -> void:
	if not FileAccess.file_exists(_event_log_path):
		return
	var file := FileAccess.open(_event_log_path, FileAccess.READ)
	if file == null:
		return
	file.seek(_read_offset)
	while file.get_position() < file.get_length():
		var line := file.get_line().strip_edges()
		_read_offset = file.get_position()
		if not line.is_empty():
			_parse_event(line)
	file.close()

func _parse_event(line: String) -> void:
	if not line.begins_with("@"):
		return
	var split_at := line.find(" ")
	var event_name := line.substr(1) if split_at < 0 else line.substr(1, split_at - 1)
	var payload := "" if split_at < 0 else line.substr(split_at + 1)
	match event_name:
		"step":
			var parts := payload.split(" ", false, 2)
			if parts.size() >= 3:
				current_step = int(parts[0])
				total_steps = int(parts[1])
				var title := parts[2]
				_step_rows.append({"title": title, "state": "running", "detail": ""})
				step_updated.emit(current_step, total_steps, title, "running", "")
				status_updated.emit("Paso %d de %d: %s" % [current_step, total_steps, title])
		"note":
			if not _step_rows.is_empty():
				_step_rows[_step_rows.size() - 1]["detail"] = payload
				var row: Dictionary = _step_rows[_step_rows.size() - 1]
				step_updated.emit(current_step, total_steps, str(row["title"]), "running", payload)
			status_updated.emit(payload)
			LauncherKernel.report_operation_progress("pc.requirements" if _check_only else "pc.install", _progress_percent(), payload)
		"ok", "skip":
			if not _step_rows.is_empty():
				var row: Dictionary = _step_rows[_step_rows.size() - 1]
				row["state"] = "done" if event_name == "ok" else "skipped"
				row["detail"] = payload
				step_updated.emit(current_step, total_steps, str(row["title"]), str(row["state"]), payload)
			status_updated.emit(payload)
			LauncherKernel.report_operation_progress("pc.requirements" if _check_only else "pc.install", _progress_percent(), payload)
		"fail":
			if not _step_rows.is_empty():
				var row: Dictionary = _step_rows[_step_rows.size() - 1]
				row["state"] = "failed"
				step_updated.emit(current_step, total_steps, str(row["title"]), "failed", "")
		"missing":
			var fields := payload.split("|", false, 2)
			if fields.size() == 3:
				var item := {"name": fields[0], "purpose": fields[1], "package": fields[2]}
				missing_items.append(item)
				missing_requirement.emit(fields[0], fields[1], fields[2])
		"stopped":
			error_message = payload.replace("\\n", "\n")
			status_updated.emit(error_message)
		"done":
			_done_event = true
			last_message = "Requisitos comprobados." if _check_only else "Instalación completada. Lanzador generado: " + payload
			status_updated.emit(last_message)

func _progress_percent() -> float:
	if total_steps <= 0:
		return 0.0
	var completed := 0
	for row in _step_rows:
		if row["state"] in ["done", "skipped"]:
			completed += 1
	return 100.0 * float(completed) / float(total_steps)

func get_step_rows() -> Array[Dictionary]:
	return _step_rows.duplicate(true)
