extends Resource
class_name LauncherAction
## Acción reutilizable que puede asignarse a distintos botones desde el Inspector.
## El identificador debe estar registrado en LauncherKernel antes de ejecutarse.

@export var action_id: StringName
@export var payload: Dictionary = {}

func execute(extra_payload: Dictionary = {}) -> bool:
	if action_id.is_empty():
		push_warning("LauncherAction: falta configurar action_id.")
		return false

	var final_payload := payload.duplicate(true)
	for key in extra_payload:
		final_payload[key] = extra_payload[key]

	return LauncherKernel.dispatch_action(String(action_id), final_payload)
