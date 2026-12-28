return {
    name = "Taunt L1 + Circle",
    version = "1.0",
    author = "DragonLR",
    description = "Ejecuta el Taunt nativo al pulsar L1 + Círculo.",

    on_frame = function(game)
        if not game.battle or game.online then
            return
        end

        local side = bt3.the_world_pressed()
        if side ~= nil then
            bt3.the_world_taunt(side)
        end
    end
}
