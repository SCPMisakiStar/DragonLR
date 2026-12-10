@tool
extends EditorPlugin

const DOCK_TITLE := "DragonLR AI"
const DEFAULT_MODEL := "gemini-2.5-flash"
const API_ENDPOINT := "https://generativelanguage.googleapis.com/v1beta/models/%s:generateContent?key=%s"
const MAX_CONTEXT_NODES := 70

var dock: VBoxContainer
var api_request: HTTPRequest
var api_key_input: LineEdit
var model_input: LineEdit
var prompt_input: TextEdit
var response_output: RichTextLabel
var status_label: Label
var include_scene_check: CheckBox
var send_button: Button


func _enter_tree() -> void:
	_build_dock()
	add_control_to_dock(DOCK_SLOT_RIGHT_UL, dock)


func _exit_tree() -> void:
	if dock != null:
		remove_control_from_docks(dock)
		dock.queue_free()


func _build_dock() -> void:
	dock = VBoxContainer.new()
	dock.name = "DragonLRAIAssistant"
	dock.custom_minimum_size = Vector2(310, 360)

	var title := Label.new()
	title.text = "DragonLR · Asistente IA"
	title.add_theme_font_size_override("font_size", 18)
	dock.add_child(title)

	var intro := Label.new()
	intro.text = "Pregunta sobre tu proyecto y la escena abierta."
	intro.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	dock.add_child(intro)

	var key_label := Label.new()
	key_label.text = "Clave API de Gemini (solo esta sesión)"
	dock.add_child(key_label)

	api_key_input = LineEdit.new()
	api_key_input.placeholder_text = "Pega aquí tu clave API"
	api_key_input.secret = true
	api_key_input.secret_character = "•"
	api_key_input.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	dock.add_child(api_key_input)

	var model_label := Label.new()
	model_label.text = "Modelo"
	dock.add_child(model_label)

	model_input = LineEdit.new()
	model_input.text = DEFAULT_MODEL
	model_input.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	dock.add_child(model_input)

	include_scene_check = CheckBox.new()
	include_scene_check.text = "Incluir estructura de la escena abierta"
	include_scene_check.button_pressed = true
	dock.add_child(include_scene_check)

	var prompt_label := Label.new()
	prompt_label.text = "¿Qué necesitas hacer?"
	dock.add_child(prompt_label)

	prompt_input = TextEdit.new()
	prompt_input.placeholder_text = "Ej.: Analiza esta pantalla y dime cómo mejorar su estructura..."
	prompt_input.custom_minimum_size = Vector2(0, 105)
	prompt_input.size_flags_vertical = Control.SIZE_EXPAND_FILL
	dock.add_child(prompt_input)

	send_button = Button.new()
	send_button.text = "Consultar al asistente"
	send_button.custom_minimum_size = Vector2(0, 44)
	send_button.pressed.connect(_send_prompt)
	dock.add_child(send_button)

	status_label = Label.new()
	status_label.text = "Listo. Todavía no se aplican cambios automáticamente."
	status_label.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	dock.add_child(status_label)

	var result_label := Label.new()
	result_label.text = "Respuesta"
	dock.add_child(result_label)

	response_output = RichTextLabel.new()
	response_output.bbcode_enabled = false
	response_output.fit_content = true
	response_output.scroll_active = true
	response_output.size_flags_vertical = Control.SIZE_EXPAND_FILL
	response_output.custom_minimum_size = Vector2(0, 150)
	dock.add_child(response_output)

	api_request = HTTPRequest.new()
	api_request.timeout = 60.0
	api_request.request_completed.connect(_on_request_completed)
	dock.add_child(api_request)


func _send_prompt() -> void:
	var api_key := api_key_input.text.strip_edges()
	var model := model_input.text.strip_edges()
	var user_prompt := prompt_input.text.strip_edges()

	if api_key.is_empty():
		_set_status("Introduce una clave API para conectar Gemini.")
		return
	if model.is_empty():
		_set_status("Escribe el nombre del modelo.")
		return
	if user_prompt.is_empty():
		_set_status("Escribe primero qué necesitas.")
		return
	if api_request.get_http_client_status() != HTTPClient.STATUS_DISCONNECTED:
		_set_status("Espera a que termine la consulta actual.")
		return

	var context_text := ""
	if include_scene_check.button_pressed:
		context_text = _get_active_scene_context()

	var full_prompt := "Solicitud del usuario:\n" + user_prompt
	if not context_text.is_empty():
		full_prompt += "\n\nContexto de la escena activa:\n" + context_text

	var request_data := {
		"system_instruction": {
			"parts": [{
				"text": "Eres DragonLR AI, un asistente experto en Godot 4.3, GDScript, escenas, nodos, recursos e interfaces. Responde en español, con pasos claros. Usa el contexto del proyecto solo como información. No afirmes que has editado archivos o escenas: en esta versión solo puedes analizar y proponer cambios. Si una petición requiere modificar archivos, entrega un plan preciso y señala qué archivo o nodo se debería modificar."
			}]
		},
		"contents": [{
			"role": "user",
			"parts": [{"text": full_prompt}]
		}],
		"generationConfig": {
			"temperature": 0.2,
			"maxOutputTokens": 2048
		}
	}

	var url := API_ENDPOINT % [model.uri_encode(), api_key.uri_encode()]
	var headers := PackedStringArray(["Content-Type: application/json"])
	var error := api_request.request(url, headers, HTTPClient.METHOD_POST, JSON.stringify(request_data))
	if error != OK:
		_set_status("No se pudo iniciar la conexión. Código: " + str(error))
		return

	send_button.disabled = true
	response_output.text = ""
	_set_status("Consultando Gemini...")


func _on_request_completed(result: int, response_code: int, _headers: PackedStringArray, body: PackedByteArray) -> void:
	send_button.disabled = false
	var body_text := body.get_string_from_utf8()

	if result != HTTPRequest.RESULT_SUCCESS:
		_set_status("Error de conexión. Código: " + str(result))
		response_output.text = body_text
		return

	var parsed: Variant = JSON.parse_string(body_text)
	if response_code < 200 or response_code >= 300:
		_set_status("Gemini devolvió HTTP " + str(response_code) + ".")
		response_output.text = _extract_api_error(parsed, body_text)
		return

	if not parsed is Dictionary:
		_set_status("La respuesta no tiene un formato válido.")
		return

	var candidates: Array = parsed.get("candidates", [])
	if candidates.is_empty():
		_set_status("Gemini no devolvió una respuesta.")
		response_output.text = body_text
		return

	var candidate: Dictionary = candidates[0]
	var content: Dictionary = candidate.get("content", {})
	var parts: Array = content.get("parts", [])
	var answer := ""
	for part in parts:
		if part is Dictionary and part.has("text"):
			answer += str(part["text"])

	response_output.text = answer if not answer.is_empty() else "La respuesta no contenía texto."
	_set_status("Respuesta recibida. No se modificó ningún archivo.")


func _extract_api_error(parsed: Variant, fallback: String) -> String:
	if parsed is Dictionary:
		var error_data: Variant = parsed.get("error", {})
		if error_data is Dictionary:
			return str(error_data.get("message", fallback))
	return fallback


func _get_active_scene_context() -> String:
	var root := get_editor_interface().get_edited_scene_root()
	if root == null:
		return "No hay una escena abierta en el editor."

	var lines := PackedStringArray()
	lines.append("Escena: " + root.scene_file_path)
	lines.append("Árbol de nodos:")
	var count := [0]
	_append_node_context(root, "", lines, count)

	var selected := get_editor_interface().get_selection().get_selected_nodes()
	if not selected.is_empty():
		lines.append("Nodos seleccionados:")
		for node in selected:
			if is_instance_valid(node):
				lines.append("- " + str(root.get_path_to(node)) + " (" + node.get_class() + ")")

	return "\n".join(lines)


func _append_node_context(node: Node, indent: String, lines: PackedStringArray, count: Array) -> void:
	if count[0] >= MAX_CONTEXT_NODES:
		return
	lines.append(indent + "- " + node.name + " [" + node.get_class() + "]")
	count[0] += 1
	for child in node.get_children():
		if count[0] >= MAX_CONTEXT_NODES:
			lines.append(indent + "  ... (árbol limitado para mantener breve el contexto)")
			return
		_append_node_context(child, indent + "  ", lines, count)


func _set_status(message: String) -> void:
	status_label.text = message
