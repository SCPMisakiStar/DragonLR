extends Area3D
class_name DragonLRHitbox
## Volumen ofensivo temporal. Solo detecta hurtboxes durante la ventana activa.

var attacker: DragonLRFighterController
var damage := 8.0
var _already_hit := false
var _box_shape: BoxShape3D

func configure(owner_fighter: DragonLRFighterController, box_size: Vector3, local_offset: Vector3) -> void:
	attacker = owner_fighter
	collision_layer = 0
	collision_mask = 2
	monitorable = false
	monitoring = false
	position = local_offset
	if _box_shape == null:
		var volume := CollisionShape3D.new()
		volume.name = "AttackVolume"
		_box_shape = BoxShape3D.new()
		volume.shape = _box_shape
		add_child(volume)
	_box_shape.size = box_size
	area_entered.connect(_on_area_entered)

func activate(hit_damage: float) -> void:
	damage = hit_damage
	_already_hit = false
	set_deferred("monitoring", true)

func deactivate() -> void:
	set_deferred("monitoring", false)

func _on_area_entered(area: Area3D) -> void:
	if _already_hit or attacker == null or not (area is DragonLRHurtbox):
		return
	var hurtbox := area as DragonLRHurtbox
	if hurtbox.fighter == null or hurtbox.fighter != attacker.opponent:
		return
	_already_hit = true
	deactivate()
	if attacker.session != null:
		attacker.session.apply_hit(attacker.player_id, damage)
