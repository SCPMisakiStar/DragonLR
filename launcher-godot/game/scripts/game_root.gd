extends Node3D
## Integra la sesión de combate experimental con dos luchadores y cámara dinámica.

const SESSION_SCRIPT = preload("res://game/scripts/game_session.gd")
const FIGHTER_SCRIPT = preload("res://game/scripts/fighter_controller.gd")
const CAMERA_SCRIPT = preload("res://game/scripts/battle_camera.gd")

var control_profile: DragonLRInputProfile
var session: DragonLRGameSession
var fighter_one: DragonLRFighterController
var fighter_two: DragonLRFighterController
var timer_label: Label
var status_label: Label
var health_one: ProgressBar
var health_two: ProgressBar

func _ready() -> void:
	_configure_controls()
	_build_environment()
	_build_stage()
	_build_fighters()
	_build_camera()
	_build_hud()
	session = SESSION_SCRIPT.new() as DragonLRGameSession
	session.name = "GameSession"
	add_child(session)
	session.register_fighter(1, fighter_one)
	session.register_fighter(2, fighter_two)
	fighter_one.session = session
	fighter_two.session = session
	fighter_one.opponent = fighter_two
	fighter_two.opponent = fighter_one
	session.timer_changed.connect(_on_timer_changed)
	session.status_changed.connect(_on_status_changed)
	session.fighter_health_changed.connect(_on_health_changed)
	session.round_finished.connect(_on_round_finished)
	session.start_round()

func _configure_controls() -> void:
	control_profile = DragonLRInputProfile.new()
	control_profile.load_from_user_config()
	control_profile.apply()

func _build_environment() -> void:
	var world := WorldEnvironment.new()
	var environment := Environment.new()
	environment.background_mode = Environment.BG_SKY
	environment.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	environment.ambient_light_color = Color("#8395b4")
	environment.ambient_light_energy = 0.7
	world.environment = environment
	add_child(world)
	var sun := DirectionalLight3D.new()
	sun.rotation_degrees = Vector3(-48.0, -28.0, 0.0)
	sun.light_energy = 1.35
	add_child(sun)

func _build_stage() -> void:
	var stage := StaticBody3D.new()
	stage.name = "TemporaryStage"
	var mesh_instance := MeshInstance3D.new()
	var mesh := BoxMesh.new()
	mesh.size = Vector3(28.0, 0.3, 14.0)
	mesh_instance.mesh = mesh
	var material := StandardMaterial3D.new()
	material.albedo_color = Color("#28384a")
	material.roughness = 0.92
	mesh_instance.material_override = material
	stage.add_child(mesh_instance)
	var collider := CollisionShape3D.new()
	var shape := BoxShape3D.new()
	shape.size = mesh.size
	collider.shape = shape
	stage.add_child(collider)
	stage.position.y = -0.15
	add_child(stage)

func _build_fighters() -> void:
	fighter_one = FIGHTER_SCRIPT.new() as DragonLRFighterController
	fighter_one.name = "Player1"
	fighter_one.player_id = 1
	fighter_one.position = Vector3(-2.2, 0.98, 0.0)
	add_child(fighter_one)
	fighter_two = FIGHTER_SCRIPT.new() as DragonLRFighterController
	fighter_two.name = "Player2"
	fighter_two.player_id = 2
	fighter_two.position = Vector3(2.2, 0.98, 0.0)
	add_child(fighter_two)

func _build_camera() -> void:
	var camera := CAMERA_SCRIPT.new() as DragonLRBattleCamera
	camera.name = "BattleCamera"
	camera.position = Vector3(0.0, 5.8, 14.0)
	camera.fighter_a = fighter_one
	camera.fighter_b = fighter_two
	add_child(camera)
	camera.look_at(Vector3(0.0, 1.0, 0.0), Vector3.UP)

func _build_hud() -> void:
	var layer := CanvasLayer.new()
	layer.name = "BattleHUD"
	add_child(layer)
	var panel := PanelContainer.new()
	panel.position = Vector2(18.0, 18.0)
	panel.custom_minimum_size = Vector2(470.0, 190.0)
	layer.add_child(panel)
	var column := VBoxContainer.new()
	panel.add_child(column)
	var title := Label.new()
	title.text = "DRAGONLR · GODOT COMBAT TEST"
	title.add_theme_font_size_override("font_size", 18)
	column.add_child(title)
	timer_label = Label.new()
	timer_label.text = "TIEMPO: 99"
	column.add_child(timer_label)
	health_one = _add_health_bar(column, "P1 · VIDA", Color("#36a7ff"))
	health_two = _add_health_bar(column, "P2 · VIDA", Color("#ff654f"))
	status_label = Label.new()
	status_label.text = "PREPARANDO COMBATE"
	column.add_child(status_label)
	var controls := Label.new()
	controls.text = "P1: WASD + F atacar  |  P2: Flechas + K atacar"
	controls.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	column.add_child(controls)
	var buttons := HBoxContainer.new()
	column.add_child(buttons)
	var reset_button := Button.new()
	reset_button.text = "NUEVA RONDA"
	reset_button.pressed.connect(_restart_round)
	buttons.add_child(reset_button)
	var return_button := Button.new()
	return_button.text = "VOLVER AL LAUNCHER"
	return_button.pressed.connect(func(): get_tree().change_scene_to_file("res://Main.tscn"))
	buttons.add_child(return_button)

func _add_health_bar(parent: VBoxContainer, caption: String, tint: Color) -> ProgressBar:
	var label := Label.new()
	label.text = caption
	label.add_theme_color_override("font_color", tint)
	parent.add_child(label)
	var bar := ProgressBar.new()
	bar.min_value = 0.0
	bar.max_value = 100.0
	bar.value = 100.0
	bar.custom_minimum_size = Vector2(420.0, 16.0)
	bar.show_percentage = false
	parent.add_child(bar)
	return bar

func _restart_round() -> void:
	fighter_one.reset_for_round(Vector3(-2.2, 0.98, 0.0))
	fighter_two.reset_for_round(Vector3(2.2, 0.98, 0.0))
	session.health[1] = 100.0
	session.health[2] = 100.0
	health_one.value = 100.0
	health_two.value = 100.0
	session.phase = DragonLRGameSession.Phase.READY
	session.start_round()

func _on_timer_changed(value: int) -> void:
	timer_label.text = "TIEMPO: %02d" % value

func _on_status_changed(message: String) -> void:
	status_label.text = message

func _on_health_changed(player_id: int, value: float) -> void:
	if player_id == 1:
		health_one.value = value
	else:
		health_two.value = value

func _on_round_finished(winner_id: int) -> void:
	status_label.text = "RONDA TERMINADA · GANA P%d" % winner_id
