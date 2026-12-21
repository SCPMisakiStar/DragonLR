-- Infinite World HUD (rework): el marco son tres PNG del mismo lienzo (2172 x 724) que encajan superpuestos.
-- Capas de atrás hacia delante:
--   iw_fondo.png   fondo azul de la ventana del personaje
--   retrato        recortado a la forma de la ventana (tabla WIN)
--   iw_ventana.png cristal semitransparente: queda POR ENCIMA del retrato
--   iw_marco.png   el marco metálico
-- y encima del marco: vida (marco rojo del concepto), 10 barras de ki (morado) y 7 indicadores de reserva (verdes).
-- Todas las coordenadas de este archivo están en píxeles del lienzo ORIGINAL (2172 x 724), así que se pueden medir
-- directamente sobre la imagen de concepto. El lado derecho es el espejo del izquierdo.

local sin, cos, floor, min, max, abs, pi = math.sin, math.cos, math.floor, math.min, math.max, math.abs, math.pi
local function clamp01(v) return v < 0 and 0 or v > 1 and 1 or v end
local function lerp(a, b, t) return a + (b - a) * t end

local CW, CH = 2172, 724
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
    for key, file in pairs({ fondo = "iw_fondo.png", ventana = "iw_ventana.png", marco = "iw_marco.png" }) do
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

local function draw_explosion(hud, v, an, now, fromPortrait)
    local t = now - an.expAt
    local cols, w = 18, (HP.x1 - HP.x0) / 18
    for c = 0, cols - 1 do
        local s = t - abs((c + 0.5) / cols - (fromPortrait and 0 or 1)) * 0.3
        for r = 0, 1 do
            local y0 = HP.y0 + r * (HP.y1 - HP.y0) / 2
            local y1 = y0 + (HP.y1 - HP.y0) / 2
            local x = HP.x0 + c * w
            local sd = c * 7 + r * 31 + 1
            if s <= 0 then
                slant(hud, v, x, x + w, y0, y1, HP.y1, HP.lean, rgba(70, 22, 22, 1))
            elseif s < 0.9 then
                local dx = (rnd(sd) - 0.5) * 900 * s
                local dy = -(200 + rnd(sd + 1) * 700) * s + 1900 * s * s
                slant(hud, v, x + dx, x + dx + w * 0.8, y0 + dy, y1 + dy, HP.y1 + dy, HP.lean,
                      rgba(255, 150 - 110 * s, 40, 1 - s / 0.9))
            end
        end
        if s > 0 and s < 0.2 then
            hud.glow(v.X(HP.x0 + (c + 0.5) * w), v.Y(224), 130 * K, rgba(255, 245, 200, 1 - s * 5), rgba(255, 140, 40, 0.4))
        end
    end
end

local function draw_health(hud, v, an, hp, now)
    local left = hp > 0 and min((hp + 9999) // 10000, 7) or 0
    local fromPortrait = bt3.setting("drain") == 1
    if hp <= 0 and an.expAt then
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
    local scale = bt3.setting("status_size") / 100
    for k, d in ipairs(STAT) do
        local st = f.status and f.status[d[1]] or 0
        local x, on = 1460 + (k - 1) * 95, st ~= 0
        poly(hud, v, slant_pts(x, x + 76, 335, 405, 405, 0.3), rgba(8, 16, 36, on and 0.9 or 0.5))
        path(hud, v, slant_pts(x, x + 76, 335, 405, 405, 0.3), rgba(d[3], d[4], d[5], on and 1 or 0.3), 7 * scale, true)
        hud.text(v.X(x + 48), v.Y(392), d[2], rgba(255, 255, 255, on and 1 or 0.45), 58 * K * scale, "center", { baseline = true, font = "ui" })
        if on then
            local y, dir = st > 0 and 350 or 390, st > 0 and -1 or 1
            poly(hud, v, { x + 80, y + 15 * dir, x + 98, y - 12 * dir, x + 62, y - 12 * dir },
                 st > 0 and rgba(92, 255, 122, 1) or rgba(255, 75, 58, 1))
        end
    end
end

-- Intersección horizontal de un polígono convexo a una altura dada.
local function scan_x(pts, y)
    local n, lo, hi = #pts // 2, 1e9, -1e9
    for i = 1, n do
        local j = i % n + 1
        local xa, ya, xb, yb = pts[2*i-1], pts[2*i], pts[2*j-1], pts[2*j]
        if ya == yb then
            if ya == y then lo, hi = min(lo, xa, xb), max(hi, xa, xb) end
        elseif (ya <= y and yb >= y) or (yb <= y and ya >= y) then
            local x = xa + (xb-xa)*(y-ya)/(yb-ya)
            lo, hi = min(lo,x), max(hi,x)
        end
    end
    return lo, hi
end

local ACC = {
    -- Coordenadas en el HUD (960x432): corresponden al marco verde y al rojo de la captura.
    -- Bandeja de personajes: x=350..580, y=113..156 en la imagen de referencia.
    x0 = 164, x1 = 272, x1b = 269, top = 53, yl = 73, yr = 71,
    -- Cinco retratos compactos, distribuidos horizontalmente con su barra de vida debajo.
    cx = 171, cy = 56, cs = 13, gap = 6.5,
    -- Barra Tag: x=590..732, y=81..112; conserva su tamaño y proporción.
    mx0 = 277, mx1 = 343, my0 = 38, my1 = 52, lean = 1.8,
}
local RELAY = { -- barra de relevo (cian) y su "listo"
    top = { 132, 236, 255 }, bot = { 38, 138, 255 }, fullTop = { 255, 250, 205 }, fullBot = { 255, 205, 60 },
}

local function acc_view(hud, right, x_setting, y_setting, size_setting)
    local sh, oy = bt3.setting(x_setting), bt3.setting(y_setting)
    local scale = size_setting and bt3.setting(size_setting) / 100 or 1
    local cx, cy = 250, 62
    return {
        scale = scale,
        X = function(x)
            x = cx + (x - cx) * scale + sh
            return right and (hud.w - x) or x
        end,
        Y = function(y) return cy + (y - cy) * scale + oy end,
    }
end

-- Escala también las dimensiones de los trazos y figuras; transformar solo X/Y
-- deja retratos, grosores, radios y textos con su tamaño original.
local function scaled_hud(hud, scale)
    if abs(scale - 1) < 0.001 then return hud end
    local h = {}
    h.fill = function(x, y, w, hh, colour, rounding)
        return hud.fill(x, y, w * scale, hh * scale, colour, rounding and rounding * scale)
    end
    h.rect = function(x, y, w, hh, colour, thickness)
        return hud.rect(x, y, w * scale, hh * scale, colour, thickness and thickness * scale)
    end
    h.line = function(x1, y1, x2, y2, colour, thickness)
        return hud.line(x1, y1, x2, y2, colour, thickness and thickness * scale)
    end
    h.circle = function(x, y, radius, colour, thickness)
        return hud.circle(x, y, radius * scale, colour, thickness and thickness * scale)
    end
    h.disc = function(x, y, radius, colour)
        return hud.disc(x, y, radius * scale, colour)
    end
    h.path = function(points, colour, thickness, closed)
        return hud.path(points, colour, thickness and thickness * scale, closed)
    end
    h.poly = hud.poly
    h.band = hud.band
    h.gradient = function(x, y, w, hh, tl, tr, br, bl)
        return hud.gradient(x, y, w * scale, hh * scale, tl, tr, br, bl)
    end
    h.glow = function(x, y, radius, middle, halfWay)
        return hud.glow(x, y, radius * scale, middle, halfWay)
    end
    h.text = function(x, y, value, colour, size, align, options)
        local opts
        if options then
            opts = {}
            for key, value in pairs(options) do opts[key] = value end
            if opts.outline_size then opts.outline_size = opts.outline_size * scale end
            if opts.shadow_x then opts.shadow_x = opts.shadow_x * scale end
            if opts.shadow_y then opts.shadow_y = opts.shadow_y * scale end
            if opts.fit then opts.fit = opts.fit * scale end
        end
        return hud.text(x, y, value, colour, size and size * scale, align, opts)
    end
    h.image = function(id, x, y, w, hh, options)
        return hud.image(id, x, y, w * scale, hh * scale, options)
    end
    h.portrait = function(side, x, y, w, hh, options)
        return hud.portrait(side, x, y, w * scale, hh * scale, options)
    end
    h.clip = function(x, y, w, hh)
        return hud.clip(x, y, w * scale, hh * scale)
    end
    h.unclip = hud.unclip
    return h
end

-- el acero de la bandeja: de la sombra del marco a lo más hondo, siempre más oscuro que el marco
local function tray_col(y, k)
    local t = clamp01((y - ACC.top) / (ACC.yl - ACC.top))
    k = k or 1
    return rgba(lerp(66, 36, t) * k, lerp(94, 56, t) * k, lerp(110, 70, t) * k, 1)
end

-- polígono convexo con ese degradado (como steel_poly, pero en coordenadas del HUD)
local function tray_poly(hud, v, pts)
    local n = #pts // 2
    local ys, seen, y0, y1 = {}, {}, 1e9, -1e9
    for i = 1, n do
        local y = pts[2 * i]
        y0, y1 = min(y0, y), max(y1, y)
        if not seen[y] then seen[y] = true; ys[#ys + 1] = y end
    end
    local yy = y0 + 4
    while yy < y1 - 0.01 do
        if not seen[yy] then ys[#ys + 1] = yy end
        yy = yy + 4
    end
    table.sort(ys)
    local L, R, C = {}, {}, {}
    for _, y in ipairs(ys) do
        local lo, hi = scan_x(pts, y)
        if lo <= hi then
            L[#L + 1], R[#R + 1], C[#C + 1] = { v.X(lo), v.Y(y) }, { v.X(hi), v.Y(y) }, tray_col(y)
        end
    end
    if #L >= 2 then hud.band(L, R, C, C) end
end

local function tray_pts(v, pts)
    local p = {}
    for i = 1, #pts, 2 do p[#p + 1] = { v.X(pts[i]), v.Y(pts[i + 1]) } end
    return p
end
local function tray_path(hud, v, pts, col, th, closed) hud.path(tray_pts(v, pts), col, th, closed or false) end
local function tray_fill(hud, v, pts, col) hud.poly(tray_pts(v, pts), col) end

-- relleno de un paralelogramo inclinado (la inclinación de las piezas del marco) con degradado vertical
local function slant_bar(hud, v, x0, x1, y0, y1, lean, ctop, cbot)
    hud.band({ { v.X(x0 + lean), v.Y(y0) }, { v.X(x1 + lean), v.Y(y0) } },
             { { v.X(x0), v.Y(y1) }, { v.X(x1), v.Y(y1) } }, { ctop, ctop }, { cbot, cbot })
end

-- la sombra que el marco echa sobre la bandeja: sigue el borde de abajo de la cabeza y de la placa del ki
local function tray_shadow(hud, V)
    local v = V.out
    local pts = { 106.5, 50, 88, 50, 70, 50, 63, 53.5, 54, 57.8, 44, 60.2, 36, 60.8, 28, 60.6, 20, 59.5, 13, 57.2, 9, 54 }
    local T, B = {}, {}
    for i = 1, #pts // 2 do
        local x, y = pts[2 * i - 1], pts[2 * i]
        T[i], B[i] = { v.X(x), v.Y(y) }, { v.X(x - 0.8), v.Y(y + 5.5) }
    end
    hud.band(T, B, rgba(0, 6, 12, 0.55), rgba(0, 6, 12, 0))
end

local function tray_rivet(hud, v, x, y)
    hud.disc(v.X(x), v.Y(y), 1.15, rgba(18, 32, 42, 0.9))
    hud.disc(v.X(x - 0.15), v.Y(y - 0.2), 0.8, rgba(132, 160, 176, 1))
    hud.disc(v.X(x - 0.4), v.Y(y - 0.45), 0.3, rgba(226, 236, 244, 0.9))
end

-- las dos flechas del relevo (una va, otra vuelve)
local function relay_icon(hud, v, cx, cy, col)
    tray_path(hud, v, { cx - 3.6, cy - 1.8, cx + 2.4, cy - 1.8 }, col, 1.1)
    tray_fill(hud, v, { cx + 4.6, cy - 1.8, cx + 2.2, cy - 3.6, cx + 2.2, cy }, col)
    tray_path(hud, v, { cx + 3.6, cy + 1.8, cx - 2.4, cy + 1.8 }, col, 1.1)
    tray_fill(hud, v, { cx - 4.6, cy + 1.8, cx - 2.2, cy, cx - 2.2, cy + 3.6 }, col)
end

-- el módulo de la barra de relevo: marco hundido, rótulo, barra con 5 marcas y las flechas
local function draw_relay(hud, v, right, f, now)
    local A = ACC
    local g = clamp01((f.switch_gauge or 0) / 100000)
    local full = g >= 0.999
    local pulse = full and (0.78 + 0.22 * sin(now * 7)) or 1
    local x0, x1, y0, y1, ln = A.mx0, A.mx1, A.my0, A.my1, A.lean

    -- Placa de acero independiente, con el mismo sombreado y bisel que la cuña principal.
    local outer = { x0 + ln, y0, x1 + ln, y0, x1, y1, x0, y1 }
    tray_poly(hud, v, outer)
    tray_path(hud, v, outer, rgba(18, 31, 42, 0.98), 0.9, true)
    tray_path(hud, v, { x0 + ln + 1.2, y0 + 1.0, x1 + ln - 1.5, y0 + 1.0 }, rgba(218, 229, 238, 0.62), 0.65)
    tray_path(hud, v, { x0 + 1.0, y1 - 1.0, x1 - 1.0, y1 - 1.0 }, rgba(12, 24, 34, 0.9), 0.75)

    -- Rebaje mecanizado: el medidor queda hundido en la placa, no flotando sobre ella.
    local bx0, bx1, by0, by1 = x0 + 4.0, x1 - 14.0, y0 + 10.0, y1 - 3.0
    local bl = 1.45
    local slot = { bx0 + bl, by0, bx1 + bl, by0, bx1, by1, bx0, by1 }
    tray_fill(hud, v, slot, rgba(8, 17, 27, 1))
    tray_path(hud, v, slot, rgba(5, 12, 20, 1), 0.75, true)
    tray_path(hud, v, { bx0 + bl, by0 + 0.7, bx1 + bl, by0 + 0.7 }, rgba(94, 122, 142, 0.55), 0.5)

    -- Rótulo grabado en la franja superior de metal.
    local loc = bt3.locale()
    local label = (loc == "es") and "RELEVO" or (loc == "pt") and "REVEZAMENTO" or "TAG"
    local lc = full and rgba(255, 226, 96, 1) or rgba(190, 211, 225, 0.98)
    hud.text(v.X(x0 + 4.2), v.Y(y0 + 7.2), label, lc, 7.1, right and "right" or "left",
             { baseline = true, font = "ui", outline = rgba(12, 22, 30, 0.95), outline_size = 0.45 })

    -- Carga auténtica del motor (0..100000), con cinco divisiones grabadas en el canal.
    slant_bar(hud, v, bx0, bx1, by0, by1, bl, rgba(4, 12, 22, 1), rgba(12, 27, 40, 1))
    if g > 0.004 then
        local xf = lerp(bx0, bx1, g)
        local ct = full and RELAY.fullTop or RELAY.top
        local cb = full and RELAY.fullBot or RELAY.bot
        slant_bar(hud, v, bx0, xf, by0, by1, bl,
                  rgba(ct[1] * pulse, ct[2] * pulse, ct[3] * pulse, 1),
                  rgba(cb[1] * pulse, cb[2] * pulse, cb[3] * pulse, 1))
        if not full then
            tray_path(hud, v, { xf + bl, by0, xf, by1 }, rgba(235, 250, 255, 0.95), 0.9)
        end
    end
    for k = 1, 4 do
        local xm = lerp(bx0, bx1, k / 5)
        tray_path(hud, v, { xm + bl, by0 + 0.2, xm, by1 - 0.2 }, rgba(3, 10, 18, 0.78), 0.65)
    end
    tray_path(hud, v, { bx0 + bl, by0, bx1 + bl, by0, bx1, by1, bx0, by1 },
              rgba(2, 8, 16, 0.95), 0.65, true)

    -- Indicador grabado de dirección del relevo; cambia a dorado cuando está disponible.
    local ic = full and rgba(255, 226, 96, pulse) or rgba(150, 196, 222, 0.95)
    relay_icon(hud, v, x1 - 6.2, (by0 + by1) / 2, ic)
    if full then
        hud.glow((v.X(bx0) + v.X(bx1)) / 2, v.Y((by0 + by1) / 2), 24,
                 rgba(255, 220, 90, 0.22 * pulse), rgba(255, 200, 60, 0.08 * pulse))
    end
end

-- la fila de miembros: cara, borde según su estado y barra de vida (verde, amarilla la penúltima barra, roja la última)
local function draw_members(hud, v, side, right, f, now)
    local A = ACC
    local count = min(f.count or 1, 5)
    local s, gap = A.cs, A.gap
    local y0 = A.cy
    local rw = count * s + (count - 1) * gap + 6
    -- el carril hundido donde van las tarjetas
    local ra, rb = v.X(A.cx - 3), v.X(A.cx - 3 + rw)
    hud.fill(min(ra, rb), v.Y(y0 - 2.6), abs(rb - ra), s + 2.6 + 2.4 + 5.2, rgba(12, 22, 30, 0.6), 1.6)
    for i = 1, count do
        local m = f.members and f.members[i]
        local present = m and m.present
        local rx = A.cx + (i - 1) * (s + gap)
        local xa, xb = v.X(rx), v.X(rx + s)
        local x = min(xa, xb)
        local yy = v.Y(y0)
        local hp, hpMax = m and m.hp or 0, (m and (m.hp_max or 0) > 0) and m.hp_max or 10000
        local dead = present and hp <= 0
        local isActive = i == (f.active or 1)
        local isNext = (not isActive) and i == f.next and present and not dead

        hud.fill(x, yy, s, s, rgba(8, 14, 30, present and 0.95 or 0.5), 1.0)
        if present then
            hud.portrait(side, x, yy, s, s, {
                member = i, head = TEAM_HEAD, band = dead and "grey" or "colour",
                tint = rgba(255, 255, 255, dead and 0.55 or 1),
            })
            if dead then hud.fill(x, yy, s, s, rgba(0, 0, 0, 0.35), 1.0) end
        end
        local bc
        if isActive then
            local k = 0.8 + 0.2 * sin(now * 6)
            bc = rgba(110 * k + 30, 230 * k + 20, 255, 1)
        elseif isNext then bc = rgba(255, 220, 70, 1)
        elseif dead then bc = rgba(90, 96, 110, 0.9)
        else bc = rgba(160, 175, 195, present and 0.85 or 0.35) end
        hud.path({ { x, yy }, { x + s, yy }, { x + s, yy + s }, { x, yy + s } }, bc, (isActive or isNext) and 1.3 or 0.8, true)
        if isNext then -- punta amarilla en la esquina: el siguiente en entrar
            local cx = right and x or x + s
            local d = right and 1 or -1
            hud.poly({ { cx, yy }, { cx + d * 3.5, yy }, { cx, yy + 3.5 } }, rgba(255, 220, 70, 1))
        end
        -- barra de vida: hp / hp_max, con el color de la barra de vida que le toca
        local by = yy + s + 1.4
        hud.fill(x, by, s, 2.4, rgba(6, 24, 20, present and 1 or 0.4), 0.6)
        if present and hp > 0 then
            local c = HPCOL[hp_kind(min(7, (hp + 9999) // 10000))][1]
            hud.fill(x, by, s * clamp01(hp / hpMax), 2.4, rgba(c[1], c[2], c[3], 1), 0.6)
        end
    end
end

-- la bandeja entera (cuña + remaches + sombra del marco + relevo + miembros). exploding: sin la sombra del marco
local function draw_team_tray(hud, V, side, right, f, now, exploding)
    if min(f.count or 1, 5) < 2 then return end
    local v = acc_view(hud, right, "team_data_x", "team_data_y", "team_data_size")
    local vr = acc_view(hud, right, "team_tag_x", "team_tag_y", "team_tag_size")
    local hd = scaled_hud(hud, v.scale)
    local ht = scaled_hud(hud, vr.scale)
    local A = ACC
    tray_poly(hd, v, { A.x0, A.top, A.x1, A.top, A.x1b, A.yr, A.x0, A.yl })
    tray_path(hd, v, { A.x1, A.top, A.x1b, A.yr, A.x0, A.yl, A.x0, A.top }, rgba(24, 40, 50, 0.9), 1.0)
    tray_path(hd, v, { A.x1 - 1.2, 64, A.x1b - 1.2, A.yr - 1.4 }, rgba(190, 206, 220, 0.28), 0.6) -- canto iluminado
    if not exploding then tray_shadow(hd, V) end
    tray_rivet(hd, v, 264, 56)
    tray_rivet(hd, v, 264, 70)
    tray_rivet(hd, v, 168, 70)
    draw_relay(ht, vr, right, f, now)
    draw_members(hd, v, side, right, f, now)
end

local function draw_team(hud, v, side, f, now)
    if f.switch_gauge ~= nil and min(f.count or 1, 5) >= 2 then
        draw_team_tray(hud, { out = v }, side, v.right, f, now, false)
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
-- Al quedarse sin vida, las tres capas se cortan en teselas que salen volando.
local FRAME_AT, FRAME_LIFE = 1.25, 1.15
local COLS, ROWS = 9, 4
local function draw_frame_explosion(hud, v, tf)
    local k = clamp01(tf / FRAME_LIFE)
    local alpha = k > 0.5 and 1 - (k - 0.5) / 0.5 or 1
    for _, key in ipairs({ "fondo", "ventana", "marco" }) do
        if IMG[key] then
            for c = 0, COLS - 1 do
                for r = 0, ROWS - 1 do
                    local sd = c * 11 + r * 37
                    local dx = (rnd(sd) - 0.5) * 1400 * tf
                    local dy = -(300 + rnd(sd + 1) * 1100) * tf + 2600 * tf * tf
                    local x0, x1 = c * CW / COLS, (c + 1) * CW / COLS
                    local a, b = v.X(x0 + dx), v.X(x1 + dx)
                    hud.image(IMG[key], min(a, b), v.Y(r * CH / ROWS + dy), abs(b - a), CH / ROWS * K, {
                        u0 = c / COLS, u1 = (c + 1) / COLS, v0 = r / ROWS, v1 = (r + 1) / ROWS,
                        flip = v.right, tint = rgba(255, 255, 255, alpha),
                    })
                end
            end
        end
    end
    if tf < 0.3 then
        hud.glow(v.X(700), v.Y(350), 900 * K, rgba(255, 250, 225, 0.9 * (1 - tf / 0.3)), rgba(255, 150, 50, 0.4 * (1 - tf / 0.3)))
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
    track(an, f, hp, now)

    local tf = (hp <= 0 and an.expAt) and (now - an.expAt - FRAME_AT) or nil
    if tf and tf >= 0 then
        if not an.boomed then
            an.boomed = true
            if bt3.setting("boom") and bt3.audio then
                bt3.audio("boom" .. side, "explosion.wav", false, bt3.setting("boom_vol") / 100)
            end
        end
        if tf < FRAME_LIFE then draw_frame_explosion(hud, v, tf) end
        return
    end

    draw_portrait(hud, v, side, f, an, now)
    layer(hud, v, "ventana")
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
    if bt3.setting("extras") then
        local sx, sy, sc = bt3.setting("status_x"), bt3.setting("status_y"), bt3.setting("status_size") / 100
        local sv = {
            right = right,
            X = function(x)
                local xx = 1550 + (x - 1550) * sc + sx / K
                return v.X(xx) - (right and 0 or 0)
            end,
            Y = function(y) return v.Y(370 + (y - 370) * sc + sy / K) end,
        }
        draw_status(hud, sv, f)
    end
end

return {
    name = "Hud Infinite World",
    version = "4.0.0",
    author = "Dragon LR",
    description = "HUD de Dragon Ball Z: Infinite World con marco en imágenes: retrato tras el cristal, barra de vida, "
        .. "10 barras de ki, 7 indicadores de reserva, blast, emblema central y contador de golpes.",
    settings = {
        { id = "opacity", label = "Opacidad", type = "slider", min = 30, max = 100, step = 5, default = 100 },
        { id = "size", label = "Tamaño del HUD", type = "slider", min = 70, max = 120, step = 1, default = 100 },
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
        { id = "blast", label = "Barra de blast en la curva", type = "toggle", default = true },
        { id = "drain", label = "La vida se vacía", type = "choice",
          choices = { "Desde el centro", "Desde el retrato" }, default = 1 },
        { id = "trail", label = "Rastro del daño recibido", type = "toggle", default = true },
        { id = "boom", label = "Sonido de explosión del marco", type = "toggle", default = true,
          tip = "Reproduce explosion.wav (de la carpeta del mod) cuando explota el marco al quedar sin vida." },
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
        { id = "team_data_x", label = "Equipo: ajuste horizontal", type = "slider", min = -500, max = 500, step = 5, default = 0 },
        { id = "team_data_y", label = "Equipo: ajuste vertical", type = "slider", min = -300, max = 300, step = 5, default = 0 },
        { id = "team_tag_x", label = "Tag: ajuste horizontal", type = "slider", min = -500, max = 500, step = 5, default = 0 },
        { id = "team_tag_y", label = "Tag: ajuste vertical", type = "slider", min = -300, max = 300, step = 5, default = 0 },
        { id = "team_data_size", label = "Equipo: tamaño", type = "slider", min = 50, max = 180, step = 5, default = 100 },
        { id = "team_tag_size", label = "Tag: tamaño", type = "slider", min = 50, max = 180, step = 5, default = 100 },
        { id = "status_x", label = "Indicadores: ajuste horizontal", type = "slider", min = -500, max = 500, step = 5, default = 0 },
        { id = "status_y", label = "Indicadores: ajuste vertical", type = "slider", min = -300, max = 300, step = 5, default = 0 },
        { id = "status_size", label = "Indicadores: tamaño", type = "slider", min = 50, max = 180, step = 5, default = 100 },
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
        K = 262 * bt3.setting("size") / 100 / 2148
        alphaAll = clamp01((now - enterAt) / 0.2) * bt3.setting("opacity") / 100
        -- si falta una imagen se avisa y se dejan los medidores del juego
        if not (IMG.fondo and IMG.ventana and IMG.marco) then
            hud.text(8, 40, "Infinite World HUD - " .. tostring(IMG_ERR), rgba(255, 90, 80, 1), 12)
            return
        end

        hud.hide_game("gauges")
        if bt3.setting("timer") then hud.hide_game("timer") end
        if bt3.setting("combo") then hud.hide_game("combo") end

        local swap = game.swapped and 1 or 0
        -- La bandeja Tag se pinta primero: queda detrás de todo el HUD principal.
        if bt3.setting("team") then
            for place = 0, 1 do
                local side = (place ~ swap) + 1
                local f = game.fighters[side]
                if f then
                    local v = view(hud, place == 1)
                    draw_team(hud, v, side, f, now)
                end
            end
        end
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
