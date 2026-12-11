@tool
extends Node
signal research_completed(result_text: String)

const SEARCH_URL := "https://html.duckduckgo.com/html/?q=%s"
const MAX_PAGES := 3
var _search_request: HTTPRequest
var _page_request: HTTPRequest
var _page_urls: Array[String] = []
var _page_index := 0
var _query := ""
var _result_text := ""


func _ready() -> void:
	_search_request = HTTPRequest.new()
	_search_request.timeout = 25.0
	add_child(_search_request)
	_search_request.request_completed.connect(_on_search_completed)
	_page_request = HTTPRequest.new()
	_page_request.timeout = 25.0
	_page_request.max_redirects = 0
	add_child(_page_request)
	_page_request.request_completed.connect(_on_page_completed)


func search(query: String) -> void:
	_query = query.strip_edges()
	_page_urls.clear()
	_page_index = 0
	_result_text = ""
	if _query.is_empty():
		research_completed.emit("")
		return
	if _query.begins_with("https://"):
		if not _is_public_https_url(_query):
			research_completed.emit("Solo se pueden consultar páginas públicas con HTTPS.")
			return
		_page_urls.append(_query)
		_fetch_next_page()
		return
	var encoded := _query.uri_encode().replace("%20", "+")
	var error := _search_request.request(SEARCH_URL % encoded, PackedStringArray(["User-Agent: DragonLR-AI/1.0"]))
	if error != OK:
		research_completed.emit("No se pudo iniciar la búsqueda web (código " + str(error) + ").")


func _on_search_completed(result: int, response_code: int, _headers: PackedStringArray, body: PackedByteArray) -> void:
	if result != HTTPRequest.RESULT_SUCCESS or response_code < 200 or response_code >= 300:
		research_completed.emit("La búsqueda web no respondió correctamente (HTTP " + str(response_code) + ").")
		return
	var html := body.get_string_from_utf8()
	var regex := RegEx.new()
	regex.compile("class=[\"']result__a[\"'][^>]*href=[\"']([^\"']+)[\"'][^>]*>(.*?)</a>")
	var matches := regex.search_all(html)
	if matches.is_empty():
		regex.compile("href=[\"']([^\"']+)[\"'][^>]*class=[\"']result__a[\"'][^>]*>(.*?)</a>")
		matches = regex.search_all(html)
	var snippets := RegEx.new()
	snippets.compile("class=[\"']result__snippet[\"'][^>]*>(.*?)</")
	_result_text = "Investigación web para: " + _query + "\nResultados encontrados:\n"
	for i in range(min(matches.size(), MAX_PAGES)):
		var match_result: RegExMatch = matches[i]
		var url := _decode_result_url(match_result.get_string(1))
		if _is_public_https_url(url) and not _page_urls.has(url):
			_page_urls.append(url)
			var title := _strip_html(match_result.get_string(2))
			_result_text += "\n" + str(i + 1) + ". " + title + "\nURL: " + url
			var snippet_matches := snippets.search_all(html)
			if i < snippet_matches.size():
				_result_text += "\nResumen: " + _strip_html(snippet_matches[i].get_string(1))
	if _page_urls.is_empty():
		research_completed.emit(_result_text + "\nNo se pudieron extraer enlaces públicos HTTPS.")
		return
	_page_index = 0
	_fetch_next_page()


func _fetch_next_page() -> void:
	if _page_index >= _page_urls.size():
		research_completed.emit(_result_text)
		return
	var url := _page_urls[_page_index]
	if not _is_public_https_url(url):
		_page_index += 1
		_fetch_next_page()
		return
	var error := _page_request.request(url, PackedStringArray(["User-Agent: DragonLR-AI/1.0"]))
	if error != OK:
		_result_text += "\nNo se pudo abrir " + url + " (código " + str(error) + ")."
		_page_index += 1
		_fetch_next_page()


func _on_page_completed(result: int, response_code: int, _headers: PackedStringArray, body: PackedByteArray) -> void:
	var url := _page_urls[_page_index]
	if result == HTTPRequest.RESULT_SUCCESS and response_code >= 200 and response_code < 300:
		var html := body.get_string_from_utf8()
		var text := _strip_html(html)
		if text.length() > 6500:
			text = text.substr(0, 6500) + " [contenido recortado]"
		_result_text += "\n\nCONTENIDO DE " + url + ":\n" + text
	else:
		_result_text += "\n\nNo se pudo leer la página " + url + " (HTTP " + str(response_code) + ")."
	_page_index += 1
	_fetch_next_page()


func _decode_result_url(raw_url: String) -> String:
	var url := raw_url.replace("&amp;", "&")
	if url.contains("uddg="):
		var query_part := url.get_slice("uddg=", 1).get_slice("&", 0)
		url = query_part.uri_decode()
	return url


func _is_public_https_url(url: String) -> bool:
	if not url.begins_with("https://"):
		return false
	var authority := url.trim_prefix("https://").get_slice("/", 0).get_slice("?", 0)
	if authority.contains("@") or authority.contains("[") or authority.contains("]"):
		return false
	var host := authority.get_slice(":", 0).to_lower()
	if host.is_empty() or host == "localhost" or host.ends_with(".localhost") or host.ends_with(".local"):
		return false
	if host.begins_with("127.") or host.begins_with("10.") or host.begins_with("192.168."):
		return false
	if host.begins_with("169.254.") or host == "0.0.0.0":
		return false
	if host.begins_with("172."):
		var second := host.get_slice(".", 1).to_int()
		if second >= 16 and second <= 31:
			return false
	return true


func _strip_html(source: String) -> String:
	var text := source
	text = text.replace("<script", "<SCRIPT").replace("</script>", "</SCRIPT>")
	var script_regex := RegEx.new()
	script_regex.compile("(?s)<SCRIPT.*?</SCRIPT>")
	text = script_regex.sub(text, "", true)
	var style_regex := RegEx.new()
	style_regex.compile("(?s)<style.*?</style>")
	text = style_regex.sub(text, "", true)
	var tag_regex := RegEx.new()
	tag_regex.compile("<[^>]*>")
	text = tag_regex.sub(text, " ", true)
	text = text.replace("&nbsp;", " ").replace("&amp;", "&").replace("&quot;", "\"").replace("&#39;", "'").replace("&lt;", "<").replace("&gt;", ">")
	var space_regex := RegEx.new()
	space_regex.compile("\\s+")
	return space_regex.sub(text, " ", true).strip_edges()
