extends RefCounted
class_name DragonLRInputProfile
## Perfil de controles editable. Las acciones son abstractas y no dependen del teclado físico.

const DEFAULT_BINDINGS := {
	"p1_left": KEY_A, "p1_right": KEY_D, "p1_forward": KEY_W, "p1_back": KEY_S,
	"p1_attack": KEY_F, "p1_guard": KEY_G, "p1_dash": KEY_SHIFT,
	"p2_left": KEY_LEFT, "p2_right": KEY_RIGHT, "p2_forward": KEY_UP, "p2_back": KEY_DOWN,
	"p2_attack": KEY_K, "p2_guard": KEY_L, "p2_dash": KEY_KP_1
}

var bindings: Dictionary = DEFAULT_BINDINGS.duplicate(true)

func apply() -> void:
	for action in bindings:
		_ensure_action(String(action), int(bindings[action]))

func rebind(action: String, keycode: Key) -> void:
	bindings[action] = keycode
	_ensure_action(action, keycode)

func get_key(action: String) -> int:
	return int(bindings.get(action, KEY_NONE))

func save_to_user_config(path := "user://dragonlr_controls.cfg") -> Error:
	var config := ConfigFile.new()
	for action in bindings:
		config.set_value("controls", String(action), int(bindings[action]))
	return config.save(path)

func load_from_user_config(path := "user://dragonlr_controls.cfg") -> Error:
	var config := ConfigFile.new()
	var error := config.load(path)
	if error != OK:
		apply()
		return error
	for action in DEFAULT_BINDINGS:
		bindings[action] = int(config.get_value("controls", action, DEFAULT_BINDINGS[action]))
	apply()
	return OK

func _ensure_action(action: String, keycode: int) -> void:
	if not InputMap.has_action(action):
		InputMap.add_action(action)
	for old_event in InputMap.action_get_events(action):
		if old_event is InputEventKey:
			InputMap.action_erase_event(action, old_event)
	var event := InputEventKey.new()
	event.physical_keycode = keycode
	InputMap.action_add_event(action, event)
