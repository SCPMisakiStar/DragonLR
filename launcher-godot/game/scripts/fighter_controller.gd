extends CharacterBody3D
class_name DragonLRFighterController
## Controlador de combate por estados; el modelo visible sigue siendo un marcador temporal.

enum FighterState { IDLE, MOVING, ATTACKING, GUARDING, STUNNED, KO }

@export var player_id := 1
@export var move_speed := 5.5
@export var rules: DragonLRCombatRules
var opponent: DragonLRFighterController
var session: DragonLRGameSession
var state: FighterState = FighterState.IDLE
var health := 100.0
var _cooldown := 0.0
var _stun_timer := 0.0
var _knockback := Vector3.ZERO
var _visual: MeshInstance3D
var _material: StandardMaterial3D

func _ready() -> void:
	if rules == null:
		rules = DragonLRCombatRules.new()
	_build_placeholder_visual()

func _physics_process(delta: float) -> void:
	if session == null or session.phase != DragonLRGameSession.Phase.FIGHT or state == FighterState.KO:
		velocity = Vector3.ZERO
		return
	if session.is_hit_stopped():
		velocity = Vector3.ZERO
		return
	_cooldown = maxf(0.0, _cooldown - delta)
	if _stun_timer > 0.0:
		_stun_timer = maxf(0.0, _stun_timer - delta)
		_apply_knockback(delta)
		state = FighterState.STUNNED if _stun_timer > 0.0 else FighterState.IDLE
		return
	var prefix := "p%d_" % player_id
	var direction := Input.get_vector(prefix + "left", prefix + "right", prefix + "forward", prefix + "back")
	var guarding := Input.is_action_pressed(prefix + "guard")
	if guarding:
		state = FighterState.GUARDING
		velocity.x = move_toward(velocity.x, 0.0, move_speed * 8.0 * delta)
		velocity.z = move_toward(velocity.z, 0.0, move_speed * 8.0 * delta)
	elif _cooldown > 0.0:
		state = FighterState.ATTACKING
		velocity.x = move_toward(velocity.x, 0.0, move_speed * 8.0 * delta)
		velocity.z = move_toward(velocity.z, 0.0, move_speed * 8.0 * delta)
	else:
		state = FighterState.MOVING if direction.length_squared() > 0.01 else FighterState.IDLE
		var speed := move_speed * (1.35 if Input.is_action_pressed(prefix + "dash") else 1.0)
		velocity.x = direction.x * speed
		velocity.z = direction.y * speed
	move_and_slide()
	_face_opponent()
	if Input.is_action_just_pressed(prefix + "attack"):
		_try_attack()

func _face_opponent() -> void:
	if opponent == null:
		return
	var toward := opponent.global_position - global_position
	toward.y = 0.0
	if toward.length_squared() > 0.001:
		look_at(global_position + toward.normalized(), Vector3.UP)

func _try_attack() -> void:
	if _cooldown > 0.0 or opponent == null or opponent.state == FighterState.KO:
		return
	_cooldown = rules.attack_recovery
	state = FighterState.ATTACKING
	var toward := opponent.global_position - global_position
	toward.y = 0.0
	var distance := toward.length()
	var facing := -global_transform.basis.z
	facing.y = 0.0
	var aligned := distance > 0.001 and facing.normalized().dot(toward.normalized()) >= rules.facing_tolerance
	if distance <= rules.light_attack_range and aligned:
		session.apply_hit(player_id, rules.light_attack_damage)

func receive_hit(attacker: DragonLRFighterController, base_damage: float) -> void:
	if state == FighterState.KO:
		return
	var was_guarding := state == FighterState.GUARDING
	var damage := base_damage * (rules.guard_damage_multiplier if was_guarding else 1.0)
	health = maxf(0.0, health - damage)
	_stun_timer = rules.hit_stun_seconds * (0.35 if was_guarding else 1.0)
	var away := global_position - attacker.global_position
	away.y = 0.0
	if away.length_squared() > 0.001:
		_knockback = away.normalized() * rules.knockback_strength
	if health <= 0.0:
		state = FighterState.KO
		_stun_timer = 0.0
	if _material != null:
		_material.albedo_color = Color("#f7d36a")
		get_tree().create_timer(0.12).timeout.connect(_restore_color)

func _apply_knockback(delta: float) -> void:
	velocity.x = _knockback.x
	velocity.z = _knockback.z
	_knockback = _knockback.move_toward(Vector3.ZERO, 18.0 * delta)
	move_and_slide()

func _restore_color() -> void:
	if _material != null:
		_material.albedo_color = Color("#36a7ff") if player_id == 1 else Color("#ff654f")

func _build_placeholder_visual() -> void:
	_visual = MeshInstance3D.new()
	_visual.name = "TemporaryFighterProxy"
	var capsule := CapsuleMesh.new()
	capsule.radius = 0.42
	capsule.height = 1.9
	_visual.mesh = capsule
	_material = StandardMaterial3D.new()
	_material.albedo_color = Color("#36a7ff") if player_id == 1 else Color("#ff654f")
	_visual.material_override = _material
	add_child(_visual)
	var collider := CollisionShape3D.new()
	var shape := CapsuleShape3D.new()
	shape.radius = 0.42
	shape.height = 1.9
	collider.shape = shape
	add_child(collider)
