extends SceneTree
## Prueba de humo: carga del runtime, configuración de hurtboxes y cadena de combos.

func _initialize() -> void:
	call_deferred("_run")

func _run() -> void:
	var packed := load("res://game/scenes/GameRoot.tscn") as PackedScene
	assert(packed != null, "No se pudo cargar GameRoot.tscn")
	var game := packed.instantiate()
	root.add_child(game)
	await process_frame
	await physics_frame
	var p1 := game.get("fighter_one") as DragonLRFighterController
	var p2 := game.get("fighter_two") as DragonLRFighterController
	assert(p1 != null and p2 != null, "No se crearon ambos luchadores")
	assert(p1.get_node_or_null("Hurtbox") is DragonLRHurtbox, "Falta la hurtbox de P1")
	assert(p2.get_node_or_null("Hurtbox") is DragonLRHurtbox, "Falta la hurtbox de P2")
	var animation_player := p1.get_node_or_null("FighterAnimationPlayer") as DragonLRFighterAnimationDriver
	assert(animation_player != null, "Falta el reproductor de animaciones de P1")
	assert(animation_player.has_animation("idle"), "Falta la animación idle")
	assert(animation_player.has_animation("walk"), "Falta la animación walk")
	assert(animation_player.has_animation("dash"), "Falta la animación dash")
	assert(animation_player.has_animation("guard"), "Falta la animación guard")
	assert(animation_player.has_animation("jab_startup"), "Falta la preparación del Jab")
	assert(animation_player.has_animation("cross_startup"), "Falta la preparación del Cross")
	assert(animation_player.has_animation("finisher_startup"), "Falta la preparación del Finisher")
	assert(animation_player.has_animation("attack_active"), "Falta la fase activa del ataque")
	assert(animation_player.has_animation("attack_recovery"), "Falta la recuperación del ataque")
	assert(animation_player.has_animation("hit"), "Falta la reacción de impacto")
	assert(animation_player.has_animation("knockback"), "Falta la animación de retroceso")
	assert(animation_player.has_animation("ko"), "Falta la animación KO")
	animation_player.play_for(DragonLRFighterController.FighterState.MOVING, DragonLRFighterController.AttackPhase.NONE, 0, true, false)
	assert(animation_player.current_animation == "dash", "El impulso no selecciona su animación")
	animation_player.play_for(DragonLRFighterController.FighterState.ATTACKING, DragonLRFighterController.AttackPhase.STARTUP, 1, false, false)
	assert(animation_player.current_animation == "cross_startup", "El Cross no selecciona su animación")
	assert(p1.combo_attacks.size() >= 3, "La cadena de P1 no tiene tres ataques")
	assert(p2.combo_attacks.size() >= 3, "La cadena de P2 no tiene tres ataques")
	assert(p1.combo_attacks[0].display_name == "Jab", "No se configuró el primer ataque")
	assert(p1.combo_attacks[2].display_name == "Finisher", "No se configuró el remate")
	p1._start_attack(0)
	p1._combo_buffered = true
	p1._finish_attack()
	assert(p1._current_attack.display_name == "Cross", "La cadena no avanza al segundo golpe")
	p1._combo_buffered = true
	p1._finish_attack()
	assert(p1._current_attack.display_name == "Finisher", "La cadena no avanza al remate")
	p1.global_position = Vector3(0.0, 0.98, 0.0)
	p2.global_position = Vector3(0.0, 0.98, -1.2)
	p1.look_at(p2.global_position, Vector3.UP)
	p1._hitbox.configure(p1, p1.combo_attacks[0].hitbox_size, p1.combo_attacks[0].hitbox_offset)
	p1._hitbox.activate(p1.combo_attacks[0].damage)
	await physics_frame
	await physics_frame
	assert(p2.health < 100.0, "El hitbox activo no detectó la hurtbox rival")
	quit(0)
