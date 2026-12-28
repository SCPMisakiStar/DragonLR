-- Control for the original Ruined Earth rain.
-- The native engine keeps ownership of the original particles; this mod only
-- publishes whether their intensity should be full or zero.
return {
    name = "Control de lluvia vanilla",
    version = "1.0",
    author = "DragonLR",
    description = "Activa o desactiva la lluvia original del mapa Tierra Destruida durante la partida.",
    settings = {
        {
            id = "rain_enabled",
            label = "Lluvia vanilla",
            type = "toggle",
            default = true,
            tip = "Activado: lluvia original. Desactivado: sin lluvia.",
        },
    },

    on_frame = function(game)
        local enabled = bt3.setting("rain_enabled")
        bt3.environment {
            native_rain_control = true,
            native_rain_enabled = enabled,
            native_rain_intensity = enabled and 1.0 or 0.0,
        }
    end,
}
