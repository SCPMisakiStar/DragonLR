-- Blue Ki charge zoom: a time-based push-in while the second (blue) Ki gauge is charging.
-- It uses the gauge actually accumulating (max_power > 0), not just a full yellow Ki gauge.
-- Each split-screen side has its own transition. The game's technique and transformation cuts are left alone.

local IN_TIME = 0.6
local OUT_TIME = 0.6
local BASE_ZOOM = 1.0
local MAX_ZOOM = 1.50

local sides = {
    { zoom = BASE_ZOOM, target = BASE_ZOOM, from = BASE_ZOOM, started = 0 },
    { zoom = BASE_ZOOM, target = BASE_ZOOM, from = BASE_ZOOM, started = 0 },
}

local function clamp(v, lo, hi)
    return v < lo and lo or v > hi and hi or v
end

local function blue_charge(f)
    return f ~= nil
        and f.charging
        and f.charge_held
        and not f.powered_up
        and f.ki_max > 0
        and f.ki >= f.ki_max
        and f.max_power > 0
        and f.max_power < 30000
end

local function update(c, active, now)
    local wanted = active and MAX_ZOOM or BASE_ZOOM
    if wanted ~= c.target then
        c.from = c.zoom
        c.target = wanted
        c.started = now
    end

    local duration = active and IN_TIME or OUT_TIME
    local t = clamp((now - c.started) / duration, 0, 1)
    -- Smoothstep: no abrupt start or stop; an interruption reverses from the current zoom.
    local eased = t * t * (3 - 2 * t)
    c.zoom = c.from + (c.target - c.from) * eased
    if t >= 1 then
        c.zoom = c.target
    end
end

return {
    name = "Blue Ki charge zoom",
    version = "1.0",
    author = "DragonLR",
    description = "A smooth zoom from 1.0 to 1.50 during blue Ki charging, then back to 1.0 in 0.6 seconds.",
    on_camera = function(cam, game)
        local side = cam.side
        local c = sides[side]
        if c == nil then
            return
        end

        local fighter = game.fighters and game.fighters[side]
        local active = blue_charge(fighter)
        local now = game.time or ((game.frame or 0) / 60)
        update(c, active, now)

        -- Never interfere with the game's own technique/transformation/fixed camera cuts.
        if not cam.cut then
            cam.zoom = c.zoom
        end
    end,
}
