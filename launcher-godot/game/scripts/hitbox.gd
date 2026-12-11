extends Area3D
class_name DragonLRHitbox
## Volumen ofensivo temporal. Solo detecta al rival durante la ventana activa.

var attacker: DragonLRFighterController
var damage := 8.0
var _already_hit := false

func configure(owner_fighter: DragonLRFighterController, box_size: Vector3, local_offset: Vector3, hit_damage: float) -> void:
	attacker = owner_fighter
	damage = hit_damage
	collision_layer = 0
	collision_mask = 1
	monitorable = false
	monitoring = false
	position = local_offset
	var volume := CollisionShape3D.new()
	volume.name = "AttackVolume"
	var shape := BoxShape3D.new()
	shape.size = box_size
	volume.shape = shape
	add_child(volume)
	body_entered.connect(_on_body_entered)

func activate() -> void:
	_already_hit = false
	set_deferred("monitoring", true)

func deactivate() -> void:
	set_deferred("monitoring", false)

func _on_body_entered(body: Node3D) -> void:
	if _already_hit or attacker == null or body != attacker.opponent:
		return
	_already_hit = true
	deactivate()
	if attacker.session != null:
		attacker.session.apply_hit(attacker.player_id, damage)
