extends Camera3D
class_name DragonLRBattleCamera
## Cámara lateral dinámica que mantiene a ambos combatientes encuadrados.

@export var height := 5.8
@export var base_distance := 12.5
@export var distance_scale := 0.72
@export var follow_smoothing := 5.0
var fighter_a: Node3D
var fighter_b: Node3D

func _process(delta: float) -> void:
	if fighter_a == null or fighter_b == null:
		return
	var midpoint := (fighter_a.global_position + fighter_b.global_position) * 0.5
	var separation := fighter_a.global_position.distance_to(fighter_b.global_position)
	var desired := midpoint + Vector3(0.0, height, base_distance + separation * distance_scale)
	global_position = global_position.lerp(desired, 1.0 - exp(-follow_smoothing * delta))
	look_at(midpoint + Vector3.UP * 0.9, Vector3.UP)
