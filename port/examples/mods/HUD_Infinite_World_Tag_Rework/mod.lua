-- Infinite World HUD (rework): el marco son tres PNG del mismo lienzo (2172 x 724) que encajan superpuestos.
-- Capas de atrás hacia delante:
--   iw_fondo.png   fondo azul de la ventana del personaje
--   retrato        recortado a la forma de la ventana (tabla WIN)
--   iw_ventana.png cristal semitransparente: queda POR ENCIMA del retrato
--   iw_tag.png     acople del equipo y de la barra Tag (solo en modos por equipos)
--   iw_marco.png   el marco metálico
-- y encima del marco: vida (marco rojo del concepto), 10 barras de ki (morado) y 7 indicadores de reserva (verdes).
-- Todas las coordenadas de este archivo están en píxeles del lienzo ORIGINAL (2172 x 724), así que se pueden medir
-- directamente sobre la imagen de concepto. El lado derecho es el espejo del izquierdo.

local sin, cos, floor, min, max, abs, pi = math.sin, math.cos, math.floor, math.min, math.max, math.abs, math.pi
local function clamp01(v) return v < 0 and 0 or v > 1 and 1 or v end
local function lerp(a, b, t) return a + (b - a) * t end

local CW, CH = 2172, 724
bt3.log("Infinite World HUD 4.2.2 cargado (explosion de marco nueva)")
local S, TOP, K, MARGIN = 1, 8, 0.12, 3 -- S: escala del emblema; K: unidades del HUD por píxel del lienzo
local alphaAll = 1

local function rgba(r, g, b, a)
    local A = floor(255 * (a or 1) * alphaAll + 0.5)
    A = A < 0 and 0 or A > 255 and 255 or A
    r = r < 0 and 0 or r > 255 and 255 or r
    g = g < 0 and 0 or g > 255 and 255 or g
    b = b < 0 and 0 or b > 255 and 255 or b
    return (floor(r + 0.5) << 24) | (floor(g + 0.5) << 16) | (floor(b + 0.5) << 8) | A
end
local function rnd(seed)
    local x = sin(seed * 12.9898 + 78.233) * 43758.5453
    return x - floor(x)
end

-- vista de un lado: del lienzo a unidades del HUD
local function view(hud, right)
    local function X(x)
        local u = MARGIN + (x - 12) * K
        return right and hud.w - u or u
    end
    return { right = right, X = X, Y = function(y) return TOP + (y - 88) * K end }
end

local function points(v, pts)
    local p = {}
    for i = 1, #pts, 2 do p[#p + 1] = { v.X(pts[i]), v.Y(pts[i + 1]) } end
    return p
end
local function poly(hud, v, pts, col) hud.poly(points(v, pts), col) end
local function path(hud, v, pts, col, th, closed) hud.path(points(v, pts), col, th * K, closed or false) end

-- paralelogramo inclinado: xa..xb medidos en la BASE (y = base), con degradado vertical
local function slant(hud, v, xa, xb, y0, y1, base, lean, ctop, cbot)
    local d0, d1 = (base - y0) * lean, (base - y1) * lean
    hud.band({ { v.X(xa + d0), v.Y(y0) }, { v.X(xb + d0), v.Y(y0) } },
             { { v.X(xa + d1), v.Y(y1) }, { v.X(xb + d1), v.Y(y1) } }, { ctop, ctop }, { cbot or ctop, cbot or ctop })
end
local function slant_pts(xa, xb, y0, y1, base, lean)
    local d0, d1 = (base - y0) * lean, (base - y1) * lean
    return { xa + d0, y0, xb + d0, y0, xb + d1, y1, xa + d1, y1 }
end

-- ------------------------------------------------------------------------------------------------- imágenes
local IMG, IMG_ERR = {}, nil
local function load_images()
    for key, file in pairs({ fondo = "iw_fondo.png", ventana = "iw_ventana.png", marco = "iw_marco.png", tag = "iw_tag.png" }) do
        if not IMG[key] then
            local id, why = bt3.image(file)
            if id then IMG[key] = id else IMG_ERR = file .. ": " .. tostring(why) end
        end
    end
end

local function layer(hud, v, key, tint)
    if not IMG[key] then return end
    local a, b = v.X(0), v.X(CW)
    hud.image(IMG[key], min(a, b), v.Y(0), CW * K, CH * K, { flip = v.right, tint = tint or rgba(255, 255, 255, 1) })
end

-- ------------------------------------------------------------------------------------------------- retrato
-- Límites del retrato: la ventana, en franjas de 8 px de alto { y, x_izquierda, x_derecha }. Llevan 6 px de
-- margen que queda escondido bajo el contorno del marco. Nada del personaje se dibuja fuera de estas franjas.
local WIN_H = 8
local WIN = {
    {138,628,640}, {146,298,641}, {154,273,638}, {162,258,635}, {170,245,633}, {178,233,630},
    {186,218,626}, {194,204,623}, {202,189,619}, {210,180,616}, {218,173,612}, {226,168,609},
    {234,164,605}, {242,161,602}, {250,157,599}, {258,152,596}, {266,148,592}, {274,144,589},
    {282,140,586}, {290,137,583}, {298,133,580}, {306,129,577}, {314,124,575}, {322,120,572},
    {330,115,569}, {338,111,566}, {346,106,564}, {354,102,561}, {362,98,559}, {370,95,557},
    {378,92,554}, {386,89,552}, {394,84,550}, {402,80,548}, {410,75,546}, {418,70,543},
    {426,40,539}, {434,47,531}, {442,58,521}, {450,73,511}, {458,80,500}, {466,89,489},
    {474,97,478}, {482,106,465}, {490,117,452}, {498,130,438}, {506,150,423}, {514,289,406},
    {522,358,386},
}

local function portrait_fx(f, an, now)
    local hp = f.hp or 0
    if hp <= 0 then
        local t = an.expAt and (now - an.expAt) or 99
        local a = t < 0.6 and (1 - t / 0.6) or 0
        return { dead = true, dx = sin(t * 75) * a * 14, dy = sin(t * 57 + 1) * a * 8 }
    end
    if hp <= 10000 then
        local ph = now % 1
        local beat = ph < 0.09 and sin(ph / 0.09 * pi / 2) or math.exp(-(ph - 0.09) / 0.22)
        return { low = 0.22 + 0.78 * clamp01(beat) }
    end
    return {}
end

local function draw_portrait(hud, v, side, f, an, now)
    local fx = portrait_fx(f, an, now)
    local r = fx.low and 1 - 0.7 * fx.low or 1
    layer(hud, v, "fondo", fx.low and rgba(255, 255 * r, 255 * r, 1) or nil)
    if not bt3.setting("portraits") then return end
    -- Posición de la CARA y ancho del retrato, copiados del ejemplo (Goku): cara en (365, 312), ancho 500 px.
    local zoom = bt3.setting("portrait_zoom") / 100
    local fx0 = v.X(365 + bt3.setting("portrait_x") + (fx.dx or 0))
    local fy0 = v.Y(312 + bt3.setting("portrait_y") + (fx.dy or 0))
    local tint = fx.low and rgba(255, 255 - 175 * fx.low, 255 - 175 * fx.low, 1) or rgba(255, 255, 255, 1)
    for i = 1, #WIN do
        local w = WIN[i]
        local a, b = v.X(w[2]), v.X(w[3])
        hud.portrait(side, fx0, fy0, 500 * K * zoom, 0, {
            face = true, flip = v.right, tint = tint, band = fx.dead and "grey" or nil,
            window = { x0 = min(a, b), y0 = v.Y(w[1]), x1 = max(a, b), y1 = v.Y(w[1] + WIN_H) },
        })
    end
end

-- ------------------------------------------------------------------------------------------------- vida (marco rojo)
local HP = { x0 = 609, x1 = 2028, y0 = 193, y1 = 254, lean = 25 / 71 }
local HPCOL = {
    green  = { { 110, 245, 90 },  { 30, 190, 40 },  { 18, 160, 25 }, { 0, 108, 14 } },
    yellow = { { 255, 244, 90 },  { 245, 205, 22 }, { 220, 170, 0 }, { 156, 112, 0 } },
    red    = { { 255, 104, 80 },  { 232, 44, 32 },  { 196, 26, 20 }, { 128, 10, 10 } },
}
local function hp_kind(left) return left == 1 and "red" or left == 2 and "yellow" or "green" end

-- Explosión de la barra al quedar sin vida: destello blanco en la ranura, una onda de detonación que recorre la barra
-- desde el lado por el que se vació, y cada tesela sale despedida girando (de blanco incandescente a rojo oscuro) con
-- bola de fuego, humo, chispas con estela y una onda expansiva en el punto de origen.
local EXPL = { cols = 28, rows = 3, chain = 0.30, life = 0.95, g = 1900 }
local function draw_explosion(hud, v, an, now, fromPortrait)
    local t = now - an.expAt
    if t > EXPL.chain + EXPL.life + 0.25 then return end
    local len = HP.x1 - HP.x0
    local midY = (HP.y0 + HP.y1) / 2
    local ox = fromPortrait and HP.x0 or HP.x1
    local dir = fromPortrait and 1 or -1
    local remnant = an.expTrail or 0
    local cw, rh = len / EXPL.cols, (HP.y1 - HP.y0) / EXPL.rows
    local function sx(x, y) return x + (HP.y1 - y) * HP.lean end

    -- destello blanco sobre toda la ranura
    if t < 0.14 then
        local k = 1 - t / 0.14
        slant(hud, v, HP.x0, HP.x1, HP.y0, HP.y1, HP.y1, HP.lean, rgba(255, 255, 235, 0.9 * k), rgba(255, 190, 90, 0.9 * k))
    end
    -- onda expansiva y bola de fuego en el punto de origen
    if t < 0.55 then
        local k = t / 0.55
        hud.circle(v.X(ox), v.Y(midY), (30 + 360 * k) * K, rgba(255, 215, 130, 1 - k), (16 - 12 * k) * K)
        hud.glow(v.X(ox), v.Y(midY), (90 + 220 * k) * K, rgba(255, 245, 210, 0.9 * (1 - k)), rgba(255, 130, 40, 0.5 * (1 - k)))
    end
    -- frente de la detonación
    if t < EXPL.chain + 0.12 then
        local fr = clamp01(t / EXPL.chain)
        local fx = ox + dir * len * fr
        hud.glow(v.X(fx), v.Y(midY), 170 * K, rgba(255, 252, 230, 0.9), rgba(255, 150, 50, 0.45))
        path(hud, v, { sx(fx, HP.y0 - 6), HP.y0 - 6, sx(fx, HP.y1 + 6), HP.y1 + 6 }, rgba(255, 255, 255, 0.95), 8)
    end

    for c = 0, EXPL.cols - 1 do
        local u = (c + 0.5) / EXPL.cols
        local delay = (fromPortrait and u or 1 - u) * EXPL.chain
        local s = t - delay
        local x0 = HP.x0 + c * cw
        local inRem = (fromPortrait and u <= remnant) or ((not fromPortrait) and u >= 1 - remnant)
        local cxm = sx(x0 + cw / 2, midY)

        for r = 0, EXPL.rows - 1 do
            local y0, y1 = HP.y0 + r * rh, HP.y0 + (r + 1) * rh
            local pts = { { sx(x0, y0), y0 }, { sx(x0 + cw - 1, y0), y0 }, { sx(x0 + cw - 1, y1), y1 }, { sx(x0, y1), y1 } }
            if s <= 0 then
                local col = inRem and (r == 0 and rgba(255, 120, 60, 1) or rgba(205, 40, 25, 1)) or rgba(34, 52, 64, 1)
                hud.poly({ { v.X(pts[1][1]), v.Y(pts[1][2]) }, { v.X(pts[2][1]), v.Y(pts[2][2]) },
                           { v.X(pts[3][1]), v.Y(pts[3][2]) }, { v.X(pts[4][1]), v.Y(pts[4][2]) } }, col)
            elseif s < EXPL.life then
                local k = s / EXPL.life
                local seed = c * 7 + r * 31 + 1
                local away = (fromPortrait and u or 1 - u)
                local vx = dir * (60 + rnd(seed) * 380) * (0.35 + away) + (rnd(seed + 3) - 0.5) * 220
                local vy = -(260 + rnd(seed + 1) * 900) * (r == 0 and 1.15 or 0.85)
                local ang = (rnd(seed + 2) - 0.5) * 18 * s
                local dx, dy = vx * s, vy * s + 0.5 * EXPL.g * s * s
                local cx, cy = sx(x0 + cw / 2, (y0 + y1) / 2), (y0 + y1) / 2
                local ca, sa = cos(ang), sin(ang)
                local q = {}
                for _, p in ipairs(pts) do
                    local rx, ry = p[1] - cx, p[2] - cy
                    q[#q + 1] = { v.X(cx + dx + rx * ca - ry * sa), v.Y(cy + dy + rx * sa + ry * ca) }
                end
                local heat = 1 - k
                local fade = k > 0.55 and 1 - (k - 0.55) / 0.45 or 1
                hud.poly(q, rgba(255 * lerp(0.4, 1, heat), lerp(40, 240, heat * heat), lerp(15, 170, heat ^ 3), fade))
                if r == 1 and k < 0.6 then -- estela de brasa
                    hud.glow(v.X(cx + dx), v.Y(cy + dy), 60 * K, rgba(255, 150, 40, 0.38 * (1 - k / 0.6)), rgba(255, 90, 10, 0.12 * (1 - k / 0.6)))
                end
            end
        end

        if s > 0 then
            if s < 0.45 then -- bola de fuego de la columna
                local k = s / 0.45
                hud.glow(v.X(cxm), v.Y(midY), (70 + 190 * k) * K, rgba(255, 238, 170, 0.85 * (1 - k)), rgba(255, 110, 20, 0.45 * (1 - k)))
            end
            if s > 0.12 and s < 0.95 then -- humo que sube
                local k = (s - 0.12) / 0.83
                hud.glow(v.X(cxm + dir * 60 * k), v.Y(midY - 260 * k), (80 + 150 * k) * K, rgba(38, 30, 30, 0.34 * (1 - k)), rgba(20, 16, 16, 0.12 * (1 - k)))
            end
            if c % 2 == 0 then -- chispas con estela
                for i = 0, 3 do
                    local sd = c * 13 + i * 5 + 100
                    local life = 0.4 + rnd(sd) * 0.5
                    if s < life then
                        local a = -pi * (0.05 + 0.9 * rnd(sd + 1))
                        local sp = 300 + rnd(sd + 2) * 750
                        local vx, vy = cos(a) * sp, sin(a) * sp
                        local px, py = cxm + vx * s, midY + vy * s + 0.5 * EXPL.g * 0.6 * s * s
                        local qx, qy = px - vx * 0.045, py - (vy + EXPL.g * 0.6 * s) * 0.045
                        local k = s / life
                        hud.line(v.X(qx), v.Y(qy), v.X(px), v.Y(py), rgba(255, lerp(250, 70, k), lerp(200, 20, k), 1 - k * k), (14 - 8 * k) * K)
                    end
                end
            end
        end
    end
end

local function draw_health(hud, v, an, hp, now)
    local left = hp > 0 and min((hp + 9999) // 10000, 7) or 0
    local fromPortrait = bt3.setting("drain") == 1
    if hp > 0 then an.logged = nil end
    if hp <= 0 and an.expAt then
        if not an.logged then an.logged = true; bt3.log("barra vacia: explosion de la barra iniciada") end
        draw_explosion(hud, v, an, now, fromPortrait)
        return 0
    end
    local frac = left > 0 and clamp01((hp - (left - 1) * 10000) / 10000) or 0
    local trail = left > 0 and clamp01((an.trail - (left - 1) * 10000) / 10000) or 0
    local kind = hp_kind(left)
    local pal = HPCOL[kind]
    local len, mid = HP.x1 - HP.x0, (HP.y0 + HP.y1) / 2
    local function span(f)
        if fromPortrait then return HP.x0, HP.x0 + len * f end
        return HP.x1 - len * f, HP.x1
    end
    local function fill(f, c1, c2, c3, c4)
        local xa, xb = span(f)
        slant(hud, v, xa, xb, HP.y0, mid, HP.y1, HP.lean, c1, c2)
        slant(hud, v, xa, xb, mid, HP.y1, HP.y1, HP.lean, c3, c4)
    end
    -- ranura hundida
    slant(hud, v, HP.x0, HP.x1, HP.y0, HP.y1, HP.y1, HP.lean, rgba(12, 22, 30, 1), rgba(34, 52, 64, 1))
    if bt3.setting("trail") and trail > frac + 0.002 then
        local top = kind == "red" and rgba(255, 230, 215, 1) or rgba(255, 150, 60, 1)
        local bot = kind == "red" and rgba(215, 120, 100, 1) or rgba(160, 22, 10, 1)
        fill(trail, top, top, bot, bot)
    end
    if frac > 0.002 then
        local k = kind == "red" and 0.82 + 0.18 * sin(now * 10) or 1
        local function c(i) return rgba(pal[i][1] * k, pal[i][2] * k, pal[i][3] * k, 1) end
        fill(frac, c(1), c(2), c(3), c(4))
    end
    path(hud, v, slant_pts(HP.x0, HP.x1, HP.y0, HP.y1, HP.y1, HP.lean), rgba(10, 20, 28, 1), 7, true)
    return left
end

-- ------------------------------------------------------------------------------------------------- reservas (verdes)
local CELL = { x0 = 1675, pitch = 57, w = 42, y0 = 123, y1 = 168, n = 7 }
local function draw_cells(hud, v, left)
    for i = 0, CELL.n - 1 do
        -- la celda 0 (junto al centro de la placa) es la última barra: roja; la 1 amarilla; el resto verdes
        local x = CELL.x0 + i * CELL.pitch
        local c = i >= left and { 40, 58, 70 } or i == 0 and { 235, 60, 45 } or i == 1 and { 245, 205, 30 } or { 65, 205, 75 }
        local box = { x, CELL.y0, x + CELL.w, CELL.y0, x + CELL.w, CELL.y1, x, CELL.y1 }
        poly(hud, v, box, rgba(c[1], c[2], c[3], 1))
        if i < left then
            poly(hud, v, { x + 7, CELL.y0 + 7, x + CELL.w - 7, CELL.y0 + 7, x + CELL.w - 7, CELL.y0 + 18, x + 7, CELL.y0 + 18 },
                 rgba(255, 255, 255, 0.45))
        end
        path(hud, v, box, rgba(12, 24, 34, 1), 7, true)
    end
end

-- ------------------------------------------------------------------------------------------------- ki (marco morado)
-- 5 barras amarillas (ki) y 5 azules más bajas (poder máximo), inclinadas como el marco.
local KI = { y0 = 288, y1 = 434, lean = 0.25 }
local KI_CELL = {}
for i = 0, 9 do
    local blue = i >= 5
    KI_CELL[i] = {
        x = blue and (964 + (i - 5) * 57) or (582 + i * 75), w = blue and 49 or 66,
        y1 = blue and KI.y0 + (KI.y1 - KI.y0) * 0.57 or KI.y1,
    }
end

local function draw_ki(hud, v, an, f, now)
    local kiMax = (f.ki_max or 0) > 0 and f.ki_max or 100000
    local powered = f.powered_up and true or false
    local yellowAll = powered and 5 or clamp01((f.ki or 0) / kiMax) * 5
    local blueAll = clamp01((f.max_power or 0) / 30000) * 5
    local trailAll = powered and 0 or clamp01((an.kiTrail or 0) / kiMax) * 5
    local full = (f.ki or 0) >= kiMax - 1
    local pulse = full and (0.9 + 0.1 * sin(now * 9)) or 1
    for i = 0, 9 do
        local blue = i >= 5
        local j = blue and i - 5 or i
        local c = KI_CELL[i]
        local H = c.y1 - KI.y0
        local function part(fa, fb, c0, c1) -- tramo de la barra entre las fracciones fa (abajo) y fb (arriba)
            slant(hud, v, c.x, c.x + c.w, c.y1 - H * fb, c.y1 - H * fa, KI.y1, KI.lean, c0, c1)
        end
        part(0, 1, rgba(10, 16, 30, 1), rgba(30, 44, 62, 1))
        local fill = clamp01((blue and blueAll or yellowAll) - j)
        local lost = blue and 0 or clamp01(trailAll - j)
        if lost > fill + 0.001 then part(0, lost, rgba(230, 40, 30, 1)) end
        if fill > 0.001 then
            local k = pulse
            if f.charging and not full and not powered and not blue and fill < 0.999 then k = 0.75 + 0.25 * sin(now * 16) end
            if blue or powered then
                part(0, fill, rgba(130 * k, 225 * k, 255 * k, 1), rgba(30 * k, 110 * k, 250 * k, 1))
            else
                part(0, fill, rgba(255 * k, 250 * k, 80 * k, 1), rgba(245 * k, 185 * k, 0, 1))
            end
            if f.charging and fill > 0.05 then
                local ph = (now * 1.7 - j * 0.13 - (blue and 0.65 or 0)) % 1
                local fa = ph * fill
                local fb = min(fill, fa + 0.22)
                if fb > fa then part(fa, fb, rgba(255, 255, 255, 0.55 * sin(ph * pi))) end
            end
        end
        path(hud, v, slant_pts(c.x, c.x + c.w, KI.y0, c.y1, KI.y1, KI.lean), rgba(6, 12, 22, 1), 7, true)
    end
end

-- ------------------------------------------------------------------------------------------------- blast
-- Línea fina en la curva de abajo (no está en el concepto; se puede apagar en los ajustes).
local BLAST = { 82,482, 150,518, 245,545, 340,551, 430,540, 510,514, 585,482 }
local function draw_blast(hud, v, blast, blastMax, now)
    local n = #BLAST // 2
    local frac = blastMax > 0 and clamp01(blast / blastMax) or 0
    local function seg(upto, colour, th)
        local p = { BLAST[1], BLAST[2] }
        local want = upto * (n - 1)
        for i = 1, n - 1 do
            local t = clamp01(want - (i - 1))
            if t <= 0 then break end
            p[#p + 1] = lerp(BLAST[2 * i - 1], BLAST[2 * i + 1], t)
            p[#p + 1] = lerp(BLAST[2 * i], BLAST[2 * i + 2], t)
        end
        if #p >= 4 then path(hud, v, p, colour, th) end
    end
    seg(1, rgba(10, 30, 44, 0.9), 24)
    local glow = frac >= 0.999 and 0.85 + 0.15 * sin(now * 9) or 1
    seg(frac, rgba(70 * glow, 235 * glow, 190 * glow, 1), 14)
    local stocks = min(7, floor(blastMax / 100000 + 0.001))
    for k = 1, stocks - 1 do
        local q = k / stocks * (n - 1)
        local i = floor(q) + 1
        local t = q - floor(q)
        local x = lerp(BLAST[2 * i - 1], BLAST[2 * i + 1], t)
        local y = lerp(BLAST[2 * i], BLAST[2 * i + 2], t)
        path(hud, v, { x, y - 12, x, y + 12 }, rgba(4, 16, 24, 1), 7)
    end
end

-- ------------------------------------------------------------------------------------------------- rayos
local function bolt_paths(V)
    local function P(t) return points(V, t) end
    return {
        P({ 630,118, 1620,118, 1650,95, 2155,95, 2070,310, 1390,310 }),
        P({ 630,118, 605,135, 295,135, 180,200, 65,420, 15,495, 60,540, 200,592, 360,610, 500,595, 650,535, 850,497, 1305,497, 1425,195 }),
    }
end
local function bolt_points(path, sd)
    local n = #path
    local cum, total = { 0 }, 0
    for i = 2, n do
        local dx, dy = path[i][1] - path[i - 1][1], path[i][2] - path[i - 1][2]
        total = total + math.sqrt(dx * dx + dy * dy)
        cum[i] = total
    end
    local segs = math.max(6, floor(total / (4.5 * S) + 0.5))
    local pts, i = {}, 1
    for k = 0, segs do
        local d = total * k / segs
        while i < n - 1 and cum[i + 1] < d do i = i + 1 end
        local a, b = path[i], path[i + 1]
        local sl = cum[i + 1] - cum[i]
        local t = sl > 0 and (d - cum[i]) / sl or 0
        local dx, dy = b[1] - a[1], b[2] - a[2]
        local len = math.sqrt(dx * dx + dy * dy)
        local nx, ny = 0, 0
        if len > 0 then nx, ny = -dy / len, dx / len end
        local j = (k == 0 or k == segs) and 0 or (rnd(sd + 10 + k) - 0.5) * 6.5 * S
        pts[#pts + 1] = { a[1] + dx * t + nx * j, a[2] + dy * t + ny * j }
    end
    return pts
end

local function draw_lightning(hud, V, now, blue, strong)
    local tick = floor(now * 20)
    local layers = strong and 2 or 1
    local cg = blue and { 120, 200, 255 } or { 255, 230, 80 }
    -- resplandor suave sobre la placa del ki y, más tenue, sobre la placa superior
        local pulse = 0.9 + 0.1 * sin(now * 13)
    hud.glow(V.X(940), V.Y(360), (strong and 44 or 34) * S * pulse,
             rgba(cg[1], cg[2], cg[3], 0.28), rgba(cg[1], cg[2], cg[3], 0.10))
    hud.glow(V.X(1500), V.Y(220), (strong and 40 or 30) * S * pulse,
             rgba(cg[1], cg[2], cg[3], 0.14), rgba(cg[1], cg[2], cg[3], 0.05))
    local paths = bolt_paths(V)
    for layer = 1, layers do
        for pi_, path in ipairs(paths) do
            local sd = tick * 17 + pi_ * 1000 + layer * 7919
            local pts = bolt_points(path, sd)
            local core = 0.7 + 0.3 * rnd(sd + 600)  -- (un parpadeo ligero)
            hud.path(pts, rgba(cg[1], cg[2], cg[3], 0.45), 3.2 * S, false)   -- aureola
            hud.path(pts, rgba(255, 255, 255, core), 1.0 * S, false)          -- núcleo
            -- ramitas que se separan del rayo (una por cada ~8 tramos, al azar)
            for q = 1, floor(#pts / 8) do
                if rnd(sd + 500 + q * 3) < 0.45 then
                    local m = pts[2 + floor(rnd(sd + 501 + q * 3) * (#pts - 2))]
                    local a = rnd(sd + 502 + q * 3) * 2 * pi
                    local bl = (3 + rnd(sd + 503 + q * 3) * 4) * S
                    hud.path({ m, { m[1] + cos(a) * bl, m[2] + sin(a) * bl } }, rgba(255, 255, 255, 0.8), 0.7 * S, false)
                end
            end
        end
    end
end


-- ------------------------------------------------------------------------------------------------- estados y equipo
-- En el hueco libre bajo la placa derecha.
local STAT = { { "attack", "A", 232, 70, 52 }, { "speed", "S", 70, 200, 255 }, { "defence", "D", 120, 150, 255 }, { "ki", "K", 255, 210, 60 } }
local function draw_status(hud, v, f)
    for k, d in ipairs(STAT) do
        local st = f.status and f.status[d[1]] or 0
        local x, on = 1420 + (k - 1) * 95, st ~= 0
        poly(hud, v, slant_pts(x, x + 76, 520, 590, 590, 0.3), rgba(8, 16, 36, on and 0.9 or 0.5))
        path(hud, v, slant_pts(x, x + 76, 520, 590, 590, 0.3), rgba(d[3], d[4], d[5], on and 1 or 0.3), 7, true)
        hud.text(v.X(x + 48), v.Y(577), d[2], rgba(255, 255, 255, on and 1 or 0.45), 58 * K, "center", { baseline = true, font = "ui" })
        if on then
            local y, dir = st > 0 and 535 or 575, st > 0 and -1 or 1
            poly(hud, v, { x + 80, y + 15 * dir, x + 98, y - 12 * dir, x + 62, y - 12 * dir },
                 st > 0 and rgba(92, 255, 122, 1) or rgba(255, 75, 58, 1))
        end
    end
end

-- Acople de equipo (iw_tag.png). Ventana roja del concepto: el medidor de Tag y, debajo, la palabra TAG.
-- Marco morado: las 5 tarjetas de los miembros (paralelogramos inclinados como el marco).
local function has_team(f) return bt3.setting("team") and min(f.count or 1, 5) >= 2 end

local TAG = { xa = 1372, xb = 1520, y0 = 316, y1 = 333, base = 370, lean = 0.35, cx = 1453, text_y = 368, size = 44 }
-- se dibuja ANTES del acople: el acople y el marco le dan el contorno de la ventana
local function draw_tag_bar(hud, v, f, now)
    local g = clamp01((f.switch_gauge or 0) / 100000)
    local full = g >= 0.999
    local k = full and 0.8 + 0.2 * sin(now * 7) or 1
    slant(hud, v, TAG.xa - 10, TAG.xb + 14, 310, 374, TAG.base, TAG.lean, rgba(6, 14, 22, 1)) -- fondo de la ventana
    slant(hud, v, TAG.xa, TAG.xb, TAG.y0, TAG.y1, TAG.base, TAG.lean, rgba(8, 17, 27, 1), rgba(22, 38, 52, 1))
    if g > 0.004 then
        local xf = TAG.xa + (TAG.xb - TAG.xa) * g
        if full then
            slant(hud, v, TAG.xa, xf, TAG.y0, TAG.y1, TAG.base, TAG.lean, rgba(255, 245 * k, 160 * k, 1), rgba(255 * k, 190 * k, 50 * k, 1))
        else
            slant(hud, v, TAG.xa, xf, TAG.y0, TAG.y1, TAG.base, TAG.lean, rgba(140, 238, 255, 1), rgba(38, 138, 255, 1))
            path(hud, v, { xf + (TAG.base - TAG.y0) * TAG.lean, TAG.y0, xf + (TAG.base - TAG.y1) * TAG.lean, TAG.y1 },
                 rgba(235, 250, 255, 0.95), 3)
        end
    end
    path(hud, v, slant_pts(TAG.xa, TAG.xb, TAG.y0, TAG.y1, TAG.base, TAG.lean), rgba(4, 10, 18, 1), 4, true)
    -- "TAG": apagada hasta que el Tag está disponible, entonces se ilumina (dorada, con resplandor y latido)
    local ty = TAG.text_y
    if full then
        hud.glow(v.X(TAG.cx), v.Y(ty - 15), 70 * K, rgba(255, 215, 80, 0.45 * k), rgba(255, 190, 40, 0.15 * k))
        hud.text(v.X(TAG.cx), v.Y(ty), "TAG", rgba(255, 240 * k, 140 * k, 1), TAG.size * K, "center",
                 { baseline = true, font = "ui", outline = rgba(120, 60, 0, 1), outline_size = 2.4 * K })
    else
        hud.text(v.X(TAG.cx), v.Y(ty), "TAG", rgba(78, 104, 122, 1), TAG.size * K, "center",
                 { baseline = true, font = "ui", outline = rgba(8, 18, 28, 1), outline_size = 2 * K })
    end
end

-- tarjetas: columnas inclinadas dentro del marco morado (base y = 452)
local CARD = { x0 = 1549, pitch = 83, w = 71, lean = 0.35, base = 452, py0 = 332, py1 = 418, hy0 = 427, hy1 = 445, sq = 88, strip = 6 }
local function draw_team_cards(hud, v, side, f, now)
    local count = min(f.count or 1, 5)
    for i = 1, 5 do
        local m = f.members and f.members[i]
        local present = i <= count and m and m.present
        local xb = CARD.x0 + (i - 1) * CARD.pitch
        local hp, hpMax = m and m.hp or 0, (m and (m.hp_max or 0) > 0) and m.hp_max or 10000
        local dead = present and hp <= 0
        local box = slant_pts(xb, xb + CARD.w, CARD.py0, CARD.py1, CARD.base, CARD.lean)
        poly(hud, v, box, rgba(8, 14, 30, present and 0.95 or 0.45))
        if present then
            -- El retrato va dentro de su tarjeta: se recorta con hud.clip en franjas que siguen la inclinación del marco
            -- (la opción "window" de hud.portrait solo vale con face = true, por eso antes se salía de la tarjeta).
            local sq = CARD.sq * bt3.setting("team_portrait") / 100
            local cym = (CARD.py0 + CARD.py1) / 2
            local cxm = xb + CARD.w / 2 + CARD.lean * (CARD.base - cym)
            local pa, pb = v.X(cxm - sq / 2), v.X(cxm + sq / 2)
            local y = CARD.py0
            while y < CARD.py1 - 1e-6 do
                local yb = min(y + CARD.strip, CARD.py1)
                local sh = CARD.lean * (CARD.base - (y + yb) / 2)
                local a, b = v.X(xb + sh), v.X(xb + CARD.w + sh)
                -- las franjas se solapan 4 px hacia abajo: así no queda ninguna línea entre ellas
                local yo = min(yb + 4, CARD.py1)
                hud.clip(min(a, b), v.Y(y), abs(b - a), (yo - y) * K)
                -- mitad superior del render (el retrato mide el doble de alto que de ancho): cabeza y torso
                hud.portrait(side, min(pa, pb), v.Y(cym - sq / 2), sq * K, sq * K, {
                    member = i, u0 = 0, v0 = 0, u1 = 1, v1 = 0.5, band = dead and "grey" or "colour",
                    tint = rgba(255, 255, 255, 1),
                })
                hud.unclip()
                y = yb
            end
            if dead then poly(hud, v, box, rgba(0, 0, 0, 0.5)) end
        end
        -- barra de vida del miembro
        slant(hud, v, xb, xb + CARD.w, CARD.hy0, CARD.hy1, CARD.base, CARD.lean, rgba(6, 24, 20, present and 1 or 0.4))
        if present and hp > 0 then
            local c = HPCOL[hp_kind(min(7, (hp + 9999) // 10000))]
            slant(hud, v, xb, xb + CARD.w * clamp01(hp / hpMax), CARD.hy0, CARD.hy1, CARD.base, CARD.lean,
                  rgba(c[1][1], c[1][2], c[1][3], 1), rgba(c[3][1], c[3][2], c[3][3], 1))
        end
        local bc
        if i == (f.active or 1) then
            local k = 0.8 + 0.2 * sin(now * 6)
            bc = rgba(110 * k + 30, 230 * k + 20, 255, 1)
        elseif i == f.next and present and not dead then bc = rgba(255, 220, 70, 1)
        elseif dead then bc = rgba(90, 96, 110, 0.9)
        else bc = rgba(150, 168, 190, present and 0.9 or 0.4) end
        local act = i == (f.active or 1) or i == f.next
        path(hud, v, box, bc, act and 6 or 4, true)
        path(hud, v, slant_pts(xb, xb + CARD.w, CARD.hy0, CARD.hy1, CARD.base, CARD.lean), rgba(6, 12, 20, 1), 3, true)
    end
end

-- ------------------------------------------------------------------------------------------------- emblema central
-- distancia de la línea base al centro del círculo, en fracción del tamaño del texto: las cifras miden ~0.6 del tamaño y la
-- fuente del juego (Barge Black) apoya su línea base algo más abajo de lo que el HUD calcula, así que queda en ~0.26
local DIGIT_HALF = 0.26

-- Anillo del emblema (como en Infinite World): 24 piezas que forman un círculo. Duran todo el combate: empiezan todas
-- iluminadas cuando el reloj se pone en marcha y se van apagando una tras otra, en sentido horario desde arriba, a medida
-- que baja el tiempo, hasta quedar todas apagadas al llegar a 0. Solo se mueven cuando el tiempo cambia (con el reloj
-- parado se quedan quietas). Sin límite de tiempo (el infinito) están siempre iluminadas.
local RING = { n = 24 }
local emb = { total = nil }
-- progreso del combate 0..1 (0 = recién empezado, 1 = tiempo agotado)
local function ring_progress(showTime, clock, val)
    if not showTime or not clock then emb.total = nil; return 0 end
    if not emb.total or val > emb.total then emb.total = val end   -- el tiempo total es el valor con el que arrancó el reloj
    if emb.total <= 0 then return 0 end
    return clamp01(1 - val / emb.total)
end

local function draw_emblem(hud, game, now)
    local cx, cy = hud.w / 2, TOP + 19 * S
    local function R(r) return r * S end
    local t = game.timer
    local showTime = bt3.setting("timer") and t and t.value >= 0
    local val = showTime and min(999, max(0, t.value)) or 0
    local prog = ring_progress(showTime, t and t.clock, val)

    hud.disc(cx, cy, R(17.8), rgba(24, 40, 110, 1))
    hud.disc(cx, cy, R(17.0), rgba(164, 188, 230, 1))
    for i = 0, RING.n - 1 do -- el anillo de piezas azules
        local a = i * 2 * pi / RING.n
        local a0, a1 = a - 0.1, a + 0.1
        local k = (i - 18) % RING.n                       -- 0 = la pieza de arriba, luego en sentido horario
        local off = k / RING.n                            -- progreso en el que empieza a apagarse
        local lit = 1 - clamp01((prog - off) * RING.n)    -- 1 encendida, 0 apagada (se apaga durante su tramo)
        lit = lit * lit * (3 - 2 * lit)                   -- suave
        local x0, y0, x1, y1 = cx + cos(a0) * R(15.4), cy + sin(a0) * R(15.4), cx + cos(a1) * R(15.4), cy + sin(a1) * R(15.4)
        hud.line(x0, y0, x1, y1, rgba(lerp(34, 70, lit), lerp(58, 150, lit), lerp(130, 235, lit), 1), R(3.0))
        if lit > 0.01 then -- la luz: núcleo cian más fino encima de la pieza
            hud.line(x0, y0, x1, y1, rgba(120, 250, 255, lit), R(1.9))
        end
    end
    hud.disc(cx, cy, R(12.9), rgba(32, 48, 120, 1))
    hud.disc(cx, cy, R(12.2), rgba(150, 172, 214, 1))
    hud.disc(cx, cy, R(11.4), rgba(112, 134, 186, 1))

    if not showTime then
        -- sin límite de tiempo: el infinito
        local ly = cy + R(0.8)
        local dx = R(5.1)
        hud.disc(cx - dx, ly, R(6.6), rgba(0, 8, 20, 1))
        hud.disc(cx + dx, ly, R(6.6), rgba(0, 8, 20, 1))
        hud.disc(cx - dx, ly, R(5.6), rgba(78, 191, 223, 1))
        hud.disc(cx + dx, ly, R(5.6), rgba(78, 191, 223, 1))
        hud.disc(cx - dx - R(1.1), ly - R(1.5), R(3.0), rgba(106, 247, 255, 1))
        hud.disc(cx + dx - R(1.1), ly - R(1.5), R(3.0), rgba(106, 247, 255, 1))
        hud.disc(cx - R(4.3), ly + R(0.1), R(0.9), rgba(0, 8, 20, 1))
        hud.disc(cx + R(4.3), ly + R(0.1), R(0.9), rgba(0, 8, 20, 1))
    else
        local n = floor(val)
        local low = t.clock and n <= 10
        local pulse = low and (0.75 + 0.25 * sin(now * 9)) or 1
        local colour = low and rgba(255, 150, 130, pulse) or rgba(106, 247, 255, 1)
        -- Centrado en el círculo: el tamaño se elige por el número de cifras (así el texto no se encoge solo y su altura es
        -- conocida) y la línea base se pone a medio alto de las cifras bajo el centro. Las cifras miden ~0.6 del tamaño.
        local size = n >= 100 and 12 or 15
        hud.text(cx, cy + R(size * DIGIT_HALF + bt3.setting("timer_y") * 0.25), string.format("%d", n), colour, R(size), "center", {
            baseline = true, font = "game", fit = R(21),
            outline = rgba(0, 10, 30, 1), outline_size = R(1.2),
        })
    end
end

-- ------------------------------------------------------------------------------------------------- animación
local anim = { {}, {} }
local enterAt, wasOn = 0, false

local function track(an, f, hp, now)
    local dt = an.at and (now - an.at) or 0
    dt = dt < 0 and 0 or dt > 0.1 and 0.1 or dt
    an.at = now
    local ki = f.ki or 0
    local key = ((f.active or 1) << 16) | ((f.chara or 0) + 1)
    if key ~= an.key then
        an.key, an.trail, an.lastHp, an.blast, an.expAt, an.boomed = key, hp, hp, f.blast or 0, nil, nil
        an.kiTrail, an.lastKi = ki, ki
    end
    if hp < an.lastHp then an.hitAt = now end
    -- la vida llega a 0: la barra explota (se guarda lo que quedaba del rastro rojo)
    if hp <= 0 and an.lastHp > 0 and not an.expAt then
        an.expAt, an.expTrail = now, clamp01(an.trail / 10000)
    end
    if hp > 0 then an.expAt, an.boomed = nil, nil end
    an.lastHp = hp
    if hp < an.trail - 0.5 then
        if now - (an.hitAt or -10) > 0.45 then -- tras un momento, el daño recorre hasta la vida actual
            an.trail = max(an.trail - max(2500, (an.trail - hp) * 3) * dt, hp)
        end
    else
        an.trail = hp
    end
    -- ki gastado: queda en rojo y luego baja hasta el ki actual (mientras siga gastándose, se mantiene)
    if ki < an.lastKi then an.kiAt = now end
    an.lastKi = ki
    if ki < an.kiTrail - 0.5 then
        if now - (an.kiAt or -10) > 0.5 then
            an.kiTrail = max(an.kiTrail - max(12000, (an.kiTrail - ki) * 3) * dt, ki)
        end
    else
        an.kiTrail = ki
    end
    an.blast = an.blast + ((f.blast or 0) - an.blast) * clamp01(dt * 10)
end

-- ------------------------------------------------------------------------------------------------- explosión del marco
-- Cuando acaba la explosión de la barra:
--   1) TEMBLOR (0,45 s antes): el marco vibra cada vez más fuerte, echa rayos y se pone al rojo vivo;
--   2) DETONACIÓN desde el centro del marco: destello cegador, tres ondas expansivas, rayos de luz, bolas de fuego y humo;
--   3) METRALLA: el marco, el cristal, el fondo, el acople, las barras de ki, las reservas y las tarjetas se rompen en
--      fragmentos que salen despedidos del centro hacia fuera (los más cercanos, antes y más rápido), girando en el aire,
--      ennegreciéndose, con estela de brasas; el retrato se corta en tiras que vuelan; chispas, ascuas y humo lo rematan.
-- Las imágenes no se pueden rotar con hud.image: las teselas "dan vueltas" achicándose y volteándose (como una moneda).
local FRAME_AT, FRAME_LIFE, BUILD = 1.25, 2.3, 0.45
local GC, GR = 24, 8
local TW, TH = CW / GC, CH / GR
local EP = { x = 760, y = 330 }
local GRAV, DLIFE = 2300, 1.7
-- teselas con contenido de cada capa (columna * 100 + fila)
local OCC = {
    fondo = { 4, 5, 102, 103, 104, 105, 106, 201, 202, 203, 204, 205, 206, 301, 302, 303, 304, 305, 401, 402, 403, 404, 405, 501, 502, 503, 504, 505, 601, 602, 603, 604, 701, 702, 703 },
    ventana = { 3, 4, 5, 102, 103, 104, 105, 201, 202, 203, 204, 205, 301, 302, 303, 304, 305, 401, 402, 403, 404, 405, 501, 502, 503, 504, 505, 601, 602, 603, 604, 701 },
    marco = { 4, 5, 6, 104, 105, 106, 205, 206, 305, 306, 404, 405, 406, 503, 504, 505, 506, 601, 602, 603, 604, 605, 606, 701, 702, 703, 704, 705, 706, 801, 802, 803, 804, 805, 901, 902, 903, 904, 905, 1001, 1002, 1003, 1004, 1005, 1101, 1102, 1103, 1104, 1105, 1201, 1202, 1203, 1204, 1205, 1301, 1302, 1303, 1304, 1305, 1401, 1402, 1403, 1404, 1405, 1501, 1502, 1503, 1504, 1601, 1602, 1603, 1701, 1702, 1703, 1800, 1801, 1802, 1803, 1900, 1901, 1902, 1903, 2000, 2001, 2002, 2003, 2100, 2101, 2102, 2103, 2200, 2201, 2202, 2203, 2300, 2301, 2302, 2303 },
    tag = { 1404, 1405, 1504, 1505, 1603, 1604, 1605, 1702, 1703, 1704, 1705, 1802, 1803, 1804, 1805, 1902, 1903, 1904, 1905, 2002, 2003, 2004, 2005, 2102, 2103, 2104, 2105, 2202, 2203, 2204, 2205, 2302, 2303 },
}

local function fly(cx, cy, seed, tf)
    local rx, ry = (cx - EP.x) * 0.8, (cy - EP.y) * 1.25
    local d = math.sqrt(rx * rx + ry * ry)
    local s = tf - d / 2600 * 0.3
    if s <= 0 then return 0, 0, 0, 0, 1 end
    if s >= DLIFE then return nil end
    local dd = max(d, 80)
    local sp = (650 + rnd(seed) * 950) * (1.25 - 0.6 * clamp01(d / 1700))
    local vx = rx / dd * sp + (rnd(seed + 1) - 0.5) * 320
    local vy = ry / dd * sp * 0.7 - (300 + rnd(seed + 2) * 650)
    local k = s / DLIFE
    return s, vx * s, vy * s + 0.5 * GRAV * s * s, k, k > 0.55 and 1 - (k - 0.55) / 0.45 or 1
end

-- fragmento poligonal que gira (rgb = color base; se ennegrece al volar)
local function shard(hud, v, pts, rgb, seed, tf)
    local n = #pts // 2
    local cx, cy = 0, 0
    for i = 1, n do cx, cy = cx + pts[2 * i - 1] / n, cy + pts[2 * i] / n end
    local s, dx, dy, k, fade = fly(cx, cy, seed, tf)
    if not s then return end
    local ang = s > 0 and (rnd(seed + 7) - 0.5) * 22 * s or 0
    local ca, sa = cos(ang), sin(ang)
    local q = {}
    for i = 1, n do
        local rx, ry = pts[2 * i - 1] - cx, pts[2 * i] - cy
        q[i] = { v.X(cx + dx + rx * ca - ry * sa), v.Y(cy + dy + rx * sa + ry * ca) }
    end
    local ch = lerp(1, 0.4, min(1, k * 1.5))
    hud.poly(q, rgba(rgb[1] * ch, rgb[2] * ch, rgb[3] * ch, fade))
    hud.path(q, rgba(6, 12, 22, fade), 7 * K, true)
    if s > 0 and k < 0.5 and seed % 3 == 0 then
        hud.glow(v.X(cx + dx), v.Y(cy + dy), 55 * K, rgba(255, 150, 40, 0.35 * (1 - k * 2)), rgba(255, 80, 10, 0.1 * (1 - k * 2)))
    end
end

local SMOKE_AT = { { 250, 430 }, { 700, 200 }, { 1000, 430 }, { 1350, 260 }, { 1700, 150 }, { 1950, 230 } }
local FIRE_AT = { { 250, 420 }, { 600, 200 }, { 900, 430 }, { 1300, 250 }, { 1650, 150 }, { 1900, 210 }, { 1100, 350 }, { 1500, 420 } }

local function draw_frame_explosion(hud, v, right, side, f, an, tf, team, now)
    local EX, EY = v.X(EP.x), v.Y(EP.y)
    local order = team and { "fondo", "ventana", "tag", "marco" } or { "fondo", "ventana", "marco" }

    -- 1) retrato en tiras que salen volando
    if bt3.setting("portraits") then
        local zoom = bt3.setting("portrait_zoom") / 100
        local px, py = bt3.setting("portrait_x"), bt3.setting("portrait_y")
        for i = 1, #WIN do
            local w = WIN[i]
            local s, dx, dy, k, fade = fly((w[2] + w[3]) / 2, w[1] + WIN_H / 2, 900 + i, tf)
            if s then
                local a, b = v.X(w[2] + dx), v.X(w[3] + dx)
                local ch = lerp(1, 0.35, min(1, k * 1.5))
                hud.portrait(side, v.X(365 + px + dx), v.Y(312 + py + dy), 500 * K * zoom, 0, {
                    face = true, flip = v.right, band = "grey", tint = rgba(255 * ch, 255 * ch, 255 * ch, fade),
                    window = { x0 = min(a, b), y0 = v.Y(w[1] + dy), x1 = max(a, b), y1 = v.Y(w[1] + WIN_H + dy) },
                })
            end
        end
    end

    -- 2) capas de imagen en teselas que dan vueltas
    for _, key in ipairs(order) do
        if IMG[key] then
            for _, code in ipairs(OCC[key]) do
                local c, r = code // 100, code % 100
                local cx, cy = (c + 0.5) * TW, (r + 0.5) * TH
                local seed = c * 17 + r * 53 + #key
                local s, dx, dy, k, fade = fly(cx, cy, seed, tf)
                if s then
                    local sx, sy, pad = 1, 1, 0.25
                    if s > 0 then
                        sx = cos(s * (4 + rnd(seed + 3) * 10) + rnd(seed + 4) * 6.28)
                        sy = 0.55 + 0.45 * cos(s * (3 + rnd(seed + 5) * 7) + rnd(seed + 6) * 6.28)
                        pad = 0
                    end
                    local w, h = TW * K * max(abs(sx), 0.08) + pad, TH * K * max(sy, 0.1) + pad
                    local X, Y = v.X(cx + dx), v.Y(cy + dy)
                    local ch = min(1, k * 1.6)
                    hud.image(IMG[key], X - w / 2, Y - h / 2, w, h, {
                        u0 = c / GC, u1 = (c + 1) / GC, v0 = r / GR, v1 = (r + 1) / GR,
                        flip = (v.right and true or false) ~= (sx < 0),
                        tint = rgba(255 * lerp(1, 0.42, ch), 255 * lerp(1, 0.3, ch), 255 * lerp(1, 0.26, ch), fade),
                    })
                    if s > 0 and k < 0.55 and seed % 4 == 0 then -- estela de brasa
                        hud.glow(X, Y, 70 * K, rgba(255, 140, 40, 0.38 * (1 - k / 0.55)), rgba(255, 80, 10, 0.12 * (1 - k / 0.55)))
                    end
                end
            end
        end
    end

    -- 3) piezas poligonales: barras de ki, reservas y tarjetas del equipo
    local kiMax = (f.ki_max or 0) > 0 and f.ki_max or 100000
    local yAll = f.powered_up and 5 or clamp01((f.ki or 0) / kiMax) * 5
    local bAll = clamp01((f.max_power or 0) / 30000) * 5
    for i = 0, 9 do
        local c, blue = KI_CELL[i], i >= 5
        local lit = (blue and bAll or yAll) - (blue and i - 5 or i) > 0.5
        local rgb = lit and ((blue or f.powered_up) and { 110, 210, 255 } or { 255, 235, 60 }) or { 22, 32, 48 }
        shard(hud, v, slant_pts(c.x, c.x + c.w, KI.y0, c.y1, KI.y1, KI.lean), rgb, 300 + i * 7, tf)
    end
    for i = 0, CELL.n - 1 do
        local x = CELL.x0 + i * CELL.pitch
        shard(hud, v, { x, CELL.y0, x + CELL.w, CELL.y0, x + CELL.w, CELL.y1, x, CELL.y1 }, { 40, 58, 70 }, 400 + i * 5, tf)
    end
    if team then
        for i = 1, min(f.count or 1, 5) do
            local xb = CARD.x0 + (i - 1) * CARD.pitch
            shard(hud, v, slant_pts(xb, xb + CARD.w, CARD.py0, CARD.hy1, CARD.base, CARD.lean), { 16, 26, 46 }, 500 + i * 9, tf)
        end
    end

    -- 4) destello, ondas expansivas y rayos desde el centro
    if tf < 0.5 then
        local k = 1 - tf / 0.5
        hud.glow(EX, EY, (800 + 900 * (tf / 0.5)) * K, rgba(255, 255, 240, 0.95 * k), rgba(255, 200, 120, 0.55 * k))
        hud.glow(EX, EY, 420 * K, rgba(255, 255, 255, 1 * k * k), rgba(255, 220, 140, 0.8 * k * k))
    end
    for i = 0, 2 do
        local s = tf - i * 0.07
        if s > 0 and s < 0.75 then
            local k = s / 0.75
            hud.circle(EX, EY, (120 + 1600 * k) * K, rgba(255, 225, 160, 1 - k), (34 - 26 * k) * K)
        end
    end
    if tf < 0.4 then
        local k = tf / 0.4
        for i = 0, 15 do
            local a = i * pi / 8 + rnd(i + 3) * 0.2
            local r0, r1 = (80 + 500 * k) * K, (250 + 1700 * k) * K
            hud.line(EX + cos(a) * r0, EY + sin(a) * r0, EX + cos(a) * r1, EY + sin(a) * r1,
                     rgba(255, 245 - 70 * k, 210 - 120 * k, 1 - k), (24 - 16 * k) * K)
        end
    end

    -- 5) bolas de fuego a lo largo del marco y humo que sube
    for i, p in ipairs(FIRE_AT) do
        local s = tf - 0.04 - i * 0.045
        if s > 0 and s < 0.7 then
            local k = s / 0.7
            hud.glow(v.X(p[1]), v.Y(p[2]), (140 + 420 * k) * K, rgba(255, 240, 175, 0.9 * (1 - k)), rgba(255, 105, 20, 0.5 * (1 - k)))
        end
    end
    for i, p in ipairs(SMOKE_AT) do
        local s = tf - 0.15 - i * 0.05
        if s > 0 and s < 1.9 then
            local k = s / 1.9
            hud.glow(v.X(p[1] + (rnd(i) - 0.5) * 200 * k), v.Y(p[2] - 480 * k), (170 + 330 * k) * K,
                     rgba(36, 30, 30, 0.42 * (1 - k)), rgba(18, 14, 14, 0.16 * (1 - k)))
        end
    end

    -- 6) chispas con estela y ascuas que caen
    for i = 0, 109 do
        local life = 0.5 + rnd(i + 900) * 0.95
        if tf < life then
            local a = rnd(i + 901) * 2 * pi
            local sp = 500 + rnd(i + 902) * 1700
            local vx, vy = cos(a) * sp, sin(a) * sp - 250
            local px, py = EP.x + vx * tf, EP.y + vy * tf + 0.5 * 1600 * tf * tf
            local qx, qy = px - vx * 0.045, py - (vy + 1600 * tf) * 0.045
            local k = tf / life
            hud.line(v.X(qx), v.Y(qy), v.X(px), v.Y(py), rgba(255, lerp(250, 70, k), lerp(200, 20, k), 1 - k * k), (16 - 10 * k) * K)
        end
    end
    for i = 0, 49 do
        local s = tf - rnd(i + 1200) * 0.4
        local life = 1.0 + rnd(i + 1201) * 0.9
        if s > 0 and s < life then
            local k = s / life
            local x0, y0 = 100 + rnd(i + 1202) * 2000, 100 + rnd(i + 1203) * 500
            local x = x0 + (rnd(i + 1204) - 0.5) * 300 * s
            local y = y0 - 260 * s + 520 * s * s
            hud.disc(v.X(x), v.Y(y), (6 + 7 * rnd(i + 1205)) * K * (1 - 0.6 * k), rgba(255, lerp(190, 60, k), lerp(80, 10, k), 1 - k))
        end
    end
end

-- ------------------------------------------------------------------------------------------------- contador de golpes
-- Recreación del de Infinite World (medido sobre las capturas de referencia; K = unidades del HUD por px de captura).
--   - contador: "N ¡GOLPES!" con el número grande naranja, "DAÑO" con las cifras separadas y, debajo, el mensaje de
--     evento (¡PRIMER ATAQUE!, contraataque...) en un marco que se desliza desde el borde de la pantalla.
local HK = 0.3865
local COMBO = { w = 190, x = 7, y = 151.5 }
local MSG_LABEL = { [0] = "combo-counter/0/0", "combo-max-power/0/0", "combo-lock-on/0/0", "combo-first-attack/0/0", "combo-boost/0/0" }
local MSG_ES = { [0] = "¡CONTRAATAQUE!", "¡PODER MÁXIMO!", "FIJAR OBJETIVO", "¡PRIMER ATAQUE!", "¡IMPULSO!" }
local MSG_EN = { [0] = "COUNTER!", "MAX POWER!", "LOCK ON", "FIRST ATTACK!", "BOOST!" }
local function ftext(hud, x, y, str, top, bot, line, size, align, fit, extra, font)
    local o = { font = font or "game", bottom = bot, outline = line, outline_size = size * 0.09, lean = 0.16, baseline = true, fit = fit }
    if extra then for k, v in pairs(extra) do o[k] = v end end
    hud.text(x, y, str, top, size, align or "left", o)
end

local function shown_damage(an, now)
    local t = an.dmgFor and an.dmgFor > 0 and clamp01((now - an.dmgAt) / an.dmgFor) or 1
    return (an.dmgFrom or 0) + ((an.dmgTo or 0) - (an.dmgFrom or 0)) * t
end

local function hits_word()
    if bt3.locale() == "es" then return "¡GOLPES!" end
    local w = (bt3.label("combo-hits/0/0") or "Hits!"):upper()
    return w:sub(-1) == "!" and w or w .. "!"
end

local function draw_combo_iw(hud, right, f, an, now)
    local u = hud.h / 448
    if f.hit_seq ~= an.hitSeq then
        an.hitSeq = f.hit_seq
        local h = f.hud_hits or 0
        if h >= 2 then
            if not an.comboOn then an.comboAt = now end
            an.comboOn, an.hits, an.popAt = true, h, now
        elseif an.comboOn then
            an.comboOn, an.comboOutAt = false, now
        end
    end
    local hd = f.hud_damage or -1
    if hd >= 0 and hd ~= an.dmgTo then
        local shown = shown_damage(an, now)
        an.dmgFrom = (an.comboOn and hd > (an.dmgTo or 0)) and shown or 0 -- (como el juego: un combo nuevo cuenta desde 0)
        an.dmgTo, an.dmgAt = hd, now
        local diff = an.dmgTo - an.dmgFrom
        an.dmgFor = diff > 6000 and min(1.5, diff / 9500) or 0.6
    end
    if f.message_seq ~= an.msgSeq then
        if an.msgSeq ~= nil then
            an.msg = (f.message and f.message >= 0 and f.message < 5) and f.message or 0
            an.msgAt = now
        end
        an.msgSeq = f.message_seq
    end
    local inK = an.comboOn and clamp01((now - (an.comboAt or now)) / 0.15) or 1 - clamp01((now - (an.comboOutAt or -10)) / 0.25)
    local msgT = now - (an.msgAt or -10)
    local msgOn = an.msgAt ~= nil and msgT < 1.4
    if inK <= 0 and not msgOn then return end

    local sx, sy = bt3.setting("combo_x"), bt3.setting("combo_y")
    local W = hud.w / u
    local oy = COMBO.y + sy
    local dir = right and 1 or -1
    local keep = alphaAll
    -- Lado izquierdo: [número][texto] pegado al borde izquierdo. Lado derecho: el espejo, [texto][número] pegado al
    -- borde derecho (el texto se lee normal: primero "DAÑO" y luego la cifra).
    local edge = right and (W - COMBO.x - sx) or (COMBO.x + sx)
    local function X(d) return (right and edge - d or edge + d) * u end -- d: distancia al borde propio
    local al = right and "right" or "left"
    local gap = 2.5 * u

    if inK > 0 then
        alphaAll = keep * inK
        local sl = (1 - inK) * 40 -- entra desde su borde
        local pop = 1 + 0.22 * (1 - clamp01((now - (an.popAt or 0)) / 0.18))
        local hits = tostring(min(999, an.hits or 0))
        local yH = (oy + 21.3) * u
        local nTop, nBot, nLine = rgba(255, 236, 130, 1), rgba(255, 140, 18, 1), rgba(86, 34, 0, 1)
        local wTop, wBot, wLine = rgba(236, 246, 255, 1), rgba(104, 156, 236, 1), rgba(10, 18, 70, 1)
        if right then
            ftext(hud, X(24.3 - sl), yH, hits, nTop, nBot, nLine, 27 * u * pop, "right")
            ftext(hud, gap, yH, hits_word(), wTop, wBot, wLine, 19.5 * u, "right", nil, { before = true })
        else
            ftext(hud, X(24.3 - sl), yH, hits, nTop, nBot, nLine, 27 * u * pop, "left")
            ftext(hud, gap, yH, hits_word(), wTop, wBot, wLine, 19.5 * u, "left", nil, { after = true })
        end
        if (an.dmgTo or 0) > 0 then
            local dmg = tostring(min(99999, floor(shown_damage(an, now) + 0.5)))
            local spaced = dmg:gsub("%d", "%0 "):sub(1, -2) -- cifras sueltas y separadas, como en la captura
            local yD = (oy + 41.7) * u
            local loc = bt3.locale()
            local word = (loc == "es" or loc == "pt") and "DAÑO" or "DAMAGE"
            local dTop, dBot, dLine = rgba(255, 204, 84, 1), rgba(238, 108, 14, 1), rgba(82, 30, 0, 1)
            local kTop, kBot, kLine = rgba(206, 255, 250, 1), rgba(86, 206, 198, 1), rgba(0, 40, 50, 1)
            if right then
                ftext(hud, X(25.5 - sl), yD, spaced, dTop, dBot, dLine, 22 * u, "right")
                ftext(hud, gap, yD, word, kTop, kBot, kLine, 20 * u, "right", nil, { before = true })
            else
                ftext(hud, X(25.5 - sl), yD, spaced, dTop, dBot, dLine, 22 * u, "left")
                ftext(hud, gap, yD, word, kTop, kBot, kLine, 20 * u, "left", nil, { after = true })
            end
        end
    end
    if msgOn then -- mensaje de evento: entra en 0.1 s, se mantiene y sale en 0.1 s
        local a = msgT < 0.1 and msgT / 0.1 or msgT > 1.3 and (1.4 - msgT) / 0.1 or 1
        alphaAll = keep * clamp01(a)
        local sl = (1 - clamp01(msgT / 0.1)) * 30
        local k = an.msg or 0
        local loc = bt3.locale()
        local msg = (loc == "es" and MSG_ES[k]) or (bt3.label(MSG_LABEL[k]) or MSG_EN[k]):upper()
        ftext(hud, X(15.8 - sl), (oy + 68.8) * u, msg, rgba(240, 246, 255, 1), rgba(118, 160, 236, 1),
              rgba(8, 16, 60, 1), 21 * u, al, COMBO.w * u)
    end
    alphaAll = keep
end

local function draw_side(hud, side, right, f, an, now)
    local v = view(hud, right)
    local hpMax = (f.hp_max or 0) > 0 and f.hp_max or 10000
    local hp = min(max(f.hp or 0, 0), hpMax)
    -- prueba: cada 7 s simula la muerte (explosión de la barra y del marco) y luego vuelve todo a la normalidad
    if bt3.setting("boom_test") and now % 7 < 4.4 then hp = 0 end
    track(an, f, hp, now)

    local tf = (hp <= 0 and an.expAt) and (now - an.expAt - FRAME_AT) or nil
    if tf and tf >= 0 then
        if not an.boomed then
            an.boomed = true
            if bt3.setting("boom") and bt3.audio then
                bt3.audio("boom" .. side, "explosion.wav", false, bt3.setting("boom_vol") / 100)
            end
        end
        if tf < FRAME_LIFE then draw_frame_explosion(hud, v, right, side, f, an, tf, has_team(f), now) end
        return
    end
    -- temblor previo: todo el marco vibra cada vez más fuerte antes de reventar
    local bu = (tf and tf > -BUILD) and (tf + BUILD) / BUILD or nil
    if bu then
        local A = 3 + 24 * bu * bu
        local sd = floor(now * 50)
        local jx, jy = (rnd(sd) - 0.5) * 2 * A, (rnd(sd + 1) - 0.5) * 2 * A
        local v0 = v
        v = { right = right, X = function(x) return v0.X(x + jx) end, Y = function(y) return v0.Y(y + jy) end }
    end

    draw_portrait(hud, v, side, f, an, now)
    layer(hud, v, "ventana")
    local team = has_team(f)
    if team then
        draw_tag_bar(hud, v, f, now) -- la barra se ve por la ventana del acople
        layer(hud, v, "tag")
    end
    layer(hud, v, "marco")
    local left = draw_health(hud, v, an, hp, now)
    draw_cells(hud, v, left)
    draw_ki(hud, v, an, f, now)
    if bt3.setting("blast") then draw_blast(hud, v, an.blast, f.blast_max or 0, now) end
    if bt3.setting("lightning") then
        local kiMax = (f.ki_max or 0) > 0 and f.ki_max or 100000
        local full = (f.ki or 0) >= kiMax - 1
        if f.powered_up or (full and f.charging and (f.max_power or 0) > 0) then draw_lightning(hud, v, now, true, true) end
    end
    if bt3.setting("extras") then draw_status(hud, v, f) end
    if team then draw_team_cards(hud, v, side, f, now) end
    if bu then
        hud.glow(v.X(EP.x), v.Y(EP.y), (300 + 800 * bu) * K, rgba(255, 150 + 70 * bu, 60, 0.10 + 0.30 * bu), rgba(255, 90, 20, 0.05 + 0.15 * bu))
        draw_lightning(hud, v, now, false, true)
        if rnd(floor(now * 30)) < 0.35 * bu then
            hud.glow(v.X(EP.x), v.Y(EP.y), 900 * K, rgba(255, 255, 255, 0.35), rgba(255, 220, 160, 0.15))
        end
    end
end

return {
    name = "Hud Infinite World",
    version = "4.2.2",
    author = "Dragon LR",
    description = "HUD de Dragon Ball Z: Infinite World con marco en imágenes: retrato tras el cristal, barra de vida, "
        .. "10 barras de ki, 7 indicadores de reserva, blast, emblema central y contador de golpes.",
    settings = {
        { id = "opacity", label = "Opacidad", type = "slider", min = 30, max = 100, step = 5, default = 100 },
        { id = "size", label = "Tamaño del HUD", type = "slider", min = 60, max = 105, step = 1, default = 100,
          tip = "100: el extremo de la barra llega junto al reloj. Menos: el HUD se hace más pequeño." },
        { id = "top", label = "Margen superior", type = "slider", min = 0, max = 30, step = 1, default = 8 },
        { id = "timer_y", label = "Reloj: ajuste vertical", type = "slider", min = -8, max = 8, step = 1, default = 0,
          tip = "Mueve el número del reloj dentro del círculo, por si en tu fuente queda alto o bajo (cada punto = 0.25 unidades). Positivo: hacia abajo." },
        { id = "timer", label = "Tiempo en el emblema", type = "toggle", default = true,
          tip = "Apagado: el emblema muestra siempre el infinito y el temporizador del juego se queda como está." },
        { id = "portraits", label = "Mostrar retratos", type = "toggle", default = true },
        { id = "portrait_zoom", label = "Tamaño del retrato", type = "slider", min = 60, max = 150, step = 5, default = 100 },
        { id = "portrait_x", label = "Retrato: horizontal", type = "slider", min = -150, max = 150, step = 5, default = 0,
          tip = "Positivo: hacia el centro de la pantalla." },
        { id = "portrait_y", label = "Retrato: vertical", type = "slider", min = -150, max = 150, step = 5, default = 0 },
        { id = "team_portrait", label = "Equipo: tamaño del retrato", type = "slider", min = 50, max = 130, step = 5, default = 100,
          tip = "Cuánto del render se ve en cada tarjeta del equipo (se muestra la mitad superior; 100 llena la tarjeta a lo alto)." },
        { id = "blast", label = "Barra de blast en la curva", type = "toggle", default = true },
        { id = "drain", label = "La vida se vacía", type = "choice",
          choices = { "Desde el centro", "Desde el retrato" }, default = 1 },
        { id = "trail", label = "Rastro del daño recibido", type = "toggle", default = true },
        { id = "boom", label = "Sonido de explosión del marco", type = "toggle", default = true,
          tip = "Reproduce explosion.wav (de la carpeta del mod) cuando explota el marco al quedar sin vida." },
        { id = "boom_test", label = "Probar explosión (barra y marco)", type = "toggle", default = false,
          tip = "Simula tu muerte cada 7 segundos para ver la explosión completa sin tener que morir. Apágalo para jugar." },
        { id = "boom_vol", label = "Volumen de la explosión", type = "slider", min = 0, max = 100, step = 5, default = 80 },
        { id = "lightning", label = "Rayos con el ki azul", type = "toggle", default = true,
          tip = "El marco metálico echa rayos azules mientras cargas el poder máximo y se quedan hasta que acaba el estado azul." },
        { id = "combo", label = "Contador de golpes de Infinite World", type = "toggle", default = true,
          tip = "Golpes, daño y mensajes de evento (¡PRIMER ATAQUE!...) como en Infinite World. Apagado: se queda el del juego." },
        { id = "combo_x", label = "Contador: horizontal", type = "slider", min = -120, max = 240, step = 1, default = 0,
          tip = "Positivo: hacia el centro de la pantalla; negativo: hacia el borde." },
        { id = "combo_y", label = "Contador: vertical", type = "slider", min = -150, max = 250, step = 1, default = 0,
          tip = "Positivo: hacia abajo; negativo: hacia arriba." },
        { id = "extras", label = "Modificadores de estado", type = "toggle", default = true,
          tip = "Ataque, velocidad, defensa y ki (A, S, D, K) bajo la placa derecha: flecha verde si suben, roja si bajan." },
        { id = "team", label = "Equipo (Tag / 5VS5)", type = "toggle", default = true,
          tip = "En los modos por equipos: los retratos y la vida de los miembros van en la bandeja metálica inferior; el medidor de carga Tag se muestra separado, en la franja superior junto a las barras de ki." },
        { id = "team", label = "Equipo (Tag / 5VS5)", type = "toggle", default = true,
          tip = "En los modos por equipos: el acople con los 5 miembros, su vida y la barra de Tag con su rótulo." },
    },

    on_hud = function(hud, game)
        local now = game.time
        local on = game.battle and game.hud_shown
        if on and not wasOn then
            enterAt = now
            anim = { {}, {} }
            emb.total = nil
        end
        wasOn = on
        if not on then return end

        load_images()
        S = hud.h / 281
        TOP = bt3.setting("top")
        -- el HUD crece (proporcionalmente, no solo en largo) hasta que el extremo de la barra queda a ~4 unidades del reloj
        local fit = hud.w / 2 - 17.8 * S - 4 - MARGIN
        K = fit * bt3.setting("size") / 100 / 2148
        alphaAll = clamp01((now - enterAt) / 0.2) * bt3.setting("opacity") / 100
        -- si falta una imagen se avisa y se dejan los medidores del juego
        if not (IMG.fondo and IMG.ventana and IMG.marco and IMG.tag) then
            hud.text(8, 40, "Infinite World HUD - " .. tostring(IMG_ERR), rgba(255, 90, 80, 1), 12)
            return
        end

        hud.hide_game("gauges")
        if bt3.setting("team") then hud.hide_game("team") end -- la barra Tag del juego: la sustituye la del acople
        if bt3.setting("timer") then hud.hide_game("timer") end
        if bt3.setting("combo") then hud.hide_game("combo") end

        local swap = game.swapped and 1 or 0
        for place = 0, 1 do
            local side = (place ~ swap) + 1
            local f = game.fighters[side]
            if f then
                draw_side(hud, side, place == 1, f, anim[side], now)
                if bt3.setting("combo") then draw_combo_iw(hud, place == 1, f, anim[side], now) end
            end
        end
        draw_emblem(hud, game, now)
    end,
}
