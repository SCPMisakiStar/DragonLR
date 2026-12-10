extends VBoxContainer

@onready var iso_path: LineEdit = $IsoRow/IsoPath
@onready var eu_iso_path: LineEdit = $EuRow/EuIsoPath
@onready var force_check: CheckButton = $Force
@onready var check_button: Button = $Actions/CheckButton
@onready var install_button: Button = $Actions/InstallButton
@onready var cancel_button: Button = $Actions/CancelButton
@onready var progress: ProgressBar = $Progress
@onready var status_label: Label = $Status
@onready var step_list: VBoxContainer = $StepList
@onready var error_label: Label = $Error
@onready var open_log_button: Button = $OpenLog
@onready var iso_dialog: FileDialog = $IsoDialog
@onready var eu_iso_dialog: FileDialog = $EuIsoDialog

var _android_import_running := false
var _android_poll_elapsed := 0.0
var _last_android_state := ""

func _ready() -> void:
	$IsoRow/BrowseIso.pressed.connect(func(): iso_dialog.popup_centered())
	$EuRow/BrowseEuIso.pressed.connect(func(): eu_iso_dialog.popup_centered())
	iso_dialog.file_selected.connect(func(path: String): iso_path.text = path)
	eu_iso_dialog.file_selected.connect(func(path: String): eu_iso_path.text = path)
	check_button.pressed.connect(_check_requirements)
	install_button.pressed.connect(_on_install_pressed)
	cancel_button.pressed.connect(_cancel_install)
	open_log_button.pressed.connect(_open_log)
	PCInstallerService.status_updated.connect(_on_status)
	PCInstallerService.step_updated.connect(_on_step)
	PCInstallerService.installation_finished.connect(_on_finished)
	PCInstallerService.missing_requirement.connect(_on_missing)

	if OS.get_name() == "Android":
		$Intro.text = "Importa tu ISO USA desde el selector de Android. DragonLR copiará el archivo temporalmente y reutilizará su extractor nativo para preparar la instalación."
		$IsoLabel.text = "Imagen ISO USA (SLUS-21678)"
		$IsoRow.visible = false
		$EuLabel.visible = false
		$EuRow.visible = false
		$Force.visible = false
		check_button.visible = false
		install_button.text = "SELECCIONAR E IMPORTAR ISO"
		cancel_button.visible = false
		open_log_button.visible = false
		status_label.text = "Listo para seleccionar una ISO."
		if not AndroidBridge.is_ready():
			install_button.disabled = true
			status_label.text = "No se detectó el runtime Android de DragonLR en este APK."
	else:
		_set_busy(PCInstallerService.running)
		if not PCInstallerService.can_run():
			status_label.text = "Este instalador se ejecuta en Linux y macOS."
			check_button.disabled = true
			install_button.disabled = true
	for row in PCInstallerService.get_step_rows():
		_render_step(str(row.get("title", "")), str(row.get("state", "pending")), str(row.get("detail", "")))

func _process(delta: float) -> void:
	if not _android_import_running:
		return
	_android_poll_elapsed += delta
	if _android_poll_elapsed < 0.25:
		return
	_android_poll_elapsed = 0.0
	_update_android_import()

func _on_install_pressed() -> void:
	if OS.get_name() == "Android":
		_start_android_import()
	else:
		_start_install()

func _start_android_import() -> void:
	_reset_view()
	if not AndroidBridge.start_iso_import():
		status_label.text = "No se pudo abrir el selector de ISO."
		return
	_android_import_running = true
	_android_poll_elapsed = 0.0
	_last_android_state = "waiting"
	install_button.disabled = true
	status_label.text = "Abriendo el selector de archivos de Android…"

func _update_android_import() -> void:
	var state := AndroidBridge.get_iso_import_status()
	var current := str(state.get("state", "failed"))
	progress.value = float(state.get("progress", 0))
	status_label.text = str(state.get("message", "Procesando ISO…"))
	if current != _last_android_state:
		_last_android_state = current
		if current == "extracting":
			_render_step("Extracción nativa", "running", status_label.text)
		elif current == "completed":
			_render_step("Instalación", "done", "La instalación quedó registrada en la biblioteca.")
		elif current == "failed":
			_render_step("Instalación", "failed", status_label.text)
	if current in ["completed", "failed", "idle", "unavailable"]:
		_android_import_running = false
		install_button.disabled = current == "unavailable"
		if current == "completed":
			progress.value = 100.0
			LauncherRuntimeService.data_changed.emit("library")
		elif current == "failed":
			error_label.text = status_label.text

func _check_requirements() -> void:
	_reset_view()
	LauncherKernel.dispatch_action("pc.check_requirements", {})

func _start_install() -> void:
	_reset_view()
	LauncherKernel.dispatch_action("pc.install", {
		"iso": iso_path.text.strip_edges(),
		"eu_iso": eu_iso_path.text.strip_edges(),
		"force": force_check.button_pressed
	})

func _reset_view() -> void:
	for child in step_list.get_children():
		child.queue_free()
	progress.value = 0.0
	status_label.text = "Preparando operación…"
	error_label.text = ""
	open_log_button.disabled = true

func _cancel_install() -> void:
	PCInstallerService.cancel_install()

func _on_status(message: String) -> void:
	status_label.text = message
	_set_busy(PCInstallerService.running)

func _on_step(index: int, total: int, title: String, state: String, detail: String) -> void:
	var node_index := index - 1
	while step_list.get_child_count() <= node_index:
		_render_step("Preparando…", "pending", "")
	var row := step_list.get_child(node_index) as HBoxContainer
	var title_label := row.get_node("Title") as Label
	var detail_label := row.get_node("Detail") as Label
	var state_label := row.get_node("State") as Label
	title_label.text = "%d/%d  %s" % [index, total, title]
	detail_label.text = detail
	state_label.text = _state_text(state)
	progress.value = PCInstallerService._progress_percent()

func _render_step(title: String, state: String, detail: String) -> void:
	var row := HBoxContainer.new()
	row.add_theme_constant_override("separation", 10)
	var labels := VBoxContainer.new()
	labels.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	var title_label := Label.new()
	title_label.name = "Title"
	title_label.text = title
	title_label.add_theme_color_override("font_color", Color("#f0f2f6"))
	var detail_label := Label.new()
	detail_label.name = "Detail"
	detail_label.text = detail
	detail_label.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	detail_label.add_theme_color_override("font_color", Color("#aeb8c7"))
	var state_label := Label.new()
	state_label.name = "State"
	state_label.text = _state_text(state)
	state_label.custom_minimum_size.x = 90
	state_label.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
	labels.add_child(title_label)
	labels.add_child(detail_label)
	row.add_child(labels)
	row.add_child(state_label)
	step_list.add_child(row)

func _state_text(state: String) -> String:
	match state:
		"running":
			return "EN CURSO"
		"done":
			return "COMPLETADO"
		"skipped":
			return "YA EXISTÍA"
		"failed":
			return "ERROR"
		_:
			return "PENDIENTE"

func _on_missing(name: String, purpose: String, package: String) -> void:
	error_label.text += "%s — %s. Instala: %s\n" % [name, purpose, package]

func _on_finished(success: bool, message: String, exit_code: int) -> void:
	_set_busy(false)
	status_label.text = message
	if success:
		error_label.text = ""
		progress.value = 100.0
		open_log_button.disabled = false
	else:
		error_label.text = message + " (código %d)" % exit_code
		open_log_button.disabled = false

func _set_busy(busy: bool) -> void:
	check_button.disabled = busy
	install_button.disabled = busy
	cancel_button.disabled = not busy
	iso_path.editable = not busy
	eu_iso_path.editable = not busy
	force_check.disabled = busy

func _open_log() -> void:
	var root := ProjectSettings.globalize_path("res://..").simplify_path()
	var log_path := root.path_join("install.log")
	if FileAccess.file_exists(log_path):
		OS.shell_open(log_path)
	else:
		error_label.text = "Todavía no existe install.log."
