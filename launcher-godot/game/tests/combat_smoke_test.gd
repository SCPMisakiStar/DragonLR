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
