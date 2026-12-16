-- Cartel personalizado de técnicas.
-- Usa el ID real de la técnica activa y la secuencia de inicio que expone el motor.
-- Ajusta posición, tamaño, aspecto y animaciones desde F1 > Mods.

local clamp = function(v, lo, hi) return math.max(lo, math.min(hi, v)) end
local smooth = function(t) t = clamp(t, 0, 1); return t * t * (3 - 2 * t) end

local state = {
    sides = { { seq = nil }, { seq = nil } },
    banner = nil,
}

local palettes = {
    { bg = 0x101827F0, edge = 0x63B9F0FF, title = 0xF4F8FFFF, sub = 0x9DCDF5FF },
    { bg = 0x24120FF0, edge = 0xFF9A55FF, title = 0xFFF5EFFF, sub = 0xFFD0A0FF },
    { bg = 0x17142AF0, edge = 0xB99BFFFF, title = 0xFFFFFFFF, sub = 0xD5C7FFFF },
    { bg = 0x0D211CF0, edge = 0x72E0B0FF, title = 0xF1FFF8FF, sub = 0xA7EFD0FF },
}

local function setting(id)
    return bt3.setting(id)
end

local function start_banner(side, move, now, id)
    state.banner = {
        side = side,
        name = move.name,
        kind = move.kind,
        id = id,
        at = now,
        duration = setting("duration") / 10,
    }
end

local function inspect_side(f, side, now)
    if not f then return end
    local s = state.sides[side]
    if s.seq == nil then
        s.seq = f.move_seq or 0
        return
    end
    local seq = f.move_seq or s.seq
    if seq ~= s.seq then
        s.seq = seq
        local id, kind = f.move_id or -1, f.move_kind or -1
        if id >= 0 then
            if kind == 3 then
                local form_name = f.form_name
                -- El motor puede devolver "0" como nombre de forma: no mostrar ese ID junto a la cápsula.
                if form_name ~= nil then form_name = tostring(form_name) end
                if form_name == "" or (form_name and form_name:match("^%d+$")) then form_name = nil end
                start_banner(side, {
                    name = form_name or "",
                    kind = "transformation",
                }, now, id)
            else
                local found
                for _, move in ipairs(f.moves or {}) do
                    if move.id == id then found = move; break end
                end
                if found and found.name and found.name ~= "" then
                    start_banner(side, found, now, id)
                else
                    local label = kind == 0 and "HABILIDAD #" or "TÉCNICA #"
                    start_banner(side, { name = label .. tostring(id),
                        kind = kind == 0 and "skill" or (kind == 2 and "ultimate" or "special") }, now, id)
                end
            end
        end
    end
end

local function draw_banner(hud, b, now)
    local enter = setting("enter_time") / 100
    local leave = setting("exit_time") / 100
    local elapsed = now - b.at
    local total = b.duration
    if elapsed >= total then return false end

    local inT = enter > 0 and clamp(elapsed / enter, 0, 1) or 1
    local outStart = math.max(enter, total - leave)
    local outT = leave > 0 and clamp((elapsed - outStart) / leave, 0, 1) or 0
    local alpha = (1 - outT) * (0.35 + 0.65 * smooth(inT))

    local w = setting("width")
    local h = setting("height")
    local baseW, baseH = w, h
    local y = setting("y")
    local x = (hud.w - w) * setting("x") / 100
    local motion = setting("motion")
    local inTravel = (1 - smooth(inT)) * math.min(110, w * 0.35)
    local outTravel = smooth(outT) * math.min(90, w * 0.28)
    if motion == 1 then x = x - inTravel - outTravel
    elseif motion == 2 then x = x + inTravel + outTravel
    elseif motion == 3 then y = y - inTravel * 0.55 + outTravel * 0.55
    elseif motion == 4 then
        local scale = (0.72 + 0.28 * smooth(inT)) * (1 - 0.28 * smooth(outT))
        w, h = w * scale, h * scale
        x, y = x + (baseW - w) * 0.5, y + (baseH - h) * 0.5
    end

    local p = palettes[setting("palette")]
    local function fade(c)
        local r = (c >> 24) & 255
        local g = (c >> 16) & 255
        local bl = (c >> 8) & 255
        local a = c & 255
        return (r << 24) | (g << 16) | (bl << 8) | math.floor(a * alpha)
    end

    local right = setting("align") == 2
    local align = right and "right" or "left"
    local tx = right and x + w - 16 or x + 16
    local style = setting("style")
    local bg = fade(p.bg)
    local edge = fade(p.edge)
    local title = fade(p.title)
    local sub = fade(p.sub)

    if style == 1 then
        hud.gradient(x, y, w, h, bg, bg, 0x05091400, 0x05091400)
        hud.fill(x, y + h - 4, w, 4, edge)
        hud.rect(x, y, w, h, edge, 1.5)
    elseif style == 2 then
        hud.fill(x, y, w, h, bg, 7)
        hud.rect(x, y, w, h, edge, 3)
        hud.fill(x, y, 5, h, edge, 2)
    else
        hud.fill(x, y + 5, w, h - 10, bg)
        hud.poly({ { x, y + 5 }, { x + 14, y }, { x + w, y }, { x + w - 14, y + 5 } }, edge)
        hud.fill(x + 10, y + h - 4, w - 20, 3, edge)
    end

    local label = b.kind == "transformation" and "TRANSFORMACIÓN" or
                  b.kind == "ultimate" and "TÉCNICA DEFINITIVA" or
                  b.kind == "special" and "TÉCNICA ESPECIAL" or "HABILIDAD"
    local prefix = b.side == 1 and "JUGADOR 1" or "JUGADOR 2"
    hud.text(tx, y + 10, prefix .. "  /  " .. label, sub, 12, align,
             { font = "ui", fit = w - 32 })
    if b.name and b.name ~= "" then
        hud.text(tx, y + 31, b.name, title, setting("text_size"), align,
                 { font = "game", fit = w - 32, outline = fade(0x000000D0), outline_size = 1.5 })
    end
    return true
end

return {
    name = "Anuncios de técnicas y transformaciones",
    version = "1.2",
    author = "Demo DragonLR",
    description = "Sustituye visualmente el nombre nativo por un anuncio configurable con animación.",
    settings = {
        { id = "x", label = "Posición X (%)", type = "slider", min = 0, max = 100, step = 2, default = 50 },
        { id = "y", label = "Posición Y", type = "slider", min = 0, max = 420, step = 4, default = 130 },
        { id = "width", label = "Ancho", type = "slider", min = 180, max = 560, step = 10, default = 360 },
        { id = "height", label = "Alto", type = "slider", min = 48, max = 120, step = 4, default = 76 },
        { id = "text_size", label = "Tamaño del texto", type = "slider", min = 14, max = 34, step = 1, default = 24 },
        { id = "duration", label = "Duración (décimas)", type = "slider", min = 8, max = 35, step = 1, default = 18 },
        { id = "enter_time", label = "Entrada (centésimas)", type = "slider", min = 5, max = 60, step = 5, default = 25 },
        { id = "exit_time", label = "Salida (centésimas)", type = "slider", min = 5, max = 60, step = 5, default = 20 },
        { id = "motion", label = "Animación", type = "choice", choices = { "Deslizar izquierda", "Deslizar derecha", "Caer desde arriba", "Zoom" }, default = 1 },
        { id = "palette", label = "Paleta", type = "choice", choices = { "Azul", "Naranja", "Violeta", "Verde" }, default = 1 },
        { id = "style", label = "Diseño", type = "choice", choices = { "Banda angular", "Panel redondeado", "Placa de combate" }, default = 2 },
        { id = "align", label = "Alineación", type = "choice", choices = { "Izquierda", "Derecha" }, default = 1 },
    },

    on_hud = function(hud, game)
        local now = game.time
        if game.battle then
            local fighters = game.fighters or {}
            inspect_side(fighters[1], 1, now)
            inspect_side(fighters[2], 2, now)
            if not game.hud_shown then
                -- Keep the event pending through native camera cuts where the HUD is hidden.
                if state.banner then state.banner.at = now end
                return
            end
        else
            state.sides = { { seq = nil }, { seq = nil } }
            state.banner = nil
            return
        end

        if state.banner then
            if draw_banner(hud, state.banner, now) then
                -- Oculta únicamente el nombre de técnica instrumentado por el port.
                hud.hide_game("technique")
            else
                state.banner = nil
            end
        end
    end,
}
