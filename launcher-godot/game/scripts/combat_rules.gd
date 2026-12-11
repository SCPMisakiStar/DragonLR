extends Resource
class_name DragonLRCombatRules
## Parámetros centralizados para balance y futuras tablas de ataques por personaje.

@export_range(0.0, 100.0, 0.5) var light_attack_damage := 8.0
@export_range(0.5, 5.0, 0.05) var light_attack_range := 2.25
@export_range(0.05, 2.0, 0.05) var attack_recovery := 0.55
@export_range(0.0, 1.0, 0.05) var guard_damage_multiplier := 0.2
@export_range(0.0, 2.0, 0.05) var hit_stun_seconds := 0.35
@export_range(0.0, 12.0, 0.25) var knockback_strength := 3.5
@export_range(0.0, 0.25, 0.01) var hit_stop_seconds := 0.06
@export_range(0.0, 1.0, 0.05) var facing_tolerance := 0.25
