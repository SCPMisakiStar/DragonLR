extends CharacterBody3D
class_name DragonLRFighterController
## Controlador de prueba reemplazable por rigs y animaciones originales.

@export var player_id := 1
@export var move_speed := 5.5
@export var attack_range := 2.25
@export var attack_damage := 8.0
@export var attack_cooldown := 0.55
var opponent: DragonLRFighterController
var session: DragonLRGameSession
var _cooldown := 0.0
var _visual: MeshInstance3D

func _ready() -> void:
	_build_placeholder_visual()

func _physics_process(delta: float) -> void:
	if session == null or session.phase != DragonLRGameSession.Phase.FIGHT:
		velocity = Vector3.ZERO
		move_and_slide()
		return
	_cooldown = maxf(0.0, _cooldown - delta)
	var prefix := "p%d_" % player_id
	var direction := Input.get_vector(prefix + "left", prefix + "right", prefix + "forward", prefix + "back")
	velocity.x = direction.x * move_speed
	velocity.z = direction.y * move_speed
	move_and_slide()
	if opponent != null:
		var toward := opponent.global_position - global_position
		toward.y = 0.0
		if toward.length_squared() > 0.001:
			look_at(global_position + toward.normalized(), Vector3.UP)
	if Input.is_action_just_pressed(prefix + "attack"):
		_try_attack()

func _try_attack() -> void:
	if _cooldown > 0.0 or opponent == null or session == null:
		return
	_cooldown = attack_cooldown
	var distance := global_position.distance_to(opponent.global_position)
	if distance <= attack_range:
		session.apply_hit(player_id, attack_damage)

func _build_placeholder_visual() -> void:
	_visual = MeshInstance3D.new()
	_visual.name = "TemporaryFighterProxy"
	var capsule := CapsuleMesh.new()
	capsule.radius = 0.42
	capsule.height = 1.9
	_visual.mesh = capsule
	var material := StandardMaterial3D.new()
	material.albedo_color = Color("#36a7ff") if player_id == 1 else Color("#ff654f")
	_visual.material_override = material
	add_child(_visual)
	var collider := CollisionShape3D.new()
	var shape := CapsuleShape3D.new()
	shape.radius = 0.42
	shape.height = 1.9
	collider.shape = shape
	add_child(collider)
