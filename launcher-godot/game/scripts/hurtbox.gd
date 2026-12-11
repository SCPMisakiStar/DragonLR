extends Area3D
class_name DragonLRHurtbox
## Volumen defensivo persistente del luchador. No aplica daño por sí mismo.

var fighter: DragonLRFighterController

func configure(owner_fighter: DragonLRFighterController, capsule_radius := 0.48, capsule_height := 1.75) -> void:
	fighter = owner_fighter
	collision_layer = 2
	collision_mask = 0
	monitoring = false
	monitorable = true
	position = Vector3(0.0, 0.95, 0.0)
	var collider := CollisionShape3D.new()
	collider.name = "HurtVolume"
	var shape := CapsuleShape3D.new()
	shape.radius = capsule_radius
	shape.height = capsule_height
	collider.shape = shape
	add_child(collider)
