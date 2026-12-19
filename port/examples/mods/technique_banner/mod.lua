-- Cartel de técnicas: muestra las técnicas del personaje activo de cada lado.
-- Es un panel informativo de las técnicas disponibles; no detecta cuál se está ejecutando.
-- Copia esta carpeta dentro de mods/ y activa el mod desde F1 > Mods.

local COLOUR = {
    panel = 0x101827E8,
    edge = 0x63B9F0FF,
    text = 0xF4F7FFFF,
    muted = 0xAAB6C8FF,
    skill = 0x75D6A0FF,
    special = 0xFFD27AFF,
    ultimate = 0xFF8D8DFF,
    unavailable = 0x7D8795FF,
}

local function draw_side(hud, fighter, side, width)
    if not fighter then return end

    local moves = {}
    for i, move in ipairs(fighter.moves or {}) do
        if move.name and move.name ~= "" then
            moves[#moves + 1] = move
        end
    end
    if #moves == 0 then return end

    local margin = 14
    local panel_w = math.min(232, width * 0.34)
    local row_h = 23
    local panel_h = 31 + #moves * row_h + 8
    local x = side == 1 and margin or width - panel_w - margin
    local y = hud.h - panel_h - 18
    local right = side == 2
    local align = right and "right" or "left"
    local tx = right and (x + panel_w - 10) or (x + 10)

    hud.fill(x, y, panel_w, panel_h, COLOUR.panel, 5)
    hud.rect(x, y, panel_w, panel_h, COLOUR.edge, 1.5)
    hud.fill(x, y, panel_w, 25, 0x263B58F2, 5)
    hud.text(tx, y + 5, side == 1 and "TÉCNICAS · J1" or "TÉCNICAS · J2",
             COLOUR.text, 14, align, { font = "ui", fit = panel_w - 20 })

    for i, move in ipairs(moves) do
        local row_y = y + 30 + (i - 1) * row_h
        local kind = move.kind == "ultimate" and "ULT" or
                     move.kind == "special" and "ESP" or "HAB"
        local kind_colour = move.kind == "ultimate" and COLOUR.ultimate or
                            move.kind == "special" and COLOUR.special or COLOUR.skill
        local name_colour = move.usable and COLOUR.text or COLOUR.unavailable
        local button = move.button == "circle" and "○" or
                       move.button == "triangle" and "△" or "•"
        local label = kind .. "  " .. button .. "  " .. move.name
        hud.text(tx, row_y, label, name_colour, 11, align,
                 { font = "game", fit = panel_w - 20, outline = 0x000000B0 })
        hud.fill(right and (x + panel_w - 4) or (x + 2), row_y + 4, 2, 13, kind_colour)
    end
end

return {
    name = "Cartel de técnicas",
    version = "1.0",
    author = "Demo DragonLR",
    description = "Muestra las técnicas disponibles de ambos personajes durante el combate.",
    on_hud = function(hud, game)
        if not game.battle or not game.hud_shown then return end
        draw_side(hud, game.fighters and game.fighters[1], 1, hud.w)
        draw_side(hud, game.fighters and game.fighters[2], 2, hud.w)
    end,
}
