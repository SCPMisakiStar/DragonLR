extends Node3D
## Punto de composición inicial del runtime de combate de DragonLR en Godot.
## Esta escena valida cámara, iluminación, geometría temporal y HUD; no simula aún una pelea.

const FLOOR_SIZE := Vector2(22.0, 14.0)

func _ready() -> void:
	_build_environment()
	_build_stage_blockout()
	_build_fighter_marker("P1", Vector3(-2.2, 0.95, 0.0), Color("#36a7ff"))
	_build_fighter_marker("P2", Vector3(2.2, 0.95, 0.0), Color("#ff654f"))
	_build_camera()
	_build_hud()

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

func _build_stage_blockout() -> void:
	var floor := MeshInstance3D.new()
	floor.name = "StageBlockout"
	var mesh := PlaneMesh.new()
	mesh.size = FLOOR_SIZE
	floor.mesh = mesh
	var material := StandardMaterial3D.new()
	material.albedo_color = Color("#28384a")
	material.roughness = 0.92
	floor.material_override = material
	add_child(floor)

	var grid := MeshInstance3D.new()
	grid.name = "StageCenterMarker"
	var marker_mesh := BoxMesh.new()
	marker_mesh.size = Vector3(0.035, 0.012, 8.0)
	grid.mesh = marker_mesh
	grid.position = Vector3(0.0, 0.012, 0.0)
	var marker_material := StandardMaterial3D.new()
	marker_material.albedo_color = Color("#71849b")
	grid.material_override = marker_material
	add_child(grid)

func _build_fighter_marker(label: String, world_position: Vector3, tint: Color) -> void:
	var fighter := Node3D.new()
	fighter.name = label
	fighter.position = world_position
	add_child(fighter)

	var body := MeshInstance3D.new()
	body.name = "TemporaryFighterProxy"
	var capsule := CapsuleMesh.new()
	capsule.radius = 0.42
	capsule.height = 1.9
	body.mesh = capsule
	var material := StandardMaterial3D.new()
	material.albedo_color = tint
	material.metallic = 0.05
	material.roughness = 0.72
	body.material_override = material
	fighter.add_child(body)

	var tag := Label3D.new()
	tag.text = label
	tag.position = Vector3(0.0, 1.35, 0.0)
	tag.billboard = BaseMaterial3D.BILLBOARD_ENABLED
	tag.font_size = 48
	tag.modulate = tint
	fighter.add_child(tag)

func _build_camera() -> void:
	var camera := Camera3D.new()
	camera.name = "BattleCamera"
	camera.position = Vector3(0.0, 6.2, 13.5)
	camera.fov = 42.0
	camera.current = true
	add_child(camera)
	camera.look_at(Vector3(0.0, 1.0, 0.0), Vector3.UP)

func _build_hud() -> void:
	var layer := CanvasLayer.new()
	layer.name = "RuntimeHUD"
	add_child(layer)

	var panel := PanelContainer.new()
	panel.name = "StatusPanel"
	panel.position = Vector2(20.0, 20.0)
	panel.custom_minimum_size = Vector2(440.0, 96.0)
	layer.add_child(panel)

	var column := VBoxContainer.new()
	panel.add_child(column)

	var title := Label.new()
	title.text = "DRAGONLR · GAME RUNTIME GODOT"
	title.add_theme_font_size_override("font_size", 18)
	column.add_child(title)

	var status := Label.new()
	status.text = "ENTORNO 3D EXPERIMENTAL · SISTEMAS DE COMBATE PENDIENTES"
	status.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	status.add_theme_font_size_override("font_size", 12)
	column.add_child(status)

	var return_button := Button.new()
	return_button.text = "VOLVER AL LAUNCHER"
	return_button.pressed.connect(func() -> void:
		get_tree().change_scene_to_file("res://Main.tscn")
	)
	column.add_child(return_button)
