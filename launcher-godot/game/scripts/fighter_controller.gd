extends CharacterBody3D
class_name DragonLRFighterController
## Controlador experimental con hitbox/hurtbox y cadena de tres ataques.

enum FighterState { IDLE, MOVING, ATTACKING, GUARDING, STUNNED, KO }
enum AttackPhase { NONE, STARTUP, ACTIVE, RECOVERY }

@export var player_id := 1
@export var move_speed := 5.5
@export var rules: DragonLRCombatRules
@export var light_attack: DragonLRAttackData
@export var combo_attacks: Array[DragonLRAttackData] = []

var opponent: DragonLRFighterController
var session: DragonLRGameSession
var state: FighterState = FighterState.IDLE
var health := 100.0
var _stun_timer := 0.0
var _knockback := Vector3.ZERO
var _attack_phase := AttackPhase.NONE
var _attack_timer := 0.0
var _combo_index := 0
var _combo_buffered := false
var _current_attack: DragonLRAttackData
var _hitbox: DragonLRHitbox
var _hurtbox: DragonLRHurtbox
var _visual: MeshInstance3D
var _material: StandardMaterial3D
var _animation_driver: DragonLRFighterAnimationDriver

func _ready() -> void:
	if rules == null:
		rules = DragonLRCombatRules.new()
	_ensure_attack_chain()
	_build_placeholder_visual()
	_build_animation_driver()
	_build_hurtbox()
	_build_hitbox()

func _ensure_attack_chain() -> void:
	if combo_attacks.is_empty():
		if light_attack == null:
			light_attack = DragonLRAttackData.new()
			light_attack.display_name = "Jab"
			light_attack.damage = rules.light_attack_damage
			light_attack.recovery_seconds = rules.attack_recovery
		combo_attacks.append(light_attack)
		var cross := DragonLRAttackData.new()
		cross.display_name = "Cross"
		cross.startup_seconds = 0.15
		cross.active_seconds = 0.11
		cross.recovery_seconds = 0.31
		cross.damage = 10.0
		cross.combo_window_seconds = 0.24
		cross.hitbox_size = Vector3(1.4, 1.4, 1.55)
		cross.hitbox_offset = Vector3(0.0, 0.98, -1.12)
		combo_attacks.append(cross)
		var finisher := DragonLRAttackData.new()
		finisher.display_name = "Finisher"
		finisher.startup_seconds = 0.22
		finisher.active_seconds = 0.14
		finisher.recovery_seconds = 0.52
		finisher.damage = 15.0
		finisher.combo_window_seconds = 0.0
		finisher.hitbox_size = Vector3(1.65, 1.5, 1.8)
		finisher.hitbox_offset = Vector3(0.0, 1.0, -1.28)
		combo_attacks.append(finisher)
	elif light_attack != null and combo_attacks[0] != light_attack:
		combo_attacks.push_front(light_attack)

func _physics_process(delta: float) -> void:
	if session == null or session.phase != DragonLRGameSession.Phase.FIGHT or state == FighterState.KO:
		velocity = Vector3.ZERO
		_update_animation()
		return
	if session.is_hit_stopped():
		velocity = Vector3.ZERO
		_update_animation()
		return
	if _attack_phase != AttackPhase.NONE:
		_process_attack(delta)
		velocity.x = move_toward(velocity.x, 0.0, move_speed * 8.0 * delta)
		velocity.z = move_toward(velocity.z, 0.0, move_speed * 8.0 * delta)
		move_and_slide()
		_update_animation()
		return
	if _stun_timer > 0.0:
		_stun_timer = maxf(0.0, _stun_timer - delta)
		_apply_knockback(delta)
		state = FighterState.STUNNED if _stun_timer > 0.0 else FighterState.IDLE
		_update_animation()
		return
	var prefix := "p%d_" % player_id
	var direction := Input.get_vector(prefix + "left", prefix + "right", prefix + "forward", prefix + "back")
	var guarding := Input.is_action_pressed(prefix + "guard")
	if guarding:
		state = FighterState.GUARDING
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
	_update_animation()

func _face_opponent() -> void:
	if opponent == null:
		return
	var toward := opponent.global_position - global_position
	toward.y = 0.0
	if toward.length_squared() > 0.001:
		look_at(global_position + toward.normalized(), Vector3.UP)

func _try_attack() -> void:
	if _attack_phase != AttackPhase.NONE or opponent == null or opponent.state == FighterState.KO:
		return
	_combo_index = 0
	_combo_buffered = false
	_start_attack(_combo_index)

func _start_attack(index: int) -> void:
	if index < 0 or index >= combo_attacks.size():
		_finish_attack()
		return
	_combo_index = index
	_current_attack = combo_attacks[index]
	_hitbox.configure(self, _current_attack.hitbox_size, _current_attack.hitbox_offset)
	_attack_phase = AttackPhase.STARTUP
	_attack_timer = _current_attack.startup_seconds
	state = FighterState.ATTACKING
	if _attack_timer <= 0.0:
		_begin_active_attack()

func _process_attack(delta: float) -> void:
	var prefix := "p%d_" % player_id
	if Input.is_action_just_pressed(prefix + "attack") and _combo_index < combo_attacks.size() - 1:
		if _attack_phase == AttackPhase.STARTUP or _attack_phase == AttackPhase.ACTIVE:
			_combo_buffered = true
		elif _attack_phase == AttackPhase.RECOVERY and _attack_timer <= _current_attack.combo_window_seconds:
			_combo_buffered = true
	_attack_timer -= delta
	if _attack_timer > 0.0:
		return
	match _attack_phase:
		AttackPhase.STARTUP:
			_begin_active_attack()
		AttackPhase.ACTIVE:
			_hitbox.deactivate()
			_attack_phase = AttackPhase.RECOVERY
			_attack_timer = _current_attack.recovery_seconds
			if _attack_timer <= 0.0:
				_finish_attack()
		AttackPhase.RECOVERY:
			_finish_attack()

func _begin_active_attack() -> void:
	_attack_phase = AttackPhase.ACTIVE
	_attack_timer = _current_attack.active_seconds
	_hitbox.activate(_current_attack.damage)
	if _attack_timer <= 0.0:
		_hitbox.deactivate()
		_attack_phase = AttackPhase.RECOVERY
		_attack_timer = _current_attack.recovery_seconds

func _finish_attack() -> void:
	_hitbox.deactivate()
	if _combo_buffered and _combo_index < combo_attacks.size() - 1 and state != FighterState.KO:
		_combo_buffered = false
		_start_attack(_combo_index + 1)
		return
	_attack_phase = AttackPhase.NONE
	_attack_timer = 0.0
	_combo_index = 0
	_combo_buffered = false
	if state != FighterState.KO and _stun_timer <= 0.0:
		state = FighterState.IDLE

func receive_hit(attacker: DragonLRFighterController, base_damage: float) -> void:
	if state == FighterState.KO:
		return
	var was_guarding := state == FighterState.GUARDING
	var damage := base_damage * (rules.guard_damage_multiplier if was_guarding else 1.0)
	health = maxf(0.0, health - damage)
	_hitbox.deactivate()
	_attack_phase = AttackPhase.NONE
	_attack_timer = 0.0
	_combo_index = 0
	_combo_buffered = false
	_stun_timer = rules.hit_stun_seconds * (0.35 if was_guarding else 1.0)
	var away := global_position - attacker.global_position
	away.y = 0.0
	if away.length_squared() > 0.001:
		_knockback = away.normalized() * rules.knockback_strength
	if health <= 0.0:
		state = FighterState.KO
		_stun_timer = 0.0
	else:
		state = FighterState.STUNNED if not was_guarding else FighterState.GUARDING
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

func _build_animation_driver() -> void:
	_animation_driver = DragonLRFighterAnimationDriver.new()
	_animation_driver.name = "FighterAnimationPlayer"
	add_child(_animation_driver)
	_animation_driver.play_for(FighterState.IDLE, AttackPhase.NONE, 0, false, false)

func _update_animation() -> void:
	if _animation_driver == null:
		return
	var prefix := "p%d_" % player_id
	var dashing := state == FighterState.MOVING and Input.is_action_pressed(prefix + "dash")
	_animation_driver.play_for(state, _attack_phase, _combo_index, dashing, _knockback.length_squared() > 0.01)

func _build_hitbox() -> void:
	_hitbox = DragonLRHitbox.new()
	_hitbox.name = "AttackHitbox"
	add_child(_hitbox)
	_hitbox.configure(self, combo_attacks[0].hitbox_size, combo_attacks[0].hitbox_offset)

func _build_hurtbox() -> void:
	_hurtbox = DragonLRHurtbox.new()
	_hurtbox.name = "Hurtbox"
	add_child(_hurtbox)
	_hurtbox.configure(self)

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

func reset_for_round(spawn_position: Vector3) -> void:
	global_position = spawn_position
	velocity = Vector3.ZERO
	health = 100.0
	state = FighterState.IDLE
	_stun_timer = 0.0
	_knockback = Vector3.ZERO
	_attack_phase = AttackPhase.NONE
	_attack_timer = 0.0
	_combo_index = 0
	_combo_buffered = false
	if _hitbox != null:
		_hitbox.deactivate()
	if _material != null:
		_material.albedo_color = Color("#36a7ff") if player_id == 1 else Color("#ff654f")
