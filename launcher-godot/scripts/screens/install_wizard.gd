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

func _ready() -> void:
	$IsoRow/BrowseIso.pressed.connect(func(): iso_dialog.popup_centered())
	$EuRow/BrowseEuIso.pressed.connect(func(): eu_iso_dialog.popup_centered())
	iso_dialog.file_selected.connect(func(path: String): iso_path.text = path)
	eu_iso_dialog.file_selected.connect(func(path: String): eu_iso_path.text = path)
	check_button.pressed.connect(_check_requirements)
	install_button.pressed.connect(_start_install)
	cancel_button.pressed.connect(_cancel_install)
	open_log_button.pressed.connect(_open_log)
	PCInstallerService.status_updated.connect(_on_status)
	PCInstallerService.step_updated.connect(_on_step)
	PCInstallerService.installation_finished.connect(_on_finished)
	PCInstallerService.missing_requirement.connect(_on_missing)
	_set_busy(PCInstallerService.running)
	if not PCInstallerService.can_run():
		status_label.text = "Este instalador se ejecuta en Linux y macOS. Puedes editar esta interfaz en Android, pero el puente Android todavía está pendiente."
		check_button.disabled = true
		install_button.disabled = true
	for row in PCInstallerService.get_step_rows():
		_render_step(str(row.get("title", "")), str(row.get("state", "pending")), str(row.get("detail", "")))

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
