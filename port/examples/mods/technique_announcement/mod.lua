-- Infinite World-style technique announcement.
-- Player 1 uses the configured anchor; Player 2 is mirrored to the opposite side.
-- The native technique label is hidden while this mod is active.

local capsule_atlas = bt3.image("capsules.png")
local gold_ribbon_image = bt3.image("gold_ribbon.png")
local black_panel_image = bt3.image("black_panel.png")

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

-- Draw a horizontal nine-slice: preserve both end caps and stretch only
-- the middle strip, so rounded/beveled artwork never gets wider or squashed.
local function draw_horizontal_sliced(hud, image, x, y, width, height,
                                      source_width, cap_width, scale, mirrored, tint)
    if not image then return end
    local cap = cap_width * scale
    local middle = math.max(0, width - cap * 2)
    local cap_uv = cap_width / source_width
    local left_u0, left_u1 = mirrored and (1 - cap_uv) or 0,
                             mirrored and 1 or cap_uv
    local right_u0, right_u1 = mirrored and 0 or (1 - cap_uv),
                               mirrored and cap_uv or 1
    local flip = mirrored

    hud.image(image, x, y, cap, height,
              { u0 = left_u0, v0 = 0, u1 = left_u1, v1 = 1,
                tint = tint, flip = flip })
    hud.image(image, x + cap, y, middle, height,
              { u0 = cap_uv, v0 = 0, u1 = 1 - cap_uv, v1 = 1,
                tint = tint, flip = flip })
    hud.image(image, x + cap + middle, y, cap, height,
              { u0 = right_u0, v0 = 0, u1 = right_u1, v1 = 1,
                tint = tint, flip = flip })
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

    -- The supplied layers share a 1480x1080 source canvas. Their alpha bounds
    -- are placed using those original canvas coordinates, so the user's layout
    -- is preserved exactly. The yellow capsule is only the placement reference;
    -- the coloured capsule is selected from capsules.png.
    local scale = (236 / 927) * (setting("scale") / 100)
    local capsule_size = 298 * scale
    local panel_y_offset = (662 - 557) * scale
    local panel_h = 145 * scale
    local ribbon_h = 84 * scale
    local text_size = setting("text_size")

    -- Keep glyph size fixed. Expand the panel and ribbon to fit the actual
    -- move-name length instead of using hud.text's fit option (which shrinks text).
    local name_chars = utf8 and utf8.len and (utf8.len(banner.name) or #banner.name) or #banner.name
    local text_width = name_chars * text_size * 0.62
    local panel_w = math.max(927 * scale, text_width + 70 * scale)
    local ribbon_w = panel_w + 7 * scale
    local panel_offset = (326 - 142) * scale
    local group_w = math.max(capsule_size, panel_offset + panel_w)
    local group_h = math.max(capsule_size, panel_y_offset + panel_h)
    local mirrored = banner.side == 2
    -- Player 1 uses the configured left-side anchor. Player 2 uses the
    -- complementary anchor so the entire mirrored group moves to the right.
    local x_percent = setting("x") / 100
    local x = (hud.w - group_w) * (mirrored and (1 - x_percent) or x_percent)
    local y = (hud.h - group_h) * setting("y") / 100

    local function with_alpha(colour)
        local r = (colour >> 24) & 255
        local g = (colour >> 16) & 255
        local b = (colour >> 8) & 255
        local a = colour & 255
        return (r << 24) | (g << 16) | (b << 8) | math.floor(a * alpha)
    end

    local white = with_alpha(0xFFFFFFFF)
    local shadow = with_alpha(0x000000E8)

    -- The supplied PNGs are stretched horizontally only; their height and
    -- original artwork remain unchanged. The capsule stays at its reference size.
    local capsule_x = x + (mirrored and (group_w - capsule_size) or 0)
    local panel_x = x + (mirrored and (group_w - panel_offset - panel_w) or panel_offset)
    local panel_y = y + panel_y_offset
    local ribbon_x = panel_x + (mirrored and (panel_w - ribbon_w) or 0)
    local ribbon_y = y + (726 - 557) * scale

    -- Back to front: panel, ribbon, coloured capsule.
    -- Original end artwork is kept at its native proportions; only the
    -- transparent/flat centre strip absorbs the extra width.
    draw_horizontal_sliced(hud, black_panel_image, panel_x, panel_y,
                           panel_w, panel_h, 927, 112, scale, mirrored, white)
    draw_horizontal_sliced(hud, gold_ribbon_image, ribbon_x, ribbon_y,
                           ribbon_w, ribbon_h, 934, 112, scale, mirrored, white)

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
        hud.image(capsule_atlas, capsule_x, y, capsule_size, capsule_size,
                  { u0 = u0, v0 = v0, u1 = u1, v1 = v1,
                    tint = white, flip = mirrored })
    end

    local show_cost = banner.kind ~= 3
    local number = tostring(banner.amount or 0)
    local number_x = mirrored and (panel_x + panel_w - 8) or (panel_x + 8)
    local name_x = mirrored and (panel_x + panel_w - 31) or (panel_x + 31)
    local align = mirrored and "right" or "left"
    local text_y = panel_y + 2

    if show_cost then
        hud.text(number_x + (mirrored and 1 or -1), text_y, number, shadow, 21, align,
                 { font = "game", outline = shadow, outline_size = 2 })
        hud.text(number_x, text_y - 1, number, white, 21, align,
                 { font = "game", outline = shadow, outline_size = 2 })
    end

    hud.text(name_x + (mirrored and 1 or -1), text_y + 1, banner.name, shadow, setting("text_size"), align,
             { font = "game", outline = shadow, outline_size = 2 })
    hud.text(name_x, text_y, banner.name, white, setting("text_size"), align,
             { font = "game", outline = shadow, outline_size = 1.5 })

    return true
end

return {
    name = "Anuncio de técnica · Infinite World",
    version = "1.10",
    author = "DragonLR",
    description = "HUD estilo Infinite World con capas PNG originales; panel negro y cinta dorada se adaptan al nombre con extremos sin deformar.",
    settings = {
        { id = "x", label = "Posición horizontal (%)", type = "slider",
          min = 0, max = 100, step = 1, default = 9,
          tip = "Ancla del Jugador 1; el Jugador 2 se coloca en espejo al lado opuesto." },
        { id = "y", label = "Posición vertical (%)", type = "slider",
          min = 0, max = 100, step = 1, default = 100,
          tip = "0 = arriba; 100 = abajo." },
        { id = "scale", label = "Escala del cartel (%)", type = "slider",
          min = 30, max = 100, step = 1, default = 60,
          tip = "Escala todas las capas del cartel manteniendo sus proporciones." },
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
