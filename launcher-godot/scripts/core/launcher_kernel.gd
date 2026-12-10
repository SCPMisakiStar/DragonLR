extends Node
## Coordinador común del launcher. La UI no debe ejecutar servicios de plataforma directamente.

signal screen_changed(screen_id: String, title: String)
signal status_changed(message: String)
signal action_requested(action_id: String, payload: Dictionary)
signal action_executed(action_id: String, payload: Dictionary)
signal operation_started(operation_id: String)
signal operation_progress(operation_id: String, percent: float, message: String)
signal operation_finished(operation_id: String, message: String)
signal operation_failed(operation_id: String, message: String)

var current_screen_id := "home"
var current_screen_title := "Inicio"
var current_status := "Preparando launcher"
var _action_handlers: Dictionary = {}

func navigate(screen_id: String, title: String) -> void:
	current_screen_id = screen_id
	current_screen_title = title
	screen_changed.emit(screen_id, title)

func publish_status(message: String) -> void:
	current_status = message
	status_changed.emit(message)

func register_action(action_id: String, handler: Callable) -> void:
	if action_id.is_empty() or not handler.is_valid():
		push_error("LauncherKernel: acción o callback no válido.")
		return
	_action_handlers[action_id] = handler

func unregister_action(action_id: String) -> void:
	_action_handlers.erase(action_id)

func dispatch_action(action_id: String, payload: Dictionary = {}) -> bool:
	if not _action_handlers.has(action_id):
		action_requested.emit(action_id, payload)
		return false
	var handler: Callable = _action_handlers[action_id]
	if not handler.is_valid():
		_action_handlers.erase(action_id)
		action_requested.emit(action_id, payload)
		return false
	handler.call(payload)
	action_executed.emit(action_id, payload)
	return true

func report_operation_started(operation_id: String) -> void:
	operation_started.emit(operation_id)

func report_operation_progress(operation_id: String, percent: float, message: String) -> void:
	operation_progress.emit(operation_id, clampf(percent, 0.0, 100.0), message)

func report_operation_finished(operation_id: String, message: String) -> void:
	operation_finished.emit(operation_id, message)

func report_operation_failed(operation_id: String, message: String) -> void:
	operation_failed.emit(operation_id, message)
