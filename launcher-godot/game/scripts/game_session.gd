extends Node
class_name DragonLRGameSession
## Controla fases de ronda, reloj, vida, impactos y hit-stop compartido.

signal round_started
signal round_finished(winner_id: int)
signal fighter_health_changed(player_id: int, health: float)
signal timer_changed(seconds_left: int)
signal status_changed(message: String)

enum Phase { READY, FIGHT, FINISHED }

@export_range(10, 600, 1) var round_duration := 99
var phase: Phase = Phase.READY
var seconds_left := 99
var health := {1: 100.0, 2: 100.0}
var fighters: Dictionary = {}
var _seconds_accumulator := 0.0
var _hit_stop_remaining := 0.0

func _ready() -> void:
	seconds_left = round_duration

func register_fighter(player_id: int, fighter: DragonLRFighterController) -> void:
	fighters[player_id] = fighter
	health[player_id] = fighter.health

func start_round() -> void:
	if phase != Phase.READY:
		return
	phase = Phase.FIGHT
	seconds_left = round_duration
	_seconds_accumulator = 0.0
	_hit_stop_remaining = 0.0
	status_changed.emit("¡COMBATE!")
	round_started.emit()
	timer_changed.emit(seconds_left)

func _process(delta: float) -> void:
	if phase != Phase.FIGHT:
		return
	if _hit_stop_remaining > 0.0:
		_hit_stop_remaining = maxf(0.0, _hit_stop_remaining - delta)
		return
	_seconds_accumulator += delta
	if _seconds_accumulator >= 1.0:
		var elapsed := int(_seconds_accumulator)
		_seconds_accumulator -= float(elapsed)
		seconds_left = maxi(0, seconds_left - elapsed)
		timer_changed.emit(seconds_left)
		if seconds_left == 0:
			_finish_round(1 if health[1] >= health[2] else 2)

func is_hit_stopped() -> bool:
	return _hit_stop_remaining > 0.0

func apply_hit(attacker_id: int, damage: float) -> void:
	if phase != Phase.FIGHT or not fighters.has(attacker_id):
		return
	var target_id := 2 if attacker_id == 1 else 1
	if not fighters.has(target_id):
		return
	var attacker := fighters[attacker_id] as DragonLRFighterController
	var defender := fighters[target_id] as DragonLRFighterController
	defender.receive_hit(attacker, damage)
	health[target_id] = defender.health
	fighter_health_changed.emit(target_id, defender.health)
	status_changed.emit("P%d conecta · P%d: %.0f%%" % [attacker_id, target_id, defender.health])
	_hit_stop_remaining = maxf(_hit_stop_remaining, attacker.rules.hit_stop_seconds)
	if defender.health <= 0.0:
		_finish_round(attacker_id)

func _finish_round(winner_id: int) -> void:
	if phase == Phase.FINISHED:
		return
	phase = Phase.FINISHED
	status_changed.emit("GANA JUGADOR %d" % winner_id)
	round_finished.emit(winner_id)
