local ACTIVATE_ID = "the_world_activate"
local RESUME_ID = "the_world_resume"

local phase = nil
local attacker_side = nil
local freeze_until = 0

local function stop_audio()
    bt3.audio_stop(ACTIVATE_ID)
    bt3.audio_stop(RESUME_ID)
end

local function reset()
    if phase == "activation" or phase == "freeze" or phase == "resume" then
        bt3.the_world_stop()
    end
    stop_audio()
    phase = nil
    attacker_side = nil
    freeze_until = 0
end

return {
    name = "The World",
    version = "1.0",
    author = "DragonLR",
    description = "DIO's time stop: activation sound, 10 seconds of frozen time, then the resume sound.",

    on_frame = function(game)
        -- The first implementation is limited to local two-fighter battles.
        if not game.battle or game.online then
            if phase ~= nil then reset() end
            return
        end

        if phase == nil then
            local side = bt3.the_world_pressed()
            if side ~= nil then
                attacker_side = side
                -- Queue the native taunt on the activation frame.
                bt3.the_world_taunt(side)
                -- Freeze immediately: the first activation sound is the start of Za Warudo.
                if not bt3.the_world_start(attacker_side) then
                    reset()
                elseif bt3.audio(ACTIVATE_ID, "activation.wav", false) then
                    freeze_until = game.time + 10.0
                    phase = "activation"
                else
                    -- If the optional activation sound cannot be played, keep the ability usable silently.
                    freeze_until = game.time + 10.0
                    phase = "freeze"
                end
            end

        elseif phase == "activation" then
            -- Keep time stopped while the activation sound plays.
            -- Start the ending sound only after the minimum freeze duration has elapsed.
            if not bt3.audio_playing(ACTIVATE_ID) then
                if game.time >= freeze_until then
                    if bt3.audio(RESUME_ID, "resume.wav", false) then
                        phase = "resume"
                    else
                        bt3.the_world_stop()
                        phase = nil
                        attacker_side = nil
                        freeze_until = 0
                    end
                else
                    phase = "freeze"
                end
            end

        elseif phase == "freeze" then
            if game.time >= freeze_until then
                -- Keep the opponent frozen throughout the complete ending sound.
                if bt3.audio(RESUME_ID, "resume.wav", false) then
                    phase = "resume"
                else
                    bt3.the_world_stop()
                    phase = nil
                    attacker_side = nil
                end
            end

        elseif phase == "resume" then
            -- The world resumes only after the complete resume sound has finished.
            if not bt3.audio_playing(RESUME_ID) then
                bt3.the_world_stop()
                phase = nil
                attacker_side = nil
                freeze_until = 0
            end
        end
    end
}
