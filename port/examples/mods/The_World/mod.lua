local AUDIO_ID = "the_world"

local phase = nil
local attacker_side = nil

local function stop_audio()
    bt3.audio_stop(AUDIO_ID)
end

local function reset(stop_native)
    if stop_native then
        bt3.the_world_stop()
    end
    stop_audio()
    phase = nil
    attacker_side = nil
end

return {
    name = "The World",
    version = "1.1",
    author = "DragonLR",
    description = "DIO's time stop: one MP3 contains the activation and resume effects.",

    on_frame = function(game)
        -- The ability is currently restricted to local one-versus-one battles.
        if not game.battle or game.online then
            if phase ~= nil then reset(true) end
            return
        end

        if phase == nil then
            local side = bt3.the_world_pressed()
            if side == nil then return end

            attacker_side = side

            -- Start the complete source audio first. Its built-in silence separates
            -- the two effects; keep the opponent frozen until the whole MP3 ends.
            if not bt3.audio(AUDIO_ID, "za_warudo.mp3", false) then
                reset(false)
                return
            end

            if not bt3.the_world_start(attacker_side) then
                reset(false)
                return
            end

            bt3.the_world_taunt(attacker_side)
            phase = "playing"

        elseif phase == "playing" then
            -- audio_playing stays true through the silence between both effects.
            -- Only thaw after the second effect and its tail have fully finished.
            if not bt3.audio_playing(AUDIO_ID) then
                reset(true)
            end
        end
    end
}
