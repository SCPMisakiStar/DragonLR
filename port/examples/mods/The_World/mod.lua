local AUDIO_ID = "the_world"

local ACTIVATION_AUDIO = "Activacion.mp3"
local DEACTIVATION_AUDIO = "Desactivacion.mp3"

-- Measured from the supplied MP3 files.
local HOLD_AFTER_ACTIVATION = 10.0
local DEACTIVATION_DURATION = 1.837
local WAIT_BEFORE_DEACTIVATION = HOLD_AFTER_ACTIVATION - DEACTIVATION_DURATION

local phase = nil
local attacker_side = nil
local activation_finished_at = nil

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
    activation_finished_at = nil
end

local function begin_deactivation()
    stop_audio()
    if bt3.audio(AUDIO_ID, DEACTIVATION_AUDIO, false) then
        phase = "deactivation"
    else
        reset(true)
    end
end

return {
    name = "The World",
    version = "1.3",
    author = "DragonLR",
    description = "Freezes time with optional early manual resume and timed automatic resume.",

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
            if not bt3.the_world_start(attacker_side) then
                reset(false)
                return
            end

            -- Freeze first, then play the activation effect.
            if not bt3.audio(AUDIO_ID, ACTIVATION_AUDIO, false) then
                reset(true)
                return
            end

            bt3.the_world_taunt(attacker_side)
            phase = "activation"

        elseif phase == "activation" then
            -- The same chord used to activate The World requests an early resume.
            if bt3.the_world_pressed() == attacker_side then
                begin_deactivation()
            elseif not bt3.audio_playing(AUDIO_ID) then
                activation_finished_at = game.time
                phase = "waiting"
            end

        elseif phase == "waiting" then
            if bt3.the_world_pressed() == attacker_side then
                begin_deactivation()
            -- Automatic resume keeps the original 10-second timing.
            elseif game.time - activation_finished_at >= WAIT_BEFORE_DEACTIVATION then
                begin_deactivation()
            end

        elseif phase == "deactivation" then
            if not bt3.audio_playing(AUDIO_ID) then
                reset(true)
            end
        end
    end
}
