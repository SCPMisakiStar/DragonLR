extends Resource
class_name DragonLRAttackData
## Datos editables de un movimiento. Los tiempos se expresan en segundos.

@export var display_name := "Golpe"
@export_range(0.0, 2.0, 0.01) var startup_seconds := 0.12
@export_range(0.01, 1.0, 0.01) var active_seconds := 0.10
@export_range(0.05, 3.0, 0.01) var recovery_seconds := 0.38
@export_range(0.0, 100.0, 0.5) var damage := 8.0
@export_range(0.0, 1.0, 0.01) var combo_window_seconds := 0.22
@export var hitbox_size := Vector3(1.25, 1.35, 1.45)
@export var hitbox_offset := Vector3(0.0, 0.95, -1.0)
