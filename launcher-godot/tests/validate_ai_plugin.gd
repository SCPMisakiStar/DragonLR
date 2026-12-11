extends SceneTree

func _initialize() -> void:
	var plugin_script: Script = load("res://addons/dragonlr_ai_assistant/plugin.gd")
	var project_agent_script: Script = load("res://addons/dragonlr_ai_assistant/project_agent.gd")
	var web_research_script: Script = load("res://addons/dragonlr_ai_assistant/web_research.gd")
	if plugin_script == null:
		push_error("DragonLR AI Assistant: no se pudo cargar el script principal.")
		quit(1)
		return
	if project_agent_script == null:
		push_error("DragonLR AI Assistant: no se pudo cargar el agente de archivos del proyecto.")
		quit(1)
		return
	if web_research_script == null:
		push_error("DragonLR AI Assistant: no se pudo cargar el módulo de investigación web.")
		quit(1)
		return
	print("DragonLR AI Assistant: scripts principal, proyecto y web cargados correctamente.")
	quit(0)
