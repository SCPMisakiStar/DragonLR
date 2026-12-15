-- Infinite World-style technique announcement.
-- Draws the compact black-and-gold move banner seen in Dragon Ball Z: Infinite World.
-- Position can be changed from F1 > Mods.

local state = {
    sides = { { seq = nil }, { seq = nil } },
    banner = nil,
}

local function clamp(v, lo, hi)
    return math.max(lo, math.min(hi, v))
end

local function setting(id)
    return bt3.setting(id)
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

    state.banner = {
        side = side,
        name = name,
        slot = fighter.move_slot or 0,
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

    -- Coordinates are percentages of the game's HUD canvas.
    local x = (hud.w - 260) * setting("x") / 100
    local y = (hud.h - 42) * setting("y") / 100
    local w, h = 260, 42
    local function with_alpha(colour)
        local r = (colour >> 24) & 255
        local g = (colour >> 16) & 255
        local b = (colour >> 8) & 255
        local a = colour & 255
        return (r << 24) | (g << 16) | (b << 8) | math.floor(a * alpha)
    end

    local black = with_alpha(0x080A0EDC)
    local gold = with_alpha(0xD6B94FFF)
    local white = with_alpha(0xF7F5EEFF)
    local shadow = with_alpha(0x000000E8)
    local blue = with_alpha(0x326DABFF)
    local pale_blue = with_alpha(0xA9D8F5FF)
    local orange = with_alpha(0xE18A35FF)

    -- Dark translucent nameplate and its narrow gold lower edge.
    hud.fill(x, y, w, h, black)
    hud.fill(x + 1, y + 1, w - 2, 1, with_alpha(0xFFFFFF35))
    hud.fill(x + 5, y + h - 3, w - 10, 2, gold)

    -- Small metallic ability emblem, built from HUD primitives.
    local cx, cy = x + 20, y + 20
    hud.disc(cx, cy, 14, with_alpha(0x111820FF))
    hud.circle(cx, cy, 13, with_alpha(0xD6D9DFFF), 2)
    hud.disc(cx, cy, 9, blue)
    hud.gradient(cx - 7, cy - 7, 14, 14, pale_blue, blue, with_alpha(0x142C56FF), orange)
    hud.circle(cx, cy, 8, with_alpha(0xE7F1F8FF), 1)
    hud.disc(cx - 3, cy - 3, 2, with_alpha(0xFFFFFFFF))

    -- Slot number sits between the emblem and the move name, as in Infinite World.
    local slot = banner.slot
    if slot == nil or slot < 0 then slot = 0 end
    local number = tostring(slot)
    hud.text(x + 39, y + 7, number, shadow, 22, "left",
             { font = "game", outline = shadow, outline_size = 2 })
    hud.text(x + 38, y + 6, number, white, 22, "left",
             { font = "game", outline = shadow, outline_size = 2 })

    hud.text(x + 59, y + 8, banner.name, shadow, setting("text_size"), "left",
             { font = "game", fit = w - 68, outline = shadow, outline_size = 2 })
    hud.text(x + 58, y + 7, banner.name, white, setting("text_size"), "left",
             { font = "game", fit = w - 68, outline = shadow, outline_size = 1.5 })

    return true
end

return {
    name = "Anuncio de técnica · Infinite World",
    version = "1.0",
    author = "DragonLR",
    description = "Recrea la placa negra y dorada de anuncio de técnicas de Infinite World. Posición ajustable.",
    settings = {
        { id = "x", label = "Posición horizontal (%)", type = "slider",
          min = 0, max = 100, step = 1, default = 2,
          tip = "0 = extremo izquierdo; 100 = extremo derecho." },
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
            state.banner = nil
            return
        end

        local fighters = game.fighters or {}
        inspect_side(fighters[1], 1, game.time)
        inspect_side(fighters[2], 2, game.time)

        if not game.hud_shown then
            -- Keep the announcement alive while the native technique camera hides the HUD.
            if state.banner then state.banner.at = game.time end
            return
        end

        if state.banner and draw_banner(hud, state.banner, game.time) then
            hud.hide_game("technique")
        elseif state.banner then
            state.banner = nil
        end
    end,
}
