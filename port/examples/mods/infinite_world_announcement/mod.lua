-- Infinite World-style technique announcement.
-- Player 1 uses the configured anchor; Player 2 is mirrored to the opposite side.
-- The native technique label is hidden while this mod is active.

local capsule_atlas = bt3.image("capsules.png")

local state = {
    sides = { { seq = nil }, { seq = nil } },
    banners = { nil, nil },
}

local function clamp(v, lo, hi)
    return math.max(lo, math.min(hi, v))
end

local function setting(id)
    return bt3.setting(id)
end

local function move_cost(fighter, kind, slot)
    if kind == 0 then
        -- Skill slots are zero-based; their Lua move entries are 1 and 2.
        local move = (fighter.moves or {})[slot + 1]
        return move and (move.cost or 0) or 0, 100000
    elseif kind == 1 or kind == 2 then
        -- Special / Ultimate slots are 2..4; Lua move entries are 3..5.
        local move = (fighter.moves or {})[slot + 1]
        return move and (move.cost or 0) or 0, 20000
    end
    return 0, 1
end

local function start_banner(side, fighter, now)
    local id = fighter.move_id or -1
    local kind = fighter.move_kind or -1
    if id < 0 then return end

    local name
    for _, move in ipairs(fighter.moves or {}) do
        if move.id == id and move.name and move.name ~= "" then
            name = move.name
            break
        end
    end

    if kind == 3 then
        name = (fighter.form_name and fighter.form_name ~= "") and fighter.form_name
               or ("FORMA #" .. tostring(id))
    elseif not name then
        name = (kind == 0 and "HABILIDAD #" or "TÉCNICA #") .. tostring(id)
    end

    local cost, unit = move_cost(fighter, kind, fighter.move_slot or -1)
    local amount = kind == 3 and 0 or (cost > 0 and math.ceil(cost / unit) or 0)

    state.banners[side] = {
        side = side,
        name = name,
        amount = amount,
        kind = kind,
        at = now,
        duration = setting("duration") / 10,
    }
end

local function inspect_side(fighter, side, now)
    if not fighter then return end
    local side_state = state.sides[side]
    local seq = fighter.move_seq or 0

    if side_state.seq == nil then
        side_state.seq = seq
        return
    end

    if seq ~= side_state.seq then
        side_state.seq = seq
        start_banner(side, fighter, now)
    end
end

local function draw_banner(hud, banner, now)
    local elapsed = now - banner.at
    local duration = banner.duration
    if elapsed >= duration then return false end

    local fade_in = setting("fade_in") / 100
    local fade_out = setting("fade_out") / 100
    local alpha = 1
    if fade_in > 0 and elapsed < fade_in then
        alpha = clamp(elapsed / fade_in, 0, 1)
    end
    local fade_start = math.max(fade_in, duration - fade_out)
    if fade_out > 0 and elapsed > fade_start then
        alpha = alpha * (1 - clamp((elapsed - fade_start) / fade_out, 0, 1))
    end

    -- Compact Infinite World layout: capsule outside the panel, then cost, then name.
    -- The Player 2 layout is a true horizontal mirror of the complete composition.
    local panel_w, h = 236, 38
    local total_w = panel_w + 38
    local anchor = (hud.w - total_w) * setting("x") / 100
    local x = banner.side == 1 and anchor or (hud.w - anchor - total_w)
    local y = (hud.h - h) * setting("y") / 100
    local mirrored = banner.side == 2

    local function with_alpha(colour)
        local r = (colour >> 24) & 255
        local g = (colour >> 16) & 255
        local b = (colour >> 8) & 255
        local a = colour & 255
        return (r << 24) | (g << 16) | (b << 8) | math.floor(a * alpha)
    end

    local black = with_alpha(0x080A0E9A)
    local gold = with_alpha(0xD6B94FFF)
    local white = with_alpha(0xF7F5EEFF)
    local shadow = with_alpha(0x000000E8)

    local panel_x = mirrored and x or (x + 38)
    local capsule_x = mirrored and (x + total_w - 54) or (x - 1)
    local capsule_y = y - 4

    -- Capsule sits before the panel and slightly overlaps its edge, as in Infinite World.
    local u0, v0, u1, v1 = 0, 0, 0.5, 0.5
    if banner.kind == 0 then
        u0, v0, u1, v1 = 0, 0.5, 0.5, 1
    elseif banner.kind == 1 then
        u0, v0, u1, v1 = 0.5, 0, 1, 0.5
    elseif banner.kind == 2 then
        u0, v0, u1, v1 = 0, 0, 0.5, 0.5
    elseif banner.kind == 3 then
        u0, v0, u1, v1 = 0.5, 0.5, 1, 1
    end
    if capsule_atlas then
        hud.image(capsule_atlas, capsule_x, capsule_y, 56, 48,
                  { u0 = u0, v0 = v0, u1 = u1, v1 = v1,
                    tint = with_alpha(0xFFFFFFFF), flip = mirrored })
    end

    -- A slim translucent plate with a tapered/ramped far end.
    local ramp = 15
    local points
    if mirrored then
        -- Mirror the far-end ramp to the left; the capsule-side edge stays square and tucked underneath.
        points = {
            panel_x + ramp, y + 2,
            panel_x + panel_w, y + 2,
            panel_x + panel_w, y + h - 2,
            panel_x, y + h - 2
        }
    else
        -- Square capsule-side edge; diagonal ramp only at the far right.
        points = {
            panel_x, y + 2,
            panel_x + panel_w, y + 2,
            panel_x + panel_w - ramp, y + h - 2,
            panel_x, y + h - 2
        }
    end
    hud.poly(points, black)

    -- Gold frame drawn like the supplied mockup: a raised rounded hook beside
    -- the capsule, a thick horizontal stroke, and a tapered far tip.
    local line_y = y + h - 5
    local line_top = y + h - 19
    local line_thickness = 4
    if mirrored then
        local hook_x = panel_x + panel_w - 9
        local tip_x = panel_x + ramp + 5
        hud.fill(tip_x + 5, line_y, hook_x - tip_x - 5, line_thickness, gold, 1)
        hud.fill(hook_x - 2, line_top + 3, line_thickness, line_y - line_top, gold, 1)
        hud.disc(hook_x, line_top + 3, 2.5, gold)
        hud.poly({tip_x + 5, line_y, tip_x + 5, line_y + line_thickness,
                  panel_x + 2, line_y + line_thickness / 2}, gold)
    else
        local hook_x = panel_x + 9
        local tip_x = panel_x + panel_w - ramp - 5
        hud.fill(hook_x, line_y, tip_x - hook_x - 5, line_thickness, gold, 1)
        hud.fill(hook_x - 2, line_top + 3, line_thickness, line_y - line_top, gold, 1)
        hud.disc(hook_x, line_top + 3, 2.5, gold)
        hud.poly({tip_x, line_y, tip_x, line_y + line_thickness,
                  panel_x + panel_w - 2, line_y + line_thickness / 2}, gold)
    end

    local number = tostring(banner.amount or 0)
    local number_x = mirrored and (panel_x + panel_w - 9) or (panel_x + 8)
    local name_x = mirrored and (panel_x + panel_w - 31) or (panel_x + 31)
    local align = mirrored and "right" or "left"

    hud.text(number_x + (mirrored and 1 or -1), y + 5, number, shadow, 21, align,
             { font = "game", outline = shadow, outline_size = 2 })
    hud.text(number_x, y + 4, number, white, 21, align,
             { font = "game", outline = shadow, outline_size = 2 })

    hud.text(name_x + (mirrored and 1 or -1), y + 6, banner.name, shadow, setting("text_size"), align,
             { font = "game", fit = panel_w - 42, outline = shadow, outline_size = 2 })
    hud.text(name_x, y + 5, banner.name, white, setting("text_size"), align,
             { font = "game", fit = panel_w - 42, outline = shadow, outline_size = 1.5 })

    return true
end

return {
    name = "Anuncio de técnica · Infinite World",
    version = "1.5",
    author = "DragonLR",
    description = "HUD estilo Infinite World: cápsula encajada al panel y marco dorado en forma de gancho redondeado con línea gruesa y punta en rampa, según la referencia; espejo y posición configurable.",
    settings = {
        { id = "x", label = "Posición horizontal (%)", type = "slider",
          min = 0, max = 100, step = 1, default = 2,
          tip = "Ancla del Jugador 1; el Jugador 2 se coloca en espejo al lado opuesto." },
        { id = "y", label = "Posición vertical (%)", type = "slider",
          min = 0, max = 100, step = 1, default = 72,
          tip = "0 = arriba; 100 = abajo." },
        { id = "text_size", label = "Tamaño del nombre", type = "slider",
          min = 14, max = 25, step = 1, default = 20 },
        { id = "duration", label = "Duración (décimas)", type = "slider",
          min = 8, max = 35, step = 1, default = 18 },
        { id = "fade_in", label = "Entrada (centésimas)", type = "slider",
          min = 0, max = 40, step = 5, default = 10 },
        { id = "fade_out", label = "Salida (centésimas)", type = "slider",
          min = 0, max = 60, step = 5, default = 20 },
    },

    on_hud = function(hud, game)
        if not game.battle then
            state.sides = { { seq = nil }, { seq = nil } }
            state.banners = { nil, nil }
            return
        end

        -- Hide the native name every blank, even while the HUD is in a camera cut.
        hud.hide_game("technique")

        local fighters = game.fighters or {}
        inspect_side(fighters[1], 1, game.time)
        inspect_side(fighters[2], 2, game.time)

        if not game.hud_shown then
            for side = 1, 2 do
                if state.banners[side] then state.banners[side].at = game.time end
            end
            return
        end

        for side = 1, 2 do
            local banner = state.banners[side]
            if banner and not draw_banner(hud, banner, game.time) then
                state.banners[side] = nil
            end
        end
    end,
}
