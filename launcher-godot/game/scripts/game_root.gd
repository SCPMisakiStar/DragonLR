extends Node3D
## Runtime experimental: sesión, dos combatientes de prueba, cámara dinámica y HUD.

const SESSION_SCRIPT = preload("res://game/scripts/game_session.gd")
const FIGHTER_SCRIPT = preload("res://game/scripts/fighter_controller.gd")
const CAMERA_SCRIPT = preload("res://game/scripts/battle_camera.gd")
var session: DragonLRGameSession
var status_label: Label
var timer_label: Label
var health_bars: Dictionary = {}

func _ready() -> void:
	_setup_input_map()
	_build_environment()
	_build_stage()
	_build_fighters()
	_build_camera()
	_build_hud()
	session.start_round()

func _setup_input_map() -> void:
	_add_key_action("p1_left", KEY_A)
	_add_key_action("p1_right", KEY_D)
	_add_key_action("p1_forward", KEY_W)
	_add_key_action("p1_back", KEY_S)
	_add_key_action("p1_attack", KEY_F)
	_add_key_action("p2_left", KEY_LEFT)
	_add_key_action("p2_right", KEY_RIGHT)
	_add_key_action("p2_forward", KEY_UP)
	_add_key_action("p2_back", KEY_DOWN)
	_add_key_action("p2_attack", KEY_KP_0)

func _add_key_action(action: String, keycode: Key) -> void:
	if not InputMap.has_action(action):
		InputMap.add_action(action)
	var event := InputEventKey.new()
	event.physical_keycode = keycode
	for existing in InputMap.action_get_events(action):
		if existing is InputEventKey and existing.physical_keycode == keycode:
			return
	InputMap.action_add_event(action, event)

func _build_environment() -> void:
	var world := WorldEnvironment.new()
	var environment := Environment.new()
	environment.background_mode = Environment.BG_SKY
	environment.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	environment.ambient_light_color = Color("#8395b4")
	environment.ambient_light_energy = 0.65
	world.environment = environment
	add_child(world)
	var sun := DirectionalLight3D.new()
	sun.name = "KeyLight"
	sun.rotation_degrees = Vector3(-48.0, -28.0, 0.0)
	sun.light_energy = 1.35
	add_child(sun)

func _build_stage() -> void:
	var floor_body := StaticBody3D.new()
	floor_body.name = "TemporaryStage"
	add_child(floor_body)
	var floor := MeshInstance3D.new()
	var mesh := PlaneMesh.new()
	mesh.size = Vector2(22.0, 14.0)
	floor.mesh = mesh
	var material := StandardMaterial3D.new()
	material.albedo_color = Color("#28384a")
	material.roughness = 0.92
	floor.material_override = material
	floor_body.add_child(floor)
	var collision := CollisionShape3D.new()
	var shape := BoxShape3D.new()
	shape.size = Vector3(22.0, 0.2, 14.0)
	collision.shape = shape
	collision.position.y = -0.1
	floor_body.add_child(collision)

func _build_fighters() -> void:
	session = SESSION_SCRIPT.new()
	session.name = "GameSession"
	add_child(session)
	session.status_changed.connect(_on_status_changed)
	session.timer_changed.connect(_on_timer_changed)
	session.fighter_health_changed.connect(_on_health_changed)
	session.round_finished.connect(_on_round_finished)
	var p1 := _create_fighter(1, Vector3(-2.2, 0.95, 0.0))
	var p2 := _create_fighter(2, Vector3(2.2, 0.95, 0.0))
	p1.opponent = p2
	p2.opponent = p1
	p1.session = session
	p2.session = session
	session.register_fighter(1, p1)
	session.register_fighter(2, p2)

func _create_fighter(player_id: int, spawn: Vector3) -> DragonLRFighterController:
	var fighter := FIGHTER_SCRIPT.new() as DragonLRFighterController
	fighter.name = "P%d" % player_id
	fighter.player_id = player_id
	fighter.position = spawn
	add_child(fighter)
	return fighter

func _build_camera() -> void:
	var camera := CAMERA_SCRIPT.new() as DragonLRBattleCamera
	camera.name = "BattleCamera"
	camera.position = Vector3(0.0, 6.0, 13.0)
	camera.current = true
	add_child(camera)
	camera.fighter_a = get_node("P1")
	camera.fighter_b = get_node("P2")

func _build_hud() -> void:
	var layer := CanvasLayer.new()
	layer.name = "RuntimeHUD"
	add_child(layer)
	var root := VBoxContainer.new()
	root.position = Vector2(20.0, 16.0)
	root.custom_minimum_size = Vector2(520.0, 0.0)
	layer.add_child(root)
	var title := Label.new()
	title.text = "DRAGONLR · COMBATE EXPERIMENTAL GODOT"
	title.add_theme_font_size_override("font_size", 18)
	root.add_child(title)
	var health_row := HBoxContainer.new()
	root.add_child(health_row)
	for player_id in [1, 2]:
		var bar := ProgressBar.new()
		bar.custom_minimum_size = Vector2(210.0, 18.0)
		bar.max_value = 100.0
		bar.value = 100.0
		bar.show_percentage = false
		health_bars[player_id] = bar
		health_row.add_child(bar)
	timer_label = Label.new()
	timer_label.text = "99"
	timer_label.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
	timer_label.add_theme_font_size_override("font_size", 24)
	root.add_child(timer_label)
	status_label = Label.new()
	status_label.text = "Preparando combate..."
	root.add_child(status_label)
	var controls := Label.new()
	controls.text = "P1: WASD + F   |   P2: Flechas + 0 del teclado numérico"
	controls.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	root.add_child(controls)
	var return_button := Button.new()
	return_button.text = "VOLVER AL LAUNCHER"
	return_button.pressed.connect(func() -> void: get_tree().change_scene_to_file("res://Main.tscn"))
	root.add_child(return_button)

func _on_status_changed(message: String) -> void:
	status_label.text = message

func _on_timer_changed(seconds_left: int) -> void:
	timer_label.text = str(seconds_left)

func _on_health_changed(player_id: int, value: float) -> void:
	health_bars[player_id].value = value

func _on_round_finished(winner_id: int) -> void:
	status_label.text = "RONDA TERMINADA · GANA JUGADOR %d" % winner_id
