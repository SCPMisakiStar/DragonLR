-- Diagnostic variant: preserve portrait orientation but leave the native camera untouched.
-- Disable the regular Dragon Ball Legends Camera mod before enabling this one.
return {
    name = "Dragon Legends Portrait Isolation Test",
    version = "1.0",
    author = "Alxcs",
    description = "Diagnostic only: requests portrait during battles and deliberately does not modify camera position, rotation, zoom, or collision.",
    settings = {
        { id = "vertical", label = "Vertical battles", type = "toggle", default = true,
          tip = "Rotate the game to portrait only during battles." },
    },
    on_frame = function(game)
        bt3.orientation(bt3.setting("vertical") and game.battle == true and "portrait" or "landscape")
    end,
}
