extends Control

@onready var content_title: Label = $MenuPanel/PanelMargin/PanelColumn/Body/ContentPanel/ContentMargin/ContentColumn/ContentTitle
@onready var content_description: Label = $MenuPanel/PanelMargin/PanelColumn/Body/ContentPanel/ContentMargin/ContentColumn/ContentDescription
@onready var navigation: VBoxContainer = $MenuPanel/PanelMargin/PanelColumn/Body/NavigationPanel/NavigationMargin/NavigationList

func _ready() -> void:
	$MenuPanel/PanelMargin/PanelColumn/Body/NavigationPanel/NavigationMargin/NavigationList/ContinueButton.pressed.connect(_show_resume)
	$MenuPanel/PanelMargin/PanelColumn/Body/NavigationPanel/NavigationMargin/NavigationList/OptionsButton.pressed.connect(_show_options)
	$MenuPanel/PanelMargin/PanelColumn/Body/NavigationPanel/NavigationMargin/NavigationList/ModsButton.pressed.connect(_show_mods)
	$MenuPanel/PanelMargin/PanelColumn/Body/NavigationPanel/NavigationMargin/NavigationList/ReturnButton.pressed.connect(_show_return)
	$MenuPanel/PanelMargin/PanelColumn/Body/NavigationPanel/NavigationMargin/NavigationList/ContinueButton.grab_focus()

func _unhandled_key_input(event: InputEvent) -> void:
	if event is InputEventKey and event.pressed and not event.echo and event.keycode == KEY_ESCAPE:
		visible = false

func _show_resume() -> void:
	_show_panel("CONTINUAR", "Esta opción representa el retorno a la partida. La acción real se conectará al motor del juego.")

func _show_options() -> void:
	_show_panel("OPCIONES", "Aquí se podrá diseñar el panel de pantalla, sonido, controles, rendimiento e interfaz.")

func _show_mods() -> void:
	_show_panel("MODS", "Aquí se podrán diseñar las categorías y controles de mods del menú dentro del juego.")

func _show_return() -> void:
	_show_panel("VOLVER AL MENÚ", "La confirmación y el retorno al menú principal se conectarán al sistema de pausa nativo.")

func _show_panel(title: String, description: String) -> void:
	content_title.text = title
	content_description.text = description
