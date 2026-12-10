extends Button
## Botón reutilizable: asigna un recurso LauncherAction desde el Inspector.

@export var action: LauncherAction

func _ready() -> void:
	pressed.connect(_execute_action)

func _execute_action() -> void:
	if action == null:
		push_warning("LauncherActionButton: asigna una acción en el Inspector.")
		return
	if not action.execute():
		push_warning("LauncherActionButton: la acción no está registrada o no pudo ejecutarse.")
