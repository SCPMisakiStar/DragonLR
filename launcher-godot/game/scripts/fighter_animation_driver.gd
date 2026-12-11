extends AnimationPlayer
class_name DragonLRFighterAnimationDriver
## Animaciones procedurales temporales para el proxy 3D del luchador.

var _current_clip := ""

func _ready() -> void:
	root_node = NodePath("..")
	_build_animation_library()

func play_for(fighter_state: int, attack_phase: int, combo_index: int, is_dashing: bool, is_knocked_back: bool) -> void:
	var clip := "idle"
	match fighter_state:
		0:
			clip = "idle"
		1:
			clip = "dash" if is_dashing else "walk"
		2:
			match attack_phase:
				1:
					clip = ["jab_startup", "cross_startup", "finisher_startup"][clampi(combo_index, 0, 2)]
				2:
					clip = "attack_active"
				3:
					clip = "attack_recovery"
				_:
					clip = "idle"
		3:
			clip = "guard"
		4:
			clip = "knockback" if is_knocked_back else "hit"
		5:
			clip = "ko"
	if clip != _current_clip:
		_current_clip = clip
		play(clip)

func _build_animation_library() -> void:
	var library := AnimationLibrary.new()
	_add_scale_clip(library, "idle", 1.2, true, [Vector3.ONE, Vector3(1.015, 1.025, 1.015), Vector3.ONE])
	_add_scale_clip(library, "walk", 0.42, true, [Vector3(1.0, 0.97, 1.0), Vector3(0.96, 1.04, 1.0), Vector3(1.0, 0.97, 1.0)])
	_add_scale_clip(library, "dash", 0.28, true, [Vector3(1.12, 0.88, 1.08), Vector3(0.94, 1.06, 0.94), Vector3(1.12, 0.88, 1.08)])
	_add_scale_clip(library, "guard", 0.5, true, [Vector3(0.94, 1.04, 0.94), Vector3(0.92, 1.06, 0.92)])
	_add_scale_clip(library, "jab_startup", 0.16, false, [Vector3(0.96, 1.0, 1.08), Vector3(0.9, 1.02, 1.16)])
	_add_scale_clip(library, "cross_startup", 0.2, false, [Vector3(0.94, 1.02, 1.1), Vector3(0.86, 1.04, 1.2)])
	_add_scale_clip(library, "finisher_startup", 0.25, false, [Vector3(0.9, 1.04, 1.12), Vector3(0.82, 1.08, 1.24)])
	_add_scale_clip(library, "attack_active", 0.12, false, [Vector3(1.18, 0.92, 0.88), Vector3(0.94, 1.04, 1.12)])
	_add_scale_clip(library, "attack_recovery", 0.28, false, [Vector3(0.94, 1.02, 1.08), Vector3.ONE])
	_add_scale_clip(library, "hit", 0.2, false, [Vector3(1.12, 0.88, 0.9), Vector3(0.96, 1.03, 1.04)])
	_add_scale_clip(library, "knockback", 0.34, true, [Vector3(0.9, 1.06, 0.92), Vector3(1.04, 0.94, 1.08)])
	_add_scale_clip(library, "ko", 0.45, false, [Vector3(1.08, 0.9, 1.08), Vector3(1.12, 0.28, 1.12)])
	add_animation_library(&"", library)

func _add_scale_clip(library: AnimationLibrary, clip_name: String, duration: float, looping: bool, values: Array) -> void:
	var animation := Animation.new()
	animation.length = duration
	animation.loop_mode = Animation.LOOP_LINEAR if looping else Animation.LOOP_NONE
	var track := animation.add_track(Animation.TYPE_VALUE)
	animation.track_set_path(track, NodePath("TemporaryFighterProxy:scale"))
	for index in range(values.size()):
		var time := duration * float(index) / float(maxi(1, values.size() - 1))
		animation.track_insert_key(track, time, values[index])
	library.add_animation(StringName(clip_name), animation)
