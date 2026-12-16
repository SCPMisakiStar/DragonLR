-- Infinite World HUD: el HUD de combate de Dragon Ball Z: Infinite World dibujado sobre la imagen, en lugar de los
-- medidores del juego (docs/port/mods.md).
--
-- Todo el diseño está medido sobre la captura de referencia (375 x 281 px) y se escala a la altura del HUD, así que
-- se ve igual en 4:3 y en 16:9 (en 16:9 el diseño queda centrado, con la proporción de la captura).
-- Cada lado, desde su esquina hacia el centro:
--   - el retrato del luchador en una ventana oscura, dentro de una placa de acero con base en media luna;
--   - la barra de vida verde en su ranura, sobre la placa superior;
--   - 7 celdas pequeñas sobre la barra (barras de vida de reserva; verdes las que quedan, la penúltima amarilla y la última roja);
--   - 5 celdas inclinadas de ki bajo la barra: cada una se carga de abajo hacia arriba, una tras otra;
-- y en el centro el emblema redondo con el símbolo de infinito (sin límite de tiempo) o el tiempo que queda.
-- El lado derecho es el espejo exacto del izquierdo.
--
-- Añadido (no está en la captura, pero el juego lo necesita al ocultar sus medidores): bajo el marco, la bandeja del equipo,
-- (modos Tag / 5VS5), y los modificadores de estado junto al emblema. Se pueden desactivar en los ajustes.

local sin, cos, floor, ceil, min, max, abs, pi = math.sin, math.cos, math.floor, math.ceil, math.min, math.max, math.abs, math.pi
local function clamp01(v) return v < 0 and 0 or v > 1 and 1 or v end
local function lerp(a, b, t) return a + (b - a) * t end

-- ------------------------------------------------------------------------------------------------- escala
local REF_W, REF_H = 375, 281 -- tamaño de la captura de referencia
local S, OXc, DX, UP = 1, 0, 0, 11 -- px de la captura -> unidades del HUD; margen del área 4:3; empuje hacia el borde; subida
local alphaAll = 1

local function rgba(r, g, b, a)
    local A = floor(255 * (a or 1) * alphaAll + 0.5)
    A = A < 0 and 0 or A > 255 and 255 or A
    r = r < 0 and 0 or r > 255 and 255 or r
    g = g < 0 and 0 or g > 255 and 255 or g
    b = b < 0 and 0 or b > 255 and 255 or b
    return (floor(r + 0.5) << 24) | (floor(g + 0.5) << 16) | (floor(b + 0.5) << 8) | A
end

-- Vistas de un lado: X / Y pasan de px de la captura a coordenadas del HUD, con espejo en el lado derecho.
--   out: las piezas del extremo (cabeza, ki) se empujan DX hacia el borde de la pantalla;
--   str: las piezas largas (placa y barra de vida) se estiran, ancladas al borde por fuera y al centro por dentro;
--   inn: las piezas del centro (celdas pequeñas, emblema) no se mueven.
local function zone(right, kind)
    local function shift(x)
        if kind == "out" then return DX * S end
        if kind == "str" then return DX * S * clamp01(1 - (x - 53.5) / 108) end
        return 0
    end
    return {
        right = right,
        X = right and function(x) return OXc + (REF_W - x) * S + shift(x) end
                   or function(x) return OXc + x * S - shift(x) end,
        Y = function(y) return (y - UP) * S end,
    }
end
local VL = { out = zone(false, "out"), str = zone(false, "str"), inn = zone(false, "inn") }
local VR = { out = zone(true, "out"), str = zone(true, "str"), inn = zone(true, "inn") }

-- ------------------------------------------------------------------------------------------------- primitivas
local function P(v, x, y) return { v.X(x), v.Y(y) } end

-- cuadrilátero (sentido horario desde arriba a la izquierda) con un color por esquina
local function quad(hud, v, x1, y1, x2, y2, x3, y3, x4, y4, c1, c2, c3, c4)
    c2 = c2 or c1
    c3 = c3 or c1
    c4 = c4 or c1
    hud.band({ P(v, x1, y1), P(v, x2, y2) }, { P(v, x4, y4), P(v, x3, y3) }, { c1, c2 }, { c4, c3 })
end

-- polígono convexo relleno; pts = { x1, y1, x2, y2, ... }
local function poly(hud, v, pts, colour)
    local p = {}
    for i = 1, #pts, 2 do p[#p + 1] = { v.X(pts[i]), v.Y(pts[i + 1]) } end
    hud.poly(p, colour)
end

local function path(hud, v, pts, colour, th, closed)
    local p = {}
    for i = 1, #pts, 2 do p[#p + 1] = { v.X(pts[i]), v.Y(pts[i + 1]) } end
    hud.path(p, colour, th * S, closed or false)
end

-- banda entre dos líneas de puntos (planas), un color arriba y otro abajo
local function ribbon(hud, v, top, bot, ctop, cbot)
    local t, b = {}, {}
    for i = 1, #top, 2 do t[#t + 1] = { v.X(top[i]), v.Y(top[i + 1]) } end
    for i = 1, #bot, 2 do b[#b + 1] = { v.X(bot[i]), v.Y(bot[i + 1]) } end
    hud.band(t, b, ctop, cbot)
end

local function rect(hud, v, x, y, w, h, colour, rounding)
    local a, b = v.X(x), v.X(x + w)
    hud.fill(min(a, b), v.Y(y), abs(b - a), h * S, colour, rounding and rounding * S or nil)
end

-- ------------------------------------------------------------------------------------------------- geometría
-- (px de la captura, lado izquierdo)
local HEAD = { 27, 22, 55, 22, 70, 50, 63, 53.5, 54, 57.8, 44, 60.2, 36, 60.8, 28, 60.6, 20, 59.5, 13, 57.2, 9, 54,
               7, 50.5, 8.5, 46.5, 13, 38, 19, 30, 24, 25.3 } -- cuerpo de la cabeza (convexo)
local WIN = { 29, 25.5, 54, 25.5, 50, 46, 40, 50, 22, 50.5, 13, 45.5 }                       -- ventana del retrato (convexa)
local BAR = { x0 = 53.5, x1 = 161.5, y0 = 27.3, ym = 30.2, y1 = 33.2 }                       -- barra de vida
-- celdas de ki (5). Las 5 caben dentro del marco morado: de x0 a x0 + 4*pitch + w + lean (62 .. 105 en px de captura).
-- Para moverlas o estrecharlas cambia solo x0 / pitch / w.
local KI = { x0 = 62, pitch = 8.9, w = 7.0, lean = 2.4, y0 = 34.3, y1 = 46.8, n = 5,
             big = 2, small_h = 0.57, small_w = 5.8, small_gap = 1.8 }
-- Como en el original: las primeras celdas (KI.big) son de tamaño normal y las demás más bajas (KI.small_h de la altura) y un
-- poco más estrechas, con la misma inclinación y alineadas por arriba. Cada celda: x = esquina inferior izquierda, y0 arriba,
-- y1 abajo, w ancho, lean cuánto se desplaza hacia la derecha al subir.
local KI_CELL = {}
for i = 0, KI.n - 1 do
    local big = i < KI.big
    local h = (KI.y1 - KI.y0) * (big and 1 or KI.small_h)
    KI_CELL[i] = { x = KI.x0 + i * KI.pitch + (i >= KI.big and KI.small_gap or 0), y0 = KI.y0, y1 = KI.y0 + h, w = big and KI.w or KI.small_w,
                   lean = KI.lean * h / (KI.y1 - KI.y0) }
end
local CELL = { x0 = 132.6, pitch = 4.55, w = 3.0, y0 = 23.1, h = 2.5, n = 7 }                -- celdas pequeñas
local EMB = { x = 187.5, y = 30 }                                                            -- emblema central
-- el recuadro de la imagen del personaje (px de la captura): la imagen mide esto y el marco metálico la tapa por encima
-- el retrato se recorta por la ventana del marco (WIN) en tiras de STRIP_H px de la captura, con STRIP_M de margen
local WIN_Y0, WIN_Y1, STRIP_H, STRIP_M = 25.5, 50.5, 1.6, 0.4

local BODY = { 86, 118, 132 } -- acero de las placas

-- colores de las barras de vida: verde, amarilla (la penúltima) y roja (la última). { arriba claro, arriba oscuro, abajo claro, abajo oscuro }
local HPCOL = {
    green  = { { 60, 225, 70 },  { 20, 180, 35 },  { 10, 150, 20 }, { 0, 105, 10 } },
    yellow = { { 255, 244, 90 }, { 245, 210, 25 }, { 215, 172, 0 }, { 150, 112, 0 } },
    red    = { { 255, 96, 74 },  { 232, 44, 32 },  { 192, 26, 20 }, { 126, 10, 10 } },
}
local HPSLOT = { green = { 10, 45, 30 }, yellow = { 52, 44, 8 }, red = { 52, 12, 12 } }
-- la barra que toca según las que quedan: la última roja, la penúltima amarilla, el resto verdes
local function hp_kind(left) return left == 1 and "red" or left == 2 and "yellow" or "green" end
-- la curva vacía bajo el retrato: es la barra de blast (puntos de habilidad)
local GR_TOP = { 13, 52.2, 24, 54.6, 38, 55.2, 50, 53.2 }
local GR_BOT = { 13.5, 55.2, 24.5, 57.6, 38, 58.2, 50.5, 56.2 }

-- el tramo de la banda hasta la fracción t de su longitud (listas planas)
local function cut_ribbon(top, bot, t)
    local n = #top // 2
    local len, tot = {}, 0
    for i = 1, n - 1 do
        local dx, dy = top[2 * i + 1] - top[2 * i - 1], top[2 * i + 2] - top[2 * i]
        len[i] = math.sqrt(dx * dx + dy * dy)
        tot = tot + len[i]
    end
    local want, acc = clamp01(t) * tot, 0
    local T, B = { top[1], top[2] }, { bot[1], bot[2] }
    for i = 1, n - 1 do
        if want >= acc + len[i] - 1e-9 then
            T[#T + 1], T[#T + 2] = top[2 * i + 1], top[2 * i + 2]
            B[#B + 1], B[#B + 2] = bot[2 * i + 1], bot[2 * i + 2]
            acc = acc + len[i]
        else
            local k = (want - acc) / len[i]
            T[#T + 1], T[#T + 2] = lerp(top[2 * i - 1], top[2 * i + 1], k), lerp(top[2 * i], top[2 * i + 2], k)
            B[#B + 1], B[#B + 2] = lerp(bot[2 * i - 1], bot[2 * i + 1], k), lerp(bot[2 * i], bot[2 * i + 2], k)
            break
        end
    end
    return T, B
end


-- ------------------------------------------------------------------------------------------------- acero del marco
-- Todo el marco metálico (cabeza, placa superior, placa del ki) se pinta con la MISMA función de color por altura, así que
-- donde dos piezas se tocan el color es idéntico y no hay saltos: el degradado es continuo de arriba abajo.
-- { y, r, g, b } (px de la captura)
local STEEL = { { 22, 206, 214, 222 }, { 23.8, 184, 196, 208 }, { 25.5, 128, 154, 172 }, { 37.5, 92, 124, 143 },
                { 50, 82, 114, 132 }, { 61, 68, 98, 114 } }
local function steel_rgb(y)
    local a = STEEL[1]
    if y <= a[1] then return a[2], a[3], a[4] end
    for i = 2, #STEEL do
        local b = STEEL[i]
        if y <= b[1] then
            local t = (y - a[1]) / (b[1] - a[1])
            return lerp(a[2], b[2], t), lerp(a[3], b[3], t), lerp(a[4], b[4], t)
        end
        a = b
    end
    return a[2], a[3], a[4]
end
local function steel(y, k, al)
    local r, g, b = steel_rgb(y)
    k = k or 1
    return rgba(r * k, g * k, b * k, al or 1)
end

-- Polígono convexo relleno con el degradado del acero: una sola banda entre su borde izquierdo y el derecho, con un color
-- por altura (sin costuras entre franjas).
local function steel_poly(hud, v, pts, k)
    local n = #pts // 2
    local ys, seen, y0, y1 = {}, {}, 1e9, -1e9
    for i = 1, n do
        local y = pts[2 * i]
        y0, y1 = min(y0, y), max(y1, y)
        if not seen[y] then seen[y] = true; ys[#ys + 1] = y end
    end
    local yy = y0 + 2.5
    while yy < y1 - 0.01 do
        if not seen[yy] then ys[#ys + 1] = yy end
        yy = yy + 2.5
    end
    table.sort(ys)
    local L, R, C = {}, {}, {}
    for _, y in ipairs(ys) do
        local lo, hi = 1e9, -1e9
        for i = 1, n do
            local j = i % n + 1
            local xa, ya, xb, yb = pts[2 * i - 1], pts[2 * i], pts[2 * j - 1], pts[2 * j]
            if ya == yb then
                if ya == y then lo, hi = min(lo, xa, xb), max(hi, xa, xb) end
            elseif (ya <= y and yb >= y) or (yb <= y and ya >= y) then
                local x = xa + (xb - xa) * (y - ya) / (yb - ya)
                lo, hi = min(lo, x), max(hi, x)
            end
        end
        if lo <= hi then
            L[#L + 1], R[#R + 1], C[#C + 1] = { v.X(lo), v.Y(y) }, { v.X(hi), v.Y(y) }, steel(y, k)
        end
    end
    if #L >= 2 then hud.band(L, R, C, C) end
end

-- Polígono convexo de acero con un agujero convexo (el marco con su ventana): el mismo degradado por altura, en tres
-- tramos (por encima del agujero, a cada lado y por debajo), así el retrato se ve por la ventana y todo el resto es marco.
local function scan_x(pts, y)
    local n, lo, hi = #pts // 2, 1e9, -1e9
    for i = 1, n do
        local j = i % n + 1
        local xa, ya, xb, yb = pts[2 * i - 1], pts[2 * i], pts[2 * j - 1], pts[2 * j]
        if ya == yb then
            if ya == y then lo, hi = min(lo, xa, xb), max(hi, xa, xb) end
        elseif (ya <= y and yb >= y) or (yb <= y and ya >= y) then
            local x = xa + (xb - xa) * (y - ya) / (yb - ya)
            lo, hi = min(lo, x), max(hi, x)
        end
    end
    return lo, hi
end
local function steel_hole(hud, v, outer, hole, k)
    local ys, seen, y0, y1, h0, h1 = {}, {}, 1e9, -1e9, 1e9, -1e9
    local function add(y) if not seen[y] then seen[y] = true; ys[#ys + 1] = y end end
    for i = 2, #outer, 2 do y0, y1 = min(y0, outer[i]), max(y1, outer[i]); add(outer[i]) end
    for i = 2, #hole, 2 do h0, h1 = min(h0, hole[i]), max(h1, hole[i]); add(hole[i]) end
    local yy = y0 + 2.5
    while yy < y1 - 0.01 do add(yy); yy = yy + 2.5 end
    table.sort(ys)
    local TL, TR, TC = {}, {}, {}     -- por encima del agujero (ancho completo)
    local LL, LR, LC = {}, {}, {}     -- a la izquierda del agujero
    local RL, RR, RC = {}, {}, {}     -- a la derecha
    local BL, BR, BC = {}, {}, {}     -- por debajo (ancho completo)
    for _, y in ipairs(ys) do
        local lo, hi = scan_x(outer, y)
        if lo <= hi then
            local c = steel(y, k)
            if y <= h0 then TL[#TL + 1], TR[#TR + 1], TC[#TC + 1] = { v.X(lo), v.Y(y) }, { v.X(hi), v.Y(y) }, c end
            if y >= h0 and y <= h1 then
                local a, b = scan_x(hole, y)
                LL[#LL + 1], LR[#LR + 1], LC[#LC + 1] = { v.X(lo), v.Y(y) }, { v.X(a), v.Y(y) }, c
                RL[#RL + 1], RR[#RR + 1], RC[#RC + 1] = { v.X(b), v.Y(y) }, { v.X(hi), v.Y(y) }, c
            end
            if y >= h1 then BL[#BL + 1], BR[#BR + 1], BC[#BC + 1] = { v.X(lo), v.Y(y) }, { v.X(hi), v.Y(y) }, c end
        end
    end
    if #TL >= 2 then hud.band(TL, TR, TC, TC) end
    if #LL >= 2 then hud.band(LL, LR, LC, LC) end
    if #RL >= 2 then hud.band(RL, RR, RC, RC) end
    if #BL >= 2 then hud.band(BL, BR, BC, BC) end
end

-- Cinta de luz a lo largo de una línea (el borde iluminado del marco): de un lado la luz, del otro el color del acero a esa
-- altura, así que se funde con el cuerpo sin raya. pts = { x1, y1, ... } recorrida con el interior a su derecha;
-- ds = grosor en cada vértice. Las esquinas son de inglete (sin muescas).
local function rim(hud, v, pts, ds, light)
    local n = #pts // 2
    local nx, ny = {}, {}
    for i = 1, n - 1 do
        local dx, dy = pts[2 * i + 1] - pts[2 * i - 1], pts[2 * i + 2] - pts[2 * i]
        local l = math.sqrt(dx * dx + dy * dy)
        nx[i], ny[i] = -dy / l, dx / l
    end
    local T, B, CT, CB = {}, {}, {}, {}
    for i = 1, n do
        local ax, ay = nx[i - 1] or nx[i], ny[i - 1] or ny[i]
        local bx, by = nx[i] or ax, ny[i] or ay
        local mx, my = ax + bx, ay + by
        local ml = math.sqrt(mx * mx + my * my)
        mx, my = mx / ml, my / ml
        local cosh = max(0.5, mx * bx + my * by)
        local x, y = pts[2 * i - 1], pts[2 * i]
        local d = ds[i] / cosh
        T[i], B[i] = { v.X(x), v.Y(y) }, { v.X(x + mx * d), v.Y(y + my * d) }
        CT[i], CB[i] = light, steel(y + my * d)
    end
    hud.band(T, B, CT, CB)
end
local RIM_LIGHT = rgba(214, 221, 229, 1)
local OUTLINE = rgba(24, 40, 50, 0.9)

-- ------------------------------------------------------------------------------------------------- piezas
-- Capas del lado, de atrás hacia delante:  fondo del personaje > imagen del personaje > marco metálico.
-- Cada pieza es una función aparte para poder lanzarlas por los aires una a una cuando el marco explota.

-- la cabeza de acero (cuerpo con el degradado del marco, contorno y borde iluminado que se ensancha hacia la placa)
local function draw_head(hud, V)
    local v = V.out
    steel_hole(hud, v, HEAD, WIN) -- (con la ventana abierta: el retrato se ve por debajo del marco)
    path(hud, v, HEAD, OUTLINE, 0.8, true)
    rim(hud, v, { 7, 50.5, 8.5, 46.5, 13, 38, 19, 30, 24, 25.3, 27, 22, 49.7, 22 },
        { 1.2, 1.2, 1.2, 1.2, 1.2, 1.4, 3.0 }, RIM_LIGHT)
end

-- la curva bajo el retrato: la barra de blast, vacía (teal oscuro) y llena (cian) hasta la fracción de blast
local function draw_blast(hud, V, blast, blastMax, now)
    local v = V.out
    ribbon(hud, v, GR_TOP, GR_BOT, rgba(10, 52, 30, 1), rgba(10, 52, 30, 1))
    local frac = blastMax > 0 and clamp01(blast / blastMax) or 0
    if frac > 0.005 then
        local T, B = cut_ribbon(GR_TOP, GR_BOT, frac)
        local glow = (frac >= 0.999) and (0.9 + 0.1 * sin(now * 9)) or 1
        ribbon(hud, v, T, B, rgba(130 * glow, 255 * glow, 150 * glow, 1), rgba(10 * glow, 175 * glow, 60 * glow, 1))
    end
    local most = min(7, max(0, floor(blastMax / 100000 + 0.001)))
    for k = 1, most - 1 do -- una marca por reserva
        local T, B = cut_ribbon(GR_TOP, GR_BOT, k / most)
        local n = #T
        path(hud, v, { T[n - 1], T[n], B[n - 1], B[n] }, rgba(4, 34, 14, 0.9), 0.6, false)
    end
end

-- placa superior (la de la barra de vida): se estira del borde al centro. Su borde izquierdo sigue el de la ventana
-- para que el marco quede por encima de la imagen sin tapar la ventana. El borde iluminado de arriba continúa el de la
-- cabeza (mismo y = 22, mismo grosor donde se encuentran) y el cuerpo usa el mismo degradado que la cabeza.
local function draw_plate_top(hud, V)
    local st = V.str
    steel_poly(hud, st, { 54.3, 24, 168.4, 24, 165, 37.5, 51.7, 37.5 })
    -- el riel superior sobresale y termina en un corte oblicuo; el canto inferior se pierde bajo la placa del ki
    hud.path({ { st.X(49.7), st.Y(22) }, { st.X(169), st.Y(22) }, { st.X(165), st.Y(37.5) }, { V.out.X(109.8), st.Y(37.5) } },
             OUTLINE, 0.85 * S, false)
    rim(hud, st, { 49.7, 22, 169, 22, 165, 37.5 }, { 3.2, 3.2, 1.0 }, RIM_LIGHT)
    path(hud, st, { 55, 24.8, 166.8, 24.8 }, rgba(238, 244, 250, 0.42), 0.55, false)
end

-- placa inferior (la del ki): mismo acero que lo que tiene alrededor; solo se marca su canto (derecha y abajo)
local function draw_plate_ki(hud, V)
    local v = V.out
    steel_poly(hud, v, { 52.5, 33, 111, 33, 108.5, 42.5, 106.5, 48.2, 102, 50, 72, 50, 49, 50 })
    -- canto exterior biselado: caída oblicua y remate inferior, como la placa de Infinite World
    path(hud, v, { 111, 33, 108.5, 42.5, 106.5, 48.2, 102, 50, 72, 50 }, OUTLINE, 0.85, false)
    path(hud, v, { 109.8, 35.5, 106.1, 47.8, 102, 49.1, 76, 49.1 }, rgba(206, 214, 222, 0.38), 0.55, false)
    -- el tramo de abajo se funde con la cabeza (aparece del todo al salir de ella)
    local a1, a2 = rgba(24, 40, 50, 0), rgba(24, 40, 50, 0.9)
    ribbon(hud, v, { 64, 49.65, 72, 49.65 }, { 64, 50.35, 72, 50.35 }, { a1, a2 }, { a1, a2 })
end

-- fondo del personaje + imagen del personaje (recortada por la ventana del marco; el marco metálico va encima) -- antes: el acero tapaba lo que sobra de la
-- imagen fuera de la ventana oblicua
-- Estado del retrato según la vida: con la última barra (roja, al 100 % o menos) se tiñe de rojo con un latido (un solo golpe
-- por segundo); al llegar a 0 da un pequeño sacudido y pasa a blanco y negro.
local function portrait_fx(f, an, now)
    local hp = f.hp or 0
    if hp <= 0 then
        local t = an.expAt and (now - an.expAt) or 99
        local a = t < 0.6 and (1 - t / 0.6) or 0
        return { dead = true, dx = sin(t * 75) * a * 1.7, dy = sin(t * 57 + 1) * a * 1.0 }
    end
    if hp <= 10000 then
        local ph = now % 1                               -- un latido cada segundo (60 por minuto)
        local rise, fall = 0.09, 0.22                    -- sube rápido (0,09 s) y baja más despacio: un solo golpe
        local beat = ph < rise and sin(ph / rise * pi / 2) or math.exp(-(ph - rise) / fall)
        return { low = 0.22 + 0.78 * clamp01(beat) }
    end
    return {}
end

-- el borde claro de la ventana
local function draw_border(hud, V)
    path(hud, V.out, WIN, rgba(200, 208, 218, 0.95), 1.0, true)
end

local function draw_window(hud, V, right, side, f, an, now)
    local v = V.out
    local fx = (f and an) and portrait_fx(f, an, now) or {}
    poly(hud, v, WIN, right and rgba(70, 22, 60, 1) or rgba(14, 16, 68, 1))
    if bt3.setting("portraits") then
        local zoom = bt3.setting("portrait_zoom") / 100
        local fx0, fy0, fw = v.X(33) + (fx.dx or 0) * S, v.Y(36) + (fx.dy or 0) * S, 40 * S * zoom
        local tint = rgba(255, 255, 255, 1)
        if fx.low then tint = rgba(255, 255 - 175 * fx.low, 255 - 175 * fx.low, 1) end
        -- La imagen se dibuja entera (misma escala) pero solo donde hay marco que la rodee: en tiras horizontales que
        -- siguen el contorno oblicuo de la ventana, con un margen mínimo que queda por debajo del acero. Así no
        -- puede asomar nada por fuera del marco (un solo rectángulo sacaba la esquina de arriba a la izquierda).
        local y = WIN_Y0
        while y < WIN_Y1 - 1e-6 do
            local yb = min(y + STRIP_H, WIN_Y1)
            local la, ha = scan_x(WIN, y)
            local lb, hb = scan_x(WIN, yb)
            local xa, xb = v.X(min(la, lb) - STRIP_M), v.X(max(ha, hb) + STRIP_M)
            hud.portrait(side, fx0, fy0, fw, 0, {
                face = true, flip = right, tint = tint, band = fx.dead and "grey" or nil,
                window = { x0 = min(xa, xb), y0 = v.Y(y), x1 = max(xa, xb), y1 = v.Y(yb) },
            })
            y = yb
        end
    end
    if fx.low then poly(hud, v, WIN, rgba(255, 20, 10, 0.26 * fx.low)) end
end

-- La ranura es un trapecio (x 53.8..163 arriba, 52.4..161.8 abajo; y 26.6..33.8). La vida la rellena entera, con los
-- extremos inclinados como la ranura, así que con la barra llena no queda ningún hueco.
local SLOT = { y0 = 26.6, y1 = 33.8, l0 = 53.8, l1 = 52.4, r0 = 163, r1 = 161.8 }
local function slot_x(u, y)
    local t = clamp01((y - SLOT.y0) / (SLOT.y1 - SLOT.y0))
    local l, r = lerp(SLOT.l0, SLOT.l1, t), lerp(SLOT.r0, SLOT.r1, t)
    return lerp(l, r, u)
end
local function seg(hud, v, xa, xb, t0, t1, b0, b1)
    if xb - xa < 0.05 then return end
    local len = BAR.x1 - BAR.x0
    local ua, ub = (xa - BAR.x0) / len, (xb - BAR.x0) / len
    ua = ua <= 0.001 and 0 or ua -- (los extremos llegan hasta el borde de la ranura)
    ub = ub >= 0.999 and 1 or ub
    local y0, ym, y1 = SLOT.y0, (SLOT.y0 + SLOT.y1) / 2, SLOT.y1
    quad(hud, v, slot_x(ua, y0), y0, slot_x(ub, y0), y0, slot_x(ub, ym), ym, slot_x(ua, ym), ym, t0, t0, t1, t1)
    quad(hud, v, slot_x(ua, ym), ym, slot_x(ub, ym), ym, slot_x(ub, y1), y1, slot_x(ua, y1), y1, b0, b0, b1, b1)
end

-- números pseudoaleatorios deterministas (la explosión se calcula entera a partir del tiempo, sin guardar partículas)
local function rnd(seed)
    local x = sin(seed * 12.9898 + 78.233) * 43758.5453
    return x - floor(x)
end

-- La barra de vida explota al quedar vacía: la ranura se rompe en teselas que saltan en cadena desde donde se vació
-- la barra, con destello, onda expansiva, chispas y fragmentos que giran y caen.
local EXP = { cols = 18, rows = 2, chain = 0.30, life = 0.95 }

local function draw_explosion(hud, v, an, now, fromPortrait)
    local t = now - an.expAt
    if t > EXP.chain + EXP.life + 0.2 then return end
    local u0 = fromPortrait and 0 or 1                -- de ese extremo arranca la cadena
    local len = BAR.x1 - BAR.x0
    local remnant = an.expTrail or 0                  -- lo que quedaba del rastro rojo al vaciarse
    local gx = 520 * S                                -- gravedad (unidades del HUD / s²)
    local ox = v.X(fromPortrait and BAR.x0 or BAR.x1)
    local oy = v.Y((BAR.y0 + BAR.y1) / 2)

    -- destello del primer instante y onda expansiva desde el punto de partida
    if t < 0.22 then
        local k = 1 - t / 0.22
        hud.glow(ox, oy, 46 * S * (0.6 + 0.8 * (1 - k)), rgba(255, 250, 220, 0.95 * k), rgba(255, 150, 50, 0.55 * k))
    end
    if t < 0.55 then
        local k = t / 0.55
        hud.circle(ox, oy, (6 + 60 * k) * S, rgba(255, 210, 120, 1 - k), (3.2 - 2.2 * k) * S)
    end

    for c = 0, EXP.cols - 1 do
        local ua, ub = c / EXP.cols, (c + 1) / EXP.cols
        local uc = (ua + ub) / 2
        local delay = abs(uc - u0) * EXP.chain
        local s = t - delay
        local xa, xb = BAR.x0 + len * ua, BAR.x0 + len * ub
        -- la ranura es un trapecio: los bordes de cada columna a la altura de arriba, del medio y de abajo
        local function ex(y) return lerp(52.6, 51.6, clamp01((y - 26.6) / 7.2)) - 52.6 end
        local inRemnant = (fromPortrait and uc <= remnant) or ((not fromPortrait) and uc >= 1 - remnant)

        for r = 0, EXP.rows - 1 do
            local ya = lerp(26.6, 33.8, r / EXP.rows)
            local yb = lerp(26.6, 33.8, (r + 1) / EXP.rows)
            local pa = { v.X(xa + ex(ya)), v.Y(ya) }
            local pb = { v.X(xb + ex(ya)), v.Y(ya) }
            local pc = { v.X(xb + ex(yb)), v.Y(yb) }
            local pd = { v.X(xa + ex(yb)), v.Y(yb) }
            local cx, cy = (pa[1] + pb[1] + pc[1] + pd[1]) / 4, (pa[2] + pb[2] + pc[2] + pd[2]) / 4
            local seed = c * 7 + r * 31 + 1
            local col
            if inRemnant then
                col = r == 0 and rgba(255, 120, 60, 1) or rgba(205, 40, 25, 1)
            else
                col = r == 0 and rgba(70, 26, 26, 1) or rgba(46, 14, 14, 1)
            end
            if s <= 0 then
                -- aún entera: tesela en su sitio
                hud.poly({ pa, pb, pc, pd }, col)
            elseif s < EXP.life then
                local k = s / EXP.life
                local vx = (rnd(seed) - 0.5) * 170 * S + (uc - u0) * 90 * S
                local vy = -(40 + rnd(seed + 1) * 150) * S * (r == 0 and 1.15 or 0.8)
                local w = (rnd(seed + 2) - 0.5) * 22
                local ang = w * s
                local dx, dy = vx * s, vy * s + 0.5 * gx * s * s
                local ca, sa = cos(ang), sin(ang)
                local q = {}
                for _, p in ipairs({ pa, pb, pc, pd }) do
                    local rx, ry = p[1] - cx, p[2] - cy
                    q[#q + 1] = { cx + dx + rx * ca - ry * sa, cy + dy + rx * sa + ry * ca }
                end
                local fade = k > 0.6 and (1 - (k - 0.6) / 0.4) or 1
                hud.poly(q, rgba(255 * lerp(1, 0.35, k), 120 * lerp(1, 0.25, k), 40 * lerp(1, 0.2, k), fade))
            end
        end

        if s > 0 then
            -- fogonazo de la columna
            if s < 0.20 then
                local k = 1 - s / 0.20
                hud.glow(v.X((xa + xb) / 2), oy, 20 * S * (1.2 - 0.4 * k), rgba(255, 245, 200, 0.9 * k), rgba(255, 140, 40, 0.45 * k))
            end
            -- chispas
            for i = 0, 2 do
                local sd = c * 13 + i * 5 + 100
                local life = 0.45 + rnd(sd) * 0.4
                if s < life then
                    local a = -pi * (0.1 + 0.8 * rnd(sd + 1))
                    local sp = (70 + rnd(sd + 2) * 130) * S
                    local vx, vy = cos(a) * sp, sin(a) * sp
                    local px = v.X((xa + xb) / 2) + vx * s
                    local py = oy + vy * s + 0.5 * gx * 0.6 * s * s
                    local qx = px - (vx) * 0.05
                    local qy = py - (vy + gx * 0.6 * s) * 0.05
                    local k = s / life
                    local cr, cg, cb = 255, lerp(250, 70, k), lerp(200, 20, k)
                    hud.line(qx, qy, px, py, rgba(cr, cg, cb, 1 - k * k), (2.2 - 1.2 * k) * S)
                end
            end
        end
    end
end

local function draw_health(hud, v, an, hp, hpMax, now)
    local left = hp > 0 and min((hp + 9999) // 10000, 7) or 0
    local fromPortrait = bt3.setting("drain") == 1 -- 1: se vacía desde el centro (la barra se encoge hacia el retrato)

    -- sin vida: la barra explota (y desaparece)
    if hp <= 0 and an.expAt then
        draw_explosion(hud, v, an, now, fromPortrait)
        return 0
    end

    local frac = left > 0 and clamp01((hp - (left - 1) * 10000) / 10000) or 0
    local trailFrac = left > 0 and clamp01((an.trail - (left - 1) * 10000) / 10000) or 0
    local kind = hp_kind(left)
    local pal = HPCOL[kind]
    local len = BAR.x1 - BAR.x0
    local function span(f)
        if fromPortrait then return BAR.x0, BAR.x0 + len * f end
        return BAR.x1 - len * f, BAR.x1
    end

    -- ranura (teñida del color de la barra que toca)
    local sl = HPSLOT[kind]
    quad(hud, v, 53.8, 26.6, 163, 26.6, 161.8, 33.8, 52.4, 33.8, rgba(sl[1], sl[2], sl[3], 1))

    -- daño recién recibido (en la barra roja, pálido para que se distinga del rojo)
    if bt3.setting("trail") and trailFrac > frac + 0.002 then
        local xa, xb = span(trailFrac)
        if kind == "red" then
            seg(hud, v, xa, xb, rgba(255, 235, 220, 1), rgba(255, 190, 160, 1), rgba(240, 150, 120, 1), rgba(200, 100, 80, 1))
        else
            seg(hud, v, xa, xb, rgba(255, 150, 60, 1), rgba(230, 60, 30, 1), rgba(200, 40, 20, 1), rgba(150, 20, 10, 1))
        end
    end

    -- vida: verde; la penúltima barra amarilla; la última roja (y en ella, con el 100 % o menos, es decir, siempre, late)
    if frac > 0.002 then
        local k = 1
        if kind == "red" then
            k = 0.82 + 0.18 * sin(now * 10)
        end
        local function c(i) return rgba(pal[i][1] * k, pal[i][2] * k, pal[i][3] * k, 1) end
        local xa, xb = span(frac)
        seg(hud, v, xa, xb, c(1), c(2), c(3), c(4))
    end
    return left
end

local function draw_cells(hud, v, left)
    -- placa clara de las celdas pequeñas: una celda por barra de vida que queda (verdes las que quedan)
    quad(hud, v, 130, 22.3, 162.5, 22.3, 162, 27, 128, 27, rgba(176, 222, 182, 1), rgba(176, 222, 182, 1), rgba(150, 200, 160, 1), rgba(150, 200, 160, 1))
    path(hud, v, { 130, 22.3, 162.5, 22.3, 162, 27, 128, 27 }, rgba(30, 60, 50, 0.7), 0.5, true)
    for i = 0, CELL.n - 1 do
        local x = CELL.x0 - CELL.w / 2 + i * CELL.pitch
        if i < left then
            -- la celda 0 es la última barra (roja), la 1 la penúltima (amarilla), el resto verdes
            local c = i == 0 and { 235, 60, 45 } or i == 1 and { 245, 215, 40 } or { 80, 205, 100 }
            rect(hud, v, x, CELL.y0, CELL.w, CELL.h, rgba(30, 40, 30, 0.9), 0.6)
            rect(hud, v, x + 0.4, CELL.y0 + 0.4, CELL.w - 0.8, CELL.h - 0.8, rgba(c[1], c[2], c[3], 1), 0.5)
        else
            rect(hud, v, x, CELL.y0, CELL.w, CELL.h, rgba(8, 12, 12, 1), 0.6)
        end
    end
end

-- Ki: 5 celdas. Cada una se carga verticalmente (de abajo hacia arriba) y se pasa a la siguiente cuando está llena;
-- la celda que se está llenando parpadea; con el ki lleno todas laten; el ki gastado queda un momento en rojo y baja;
-- en el modo potenciado el tiempo va en azul.
-- Cargando (con el ki lleno o no): una franja de luz sube por cada celda llena y el marco se ilumina.
-- Cargando con el ki lleno: el azul (max_power, 0..30000) se va metiendo sobre las celdas amarillas, de abajo arriba,
-- hasta llenarlas y activar el modo potenciado.
-- pick(i) (opcional) da el hud de la celda i, o nil si ya no existe.
local function draw_ki(hud, v, an, f, now, pick)
    local kiMax = (f.ki_max or 0) > 0 and f.ki_max or 100000
    local powered = f.powered_up and true or false
    local fillAll = (powered and clamp01((f.max_power or 0) / 30000) or clamp01((f.ki or 0) / kiMax)) * KI.n
    local mpAll = (not powered) and clamp01((f.max_power or 0) / 30000) * KI.n or 0 -- azul que sube sobre el ki lleno
    local trailAll = powered and 0 or clamp01((an.kiTrail or 0) / kiMax) * KI.n
    local full = not powered and (f.ki or 0) > 99999 and fillAll >= KI.n - 0.001
    local pulse = full and (0.9 + 0.1 * sin(now * 9)) or 1
    local charging = f.charging and true or false

    -- trozo de la celda c desde abajo hasta la fracción fr de su altura (la celda se inclina hacia la derecha)
    local function level(h, c, fr, c0, c1)
        local ty = c.y1 - (c.y1 - c.y0) * fr
        local lx = c.x + c.lean * fr -- esquina izquierda a esa altura
        quad(h, v, lx, ty, lx + c.w, ty, c.x + c.w, c.y1, c.x, c.y1, c0, c0, c1, c1)
        return lx, ty
    end
    -- franja de luz entre las fracciones fa y fb de la altura
    local function band(h, c, fa, fb, colour)
        local H = c.y1 - c.y0
        local ya, yb = c.y1 - H * fa, c.y1 - H * fb
        local la, lb = c.x + c.lean * fa, c.x + c.lean * fb
        quad(h, v, lb, yb, lb + c.w, yb, la + c.w, ya, la, ya, colour)
    end

    for i = 0, KI.n - 1 do
        local h = hud
        if pick then h = pick(i) end -- (con pick, nil = la celda ya desapareció: no se dibuja nada)
        if h then
            local c = KI_CELL[i]
            quad(h, v, c.x + c.lean, c.y0, c.x + c.lean + c.w, c.y0, c.x + c.w, c.y1, c.x, c.y1, rgba(6, 8, 16, 1))
            local lost = clamp01(trailAll - i)
            if lost > 0.001 and lost > clamp01(fillAll - i) + 0.001 then
                level(h, c, lost, rgba(230, 40, 30, 1), rgba(230, 40, 30, 1))
            end
            local fill = clamp01(fillAll - i)
            if fill > 0.001 then
                local k = pulse
                if charging and not full and not powered and fill < 0.999 then k = 0.75 + 0.25 * sin(now * 16) end -- la celda que se está llenando
                local t0, t1
                if powered then
                    t0, t1 = rgba(120, 215, 255, 1), rgba(40, 125, 255, 1)
                else
                    t0, t1 = rgba(255 * k, 252 * k, 40 * k, 1), rgba(240 * k, 232 * k, 10 * k, 1)
                end
                local lx, ty = level(h, c, fill, t0, t1)
                if fill < 0.999 then -- borde brillante en el nivel, para que se vea subir
                    h.line(v.X(lx), v.Y(ty), v.X(lx + c.w), v.Y(ty),
                           powered and rgba(220, 245, 255, 0.9) or rgba(255, 255, 210, 0.9), 0.7 * S)
                end
            end
            -- carga del poder máximo: el azul sube sobre el ki lleno
            local mfill = clamp01(mpAll - i)
            if mfill > 0.001 then
                local k = 0.8 + 0.2 * sin(now * 14 - i * 0.9)
                local lx, ty = level(h, c, mfill, rgba(150 * k, 230 * k, 255 * k, 1), rgba(50 * k, 140 * k, 255 * k, 1))
                if mfill < 0.999 then
                    h.line(v.X(lx), v.Y(ty), v.X(lx + c.w), v.Y(ty), rgba(235, 250, 255, 0.95), 0.8 * S)
                end
            end
            -- animación de carga: franja de luz que sube por cada celda llena, una detrás de otra
            if charging and (fill > 0.05 or mfill > 0.05) then
                local top = max(fill, mfill)
                local ph = (now * 1.7 - i * 0.13) % 1
                local fa = ph * top
                local fb = min(top, fa + 0.22)
                if fb > fa then
                    band(h, c, fa, fb, rgba(255, 255, 255, 0.55 * sin(ph * pi)))
                end
            end
            -- el borde oscuro de la celda, como en el original (encima de lo que la llena)
            path(h, v, { c.x + c.lean, c.y0, c.x + c.lean + c.w, c.y0, c.x + c.w, c.y1, c.x, c.y1 }, rgba(4, 6, 10, 1), 0.9, true)
        end
    end
end

-- ------------------------------------------------------------------------------------------------- rayos del marco
-- Con el ki al máximo (o el modo potenciado) el marco metálico echa rayos: arcos irregulares que recorren el marco ENTERO de
-- punta a punta (la placa superior hasta su extremo, el contorno completo de la cabeza y la placa del ki), con un
-- resplandor. Más fuertes mientras se carga (dos capas de arcos). Se recalculan unas 20 veces por segundo a partir del tiempo
-- (sin guardar nada).

-- Los recorridos del marco, ya en coordenadas de pantalla (cada punto con la vista que le toca, como las placas: la placa
-- superior se estira, la cabeza y la placa del ki van con el borde).
local function bolt_paths(V)
    local o, st = V.out, V.str
    local function O(x, y) return { o.X(x), o.Y(y) } end
    local function T(x, y) return { st.X(x), st.Y(y) } end
    return {
        -- placa superior: borde de arriba, extremo derecho y borde de abajo hasta donde la tapa la placa del ki
        { T(49.7, 22), T(169, 22), T(165, 37.5), { o.X(109.8), st.Y(37.5) } },
        -- cabeza: del encuentro con la placa, por arriba a la izquierda y todo el contorno de abajo, hasta la placa del ki
        { O(49.7, 22), O(27, 22), O(24, 25.3), O(19, 30), O(13, 38), O(8.5, 46.5), O(7, 50.5), O(9, 54), O(13, 57.2),
          O(20, 59.5), O(28, 60.6), O(36, 60.8), O(44, 60.2), O(54, 57.8), O(63, 53.5), O(70, 50) },
        -- placa del ki: los cuatro cantos
        { O(52.5, 33), O(111, 33), O(106.5, 50), O(49, 50), O(52.5, 33) },
    }
end

-- Un arco irregular a lo largo de un recorrido entero: puntos cada ~4,5 px de la captura, cada uno desviado de la línea
-- (los dos extremos no, para que los recorridos queden unidos).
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
    local gv = V.out
    local pulse = 0.9 + 0.1 * sin(now * 13)
    hud.glow(gv.X(80), gv.Y(41), (strong and 44 or 34) * S * pulse,
             rgba(cg[1], cg[2], cg[3], 0.28), rgba(cg[1], cg[2], cg[3], 0.10))
    hud.glow(V.str.X(110), V.str.Y(30), (strong and 40 or 30) * S * pulse,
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
-- Los dos huecos bajo la placa superior, entre la placa del ki y el emblema:
--   cuadro VERDE (junto al emblema): los modificadores de estado (ataque, velocidad, defensa, ki);
--   cuadro MORADO (entre la placa del ki y el verde): el equipo, en los modos por equipos (Tag, 5VS5).
local kStatName = { "attack", "speed", "defence", "ki" }
local kStatLetter = { "A", "S", "D", "K" }
local kStatColour = { { 232, 70, 52 }, { 70, 200, 255 }, { 120, 150, 255 }, { 255, 210, 60 } }
local ZONE_Y0, ZONE_Y1 = 38.8, 49.8 -- alto de los dos cuadros (px de la captura)

-- Modificadores de estado: 4 casillas siempre visibles; apagadas sin efecto, con flecha verde si suben y roja si bajan.
local function draw_status(hud, v, f)
    local x0, pitch, w = 122.5, 10.9, 9.4
    for k = 1, 4 do
        local st = f.status and f.status[kStatName[k]] or 0
        local c = kStatColour[k]
        local x = x0 + (k - 1) * pitch
        local y0, y1 = ZONE_Y0, ZONE_Y1 - 0.8
        local on = st ~= 0
        quad(hud, v, x + 1.2, y0, x + w + 1.2, y0, x + w, y1, x, y1, rgba(8, 16, 36, on and 0.88 or 0.55))
        path(hud, v, { x + 1.2, y0, x + w + 1.2, y0, x + w, y1, x, y1 },
             rgba(c[1], c[2], c[3], st > 0 and 0.95 or st < 0 and 0.6 or 0.25), 0.8, true)
        hud.text(v.X(x + w / 2 + 0.5), v.Y(y1 - 2.2), kStatLetter[k],
                 on and rgba(255, 255, 255, 1) or rgba(150, 160, 175, 0.55), 6.6 * S, "center", { baseline = true, font = "ui" })
        if on then -- flecha: arriba verde, abajo roja
            local up = st > 0
            local ax, ay = x + w - 1.2, up and y0 + 2.2 or y1 - 2.2
            local d = up and -1 or 1
            poly(hud, v, { ax, ay + d * 1.7, ax + 1.7, ay - d * 1.3, ax - 1.7, ay - d * 1.3 },
                 up and rgba(92, 255, 122, 1) or rgba(255, 75, 58, 1))
        end
    end
end

-- Equipo, sobre el panel original del juego. Solo con Lua no se puede ocultar ese panel (icono con su vida, barra del Tag), así
-- que se TAPA: mis piezas se dibujan encima, en el mismo sitio, bajo la placa del ki. Medidas sobre la captura del juego
-- (unidades del HUD, contadas desde el borde de la pantalla; el lado derecho está unos 10 más hacia dentro):
--   - tres bloques de acero tapan lo que el original dibuja: la vida y la sombra (arriba a la derecha de la cabeza), la flecha
--     de cambio y la segunda barra (bajo la cabeza);
--   - entre ellos queda una VENTANA con marco que deja ver la barra del Tag original (el Lua no puede leer ese valor, así que
--     no se puede redibujar; se puede tapar también con el ajuste);
--   - bajo la bandeja, una fila con todos los miembros: cara y barra de vida verde de hp / hp_max (el original: 30 * hp / max
--     píxeles). Borde cian el que pelea, amarillo con punta el que entraría con el cambio, gris los caídos.
-- Ajustes "Equipo: ajuste X / Y" para clavarlo si en tu pantalla el original queda un poco distinto.
local TRAY = { l = 6, r = 146, a0 = 66, a1 = 77, b1 = 85, win0 = 76, win1 = 120, rshift = 10, cy = 86.5, cs = 9.5 }
local TEAM_HEAD = 1.0 -- zoom del recorte de la cabeza en hud.portrait (1: el tamaño propio de la cabeza)

local function tray_map(hud, right)
    local sh = bt3.setting("team_x") + (right and TRAY.rshift or 0)
    local oy = bt3.setting("team_y")
    return function(x)
        x = x + sh
        return right and (hud.w - x) or x
    end, oy
end

local function tray_rect(hud, X, oy, x0, y0, x1, y1, ctop, cbot)
    local a, b = X(x0), X(x1)
    hud.gradient(min(a, b), y0 + oy, abs(b - a), y1 - y0, ctop, ctop, cbot, cbot)
end

local function tray_frame(hud, X, oy, x0, y0, x1, y1, colour, th)
    local a, b = X(x0), X(x1)
    hud.rect(min(a, b), y0 + oy, abs(b - a), y1 - y0, colour, th)
end

-- los bloques que tapan el panel original (van ANTES de las placas, que quedan por encima)
local function draw_team_cover(hud, right, f)
    if min(f.count or 1, 5) < 2 then return end
    local X, oy = tray_map(hud, right)
    local ctop, cbot = rgba(118, 146, 164, 1), rgba(78, 116, 136, 1)
    local edge = rgba(24, 40, 50, 0.9)
    local th = 0.8 * S
    local T = TRAY
    local keep = bt3.setting("team_tag")
    tray_rect(hud, X, oy, T.win0, T.a0, T.r, T.a1, ctop, cbot)  -- vida y sombra, a la derecha de la cabeza
    tray_frame(hud, X, oy, T.win0, T.a0, T.r, T.a1, edge, th)
    if keep then
        tray_rect(hud, X, oy, T.l, T.a1, T.win0, T.b1, ctop, cbot) -- flecha de cambio y segunda barra, bajo la cabeza
        tray_rect(hud, X, oy, T.win1, T.a1, T.r, T.b1, ctop, cbot)
        tray_frame(hud, X, oy, T.l, T.a1, T.win0, T.b1, edge, th)
        tray_frame(hud, X, oy, T.win1, T.a1, T.r, T.b1, edge, th)
        tray_frame(hud, X, oy, T.win0, T.a1, T.win1, T.b1, rgba(190, 200, 212, 0.95), 0.9 * S) -- marco de la ventana del Tag
    else
        tray_rect(hud, X, oy, T.l, T.a1, T.r, T.b1, ctop, cbot)
        tray_frame(hud, X, oy, T.l, T.a1, T.r, T.b1, edge, th)
    end
end

-- la fila de miembros bajo la bandeja (va DESPUÉS de las placas)
local function draw_team_cards(hud, side, right, f, now)
    local count = min(f.count or 1, 5)
    if count < 2 then return end
    local X, oy = tray_map(hud, right)
    local s, gap = TRAY.cs, 2.4
    local y0 = TRAY.cy + oy
    local barH = 2.2
    for i = 1, count do
        local m = f.members and f.members[i]
        local present = m and m.present
        local rx = TRAY.l + 4 + (i - 1) * (s + gap)
        local xa, xb = X(rx), X(rx + s)
        local x = min(xa, xb)
        local hp, hpMax = m and m.hp or 0, (m and (m.hp_max or 0) > 0) and m.hp_max or 10000
        local dead = present and hp <= 0
        local isActive = i == (f.active or 1)
        local isNext = (not isActive) and i == f.next and present and not dead

        hud.fill(x, y0, s, s, rgba(8, 14, 30, present and 0.92 or 0.5), 1.0)
        if present then
            hud.portrait(side, x, y0, s, s, {
                member = i, head = TEAM_HEAD, band = dead and "grey" or "colour",
                tint = rgba(255, 255, 255, dead and 0.55 or 1),
            })
            if dead then hud.fill(x, y0, s, s, rgba(0, 0, 0, 0.35), 1.0) end
        end
        local bc
        if isActive then
            local k = 0.8 + 0.2 * sin(now * 6)
            bc = rgba(110 * k + 30, 230 * k + 20, 255, 1)
        elseif isNext then bc = rgba(255, 220, 70, 1)
        elseif dead then bc = rgba(90, 96, 110, 0.9)
        else bc = rgba(160, 175, 195, present and 0.85 or 0.35) end
        hud.path({ { x, y0 }, { x + s, y0 }, { x + s, y0 + s }, { x, y0 + s } }, bc, (isActive or isNext) and 1.3 or 0.8, true)
        if isNext then -- punta amarilla en la esquina: el siguiente en entrar
            local cx = right and x or x + s
            local d = right and 1 or -1
            hud.poly({ { cx, y0 }, { cx + d * 3.5, y0 }, { cx, y0 + 3.5 } }, rgba(255, 220, 70, 1))
        end
        -- barra de vida: hp / hp_max
        local by = y0 + s + 1
        hud.fill(x, by, s, barH, rgba(6, 30, 22, present and 1 or 0.4), 0.6)
        if present and hp > 0 then
            hud.fill(x, by, s * clamp01(hp / hpMax), barH, rgba(40, 205, 55, 1), 0.6)
        end
    end
end

-- ------------------------------------------------------------------------------------------------- bandeja del equipo
-- Con la carga del relevo del juego (f.switch_gauge) el equipo deja de ser un parche sobre el panel original y pasa a ser un
-- ACCESORIO del marco: una cuña de acero más oscura que sale por debajo de la cabeza y de la placa del ki. Se dibuja ANTES
-- que el marco, así que el marco la tapa por arriba (de ahí asoma) y le echa su sombra. Tapa del todo el panel del juego
-- (sin ventana: su barra del Tag ya no se ve) y lleva dentro su propia barra de relevo y la fila de miembros.
-- Medidas en unidades del HUD desde el borde de la pantalla; el lado derecho es el espejo exacto del izquierdo (el panel del
-- juego queda 10 más hacia dentro a la derecha, pero la cuña ya lo cubre de sobra).
local ACC = {
    x0 = 3, x1 = 160, x1b = 157, top = 58, yl = 101, yr = 90, -- la cuña (su borde de arriba queda bajo el marco)
    cx = 8, cy = 82.5, cs = 9, gap = 2.6,                        -- la fila de miembros
    mx0 = 96, mx1 = 152, my0 = 67.5, my1 = 86, lean = 2.2,       -- el módulo de la barra de relevo
}
local RELAY = { -- barra de relevo (cian) y su "listo"
    top = { 132, 236, 255 }, bot = { 38, 138, 255 }, fullTop = { 255, 250, 205 }, fullBot = { 255, 205, 60 },
}

local function acc_view(hud, right)
    local sh, oy = bt3.setting("team_x"), bt3.setting("team_y")
    return {
        X = function(x) x = x + sh; return right and (hud.w - x) or x end,
        Y = function(y) return y + oy end,
    }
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

    -- hueco en el acero (más oscuro, con el borde de abajo iluminado)
    tray_fill(hud, v, { x0 + ln, y0, x1 + ln, y0, x1, y1, x0, y1 }, rgba(14, 26, 36, 0.95))
    tray_path(hud, v, { x0 + ln, y0, x1 + ln, y0, x1, y1, x0, y1 }, rgba(8, 16, 24, 0.95), 0.9, true)
    tray_path(hud, v, { x0, y1 + 0.6, x1, y1 + 0.6, x1 + 0.9, y1 - 2.4 }, rgba(150, 176, 192, 0.45), 0.6)

    -- rótulo
    local loc = bt3.locale()
    local label = (loc == "es") and "RELEVO" or (loc == "pt") and "REVEZAMENTO" or "TAG"
    local lc = full and rgba(255, 226, 96, 1) or rgba(150, 190, 214, 0.95)
    hud.text(v.X(x0 + 3.6), v.Y(y0 + 7.4), label, lc, 7.4, right and "right" or "left", { baseline = true, font = "ui" })

    -- la barra
    local bx0, bx1, by0, by1 = x0 + 3.2, x1 - 14, y0 + 10, y1 - 3.2
    local bl = 1.6
    slant_bar(hud, v, bx0, bx1, by0, by1, bl, rgba(5, 14, 26, 1), rgba(10, 26, 44, 1))
    if g > 0.004 then
        local xf = lerp(bx0, bx1, g)
        local ct = full and RELAY.fullTop or RELAY.top
        local cb = full and RELAY.fullBot or RELAY.bot
        slant_bar(hud, v, bx0, xf, by0, by1, bl, rgba(ct[1] * pulse, ct[2] * pulse, ct[3] * pulse, 1),
                  rgba(cb[1] * pulse, cb[2] * pulse, cb[3] * pulse, 1))
        if not full then -- borde brillante en el frente de la carga
            tray_path(hud, v, { xf + bl, by0, xf, by1 }, rgba(235, 250, 255, 0.9), 0.9)
        end
    end
    for k = 1, 4 do -- 5 tramos
        local xm = lerp(bx0, bx1, k / 5)
        tray_path(hud, v, { xm + bl, by0, xm, by1 }, rgba(3, 12, 24, 0.75), 0.6)
    end
    tray_path(hud, v, { bx0 + bl, by0, bx1 + bl, by0, bx1, by1, bx0, by1 }, rgba(2, 8, 16, 0.9), 0.7, true)
    if full then -- lista: resplandor
        hud.glow((v.X(bx0) + v.X(bx1)) / 2, v.Y((by0 + by1) / 2), 30, rgba(255, 220, 90, 0.26 * pulse), rgba(255, 200, 60, 0.1 * pulse))
    end

    -- flechas
    local ic = full and rgba(255, 226, 96, pulse) or rgba(120, 190, 235, 0.85)
    relay_icon(hud, v, x1 - 6.2, (by0 + by1) / 2, ic)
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
    local v = acc_view(hud, right)
    local A = ACC
    tray_poly(hud, v, { A.x0, A.top, A.x1, A.top, A.x1b, A.yr, A.x0, A.yl })
    tray_path(hud, v, { A.x1, A.top, A.x1b, A.yr, A.x0, A.yl, A.x0, 70 }, rgba(24, 40, 50, 0.9), 1.0)
    tray_path(hud, v, { A.x1 - 1.2, 64, A.x1b - 1.2, A.yr - 1.4 }, rgba(190, 206, 220, 0.28), 0.6) -- canto iluminado
    if not exploding then tray_shadow(hud, V) end
    tray_rivet(hud, v, 150, 66)
    tray_rivet(hud, v, 150, 88)
    tray_rivet(hud, v, 7, 96)
    draw_relay(hud, v, right, f, now)
    draw_members(hud, v, side, right, f, now)
end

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
    local cx, cy = OXc + EMB.x * S, (EMB.y - UP) * S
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
-- Cuando acaba la explosión de la barra, el marco entero (cabeza, retrato, placas, celdas de vida y de ki, iconos)
-- salta en pedazos: cada pieza se dibuja con un "hud" intermedio que mueve, gira y desvanece todo lo que se le pinta.
local FRAME_AT, FRAME_LIFE = EXP.chain + EXP.life, 1.15

-- centro (px de la captura), vista, velocidad (px/s), giro (rad/s) y retraso (s) de cada pieza
local FR = {
    head   = { c = { 38, 42 },  z = "out", vx = -70, vy = -150, w = -5.5, d = 0.00 },
    blast  = { c = { 32, 55 },  z = "out", vx = -90, vy = 40,   w = 7,    d = 0.05 },
    window = { c = { 38, 38 },  z = "out", vx = 20,  vy = -190, w = 0,    d = 0.02 }, -- la imagen no gira: no se puede rotar
    ptop   = { c = { 110, 30 }, z = "str", vx = 110, vy = -170, w = 3.5,  d = 0.08 },
    pki    = { c = { 80, 42 },  z = "out", vx = 50,  vy = 70,   w = -4.5, d = 0.10 },
    cells  = { c = { 146, 25 }, z = "inn", vx = 140, vy = -210, w = 9,    d = 0.14 },
    -- la bandeja del equipo (su centro va en unidades del HUD, no en px de la captura): lleva retratos, que no giran
    tray   = { c = { 80, 80 }, z = "tray", vx = -30, vy = 130, w = 0, d = 0.06 },
    -- los 4 iconos de estado: se dibujan con la vista "inn", centrados bajo el emblema (x 122.5..164.6, y 38.8..49.8)
    extras = { c = { 143.5, 44.3 }, z = "inn", vx = 0, vy = 110, w = 6, d = 0.12 },
}
for i = 0, KI.n - 1 do -- cada celda de ki es una pieza
    FR["ki" .. i] = {
        c = { KI_CELL[i].x + (KI_CELL[i].lean + KI_CELL[i].w) / 2, (KI_CELL[i].y0 + KI_CELL[i].y1) / 2 }, z = "out",
        vx = (rnd(i * 3 + 1) - 0.5) * 220, vy = -(60 + rnd(i * 3 + 2) * 170), w = (rnd(i * 3 + 3) - 0.5) * 18, d = 0.04 + 0.025 * i,
    }
end

local function fade_colour(c, f)
    if f >= 0.999 then return c end
    return (c & ~0xFF) | floor((c & 0xFF) * f + 0.5)
end

-- un hud que aplica un giro alrededor de (cx, cy), un desplazamiento y un desvanecido a todo lo que se dibuja con él
local function make_proxy(hud, cx, cy, dx, dy, ang, fade)
    local ca, sa = cos(ang), sin(ang)
    local function T(x, y)
        local rx, ry = x - cx, y - cy
        return cx + dx + rx * ca - ry * sa, cy + dy + rx * sa + ry * ca
    end
    local function C(c) return fade_colour(c, fade) end
    local function CL(c)
        if type(c) ~= "table" then return C(c) end
        local o = {}
        for i, k in ipairs(c) do o[i] = C(k) end
        return o
    end
    local function PT(list)
        local o = {}
        for i, p in ipairs(list) do
            local x, y = T(p[1], p[2])
            o[i] = { x, y }
        end
        return o
    end
    local P = {}
    function P.fill(x, y, w, h, col)
        local a1, a2 = T(x, y)
        local b1, b2 = T(x + w, y)
        local c1, c2 = T(x + w, y + h)
        local d1, d2 = T(x, y + h)
        hud.poly({ { a1, a2 }, { b1, b2 }, { c1, c2 }, { d1, d2 } }, C(col))
    end
    function P.line(x1, y1, x2, y2, col, th)
        local a1, a2 = T(x1, y1)
        local b1, b2 = T(x2, y2)
        hud.line(a1, a2, b1, b2, C(col), th)
    end
    function P.disc(x, y, r, col) local a, b = T(x, y); hud.disc(a, b, r, C(col)) end
    function P.circle(x, y, r, col, th) local a, b = T(x, y); hud.circle(a, b, r, C(col), th) end
    function P.glow(x, y, r, c1, c2) local a, b = T(x, y); hud.glow(a, b, r, C(c1), c2 and C(c2) or nil) end
    function P.poly(pts, col) hud.poly(PT(pts), C(col)) end
    function P.path(pts, col, th, closed) hud.path(PT(pts), C(col), th, closed) end
    function P.band(t, b, ct, cb) hud.band(PT(t), PT(b), CL(ct), cb ~= nil and CL(cb) or nil) end
    function P.text(x, y, txt, col, size, align, opts)
        local a, b = T(x, y)
        local o
        if opts then
            o = {}
            for k, val in pairs(opts) do o[k] = val end
            for _, k in ipairs({ "outline", "shadow", "bottom" }) do if o[k] then o[k] = C(o[k]) end end
        end
        hud.text(a, b, txt, C(col), size, align, o)
    end
    function P.portrait(side, x, y, w, h, opts)
        local a, b = T(x, y)
        local o = {}
        for k, val in pairs(opts or {}) do o[k] = val end
        o.tint = C(o.tint or rgba(255, 255, 255, 1))
        if o.window then
            local ddx, ddy = a - x, b - y -- la imagen solo se desplaza
            local w0 = o.window
            o.window = { x0 = w0.x0 + ddx, y0 = w0.y0 + ddy, x1 = w0.x1 + ddx, y1 = w0.y1 + ddy }
        end
        hud.portrait(side, a, b, w, h, o)
    end
    return setmetatable(P, { __index = hud })
end

-- estado de una pieza a los tf segundos: dx, dy, giro, opacidad y segundos desde que salta (nil: ya no existe)
local function piece_state(id, tf, right)
    local f = FR[id]
    local s = tf - f.d
    if s < 0 then return 0, 0, 0, 1, s end -- aún entera
    if s >= FRAME_LIFE then return nil end
    local k = s / FRAME_LIFE
    local dir = right and -1 or 1
    local dx = f.vx * S * dir * s
    local dy = f.vy * S * s + 0.5 * 560 * S * s * s
    local fade = k > 0.55 and (1 - (k - 0.55) / 0.45) or 1
    return dx, dy, f.w * dir * s, fade, s
end

local function sparks(hud, ox, oy, s, seed, n, speed)
    for i = 0, n - 1 do
        local sd = seed + i * 5
        local life = 0.4 + rnd(sd) * 0.45
        if s < life then
            local a = rnd(sd + 1) * 2 * pi
            local sp = (60 + rnd(sd + 2) * 170) * S * speed
            local vx, vy = cos(a) * sp, sin(a) * sp
            local g = 360 * S
            local px, py = ox + vx * s, oy + vy * s + 0.5 * g * s * s
            local qx, qy = px - vx * 0.045, py - (vy + g * s) * 0.045
            local k = s / life
            hud.line(qx, qy, px, py, rgba(255, lerp(250, 70, k), lerp(200, 20, k), 1 - k * k), (2.4 - 1.4 * k) * S)
        end
    end
end

local function draw_frame_explosion(hud, V, right, side, f, an, tf, now)
    local function proxy(id)
        local dx, dy, ang, fade, s = piece_state(id, tf, right)
        if not dx then return nil end
        local fr = FR[id]
        local v = V[fr.z]
        return make_proxy(hud, v.X(fr.c[1]), v.Y(fr.c[2]), dx, dy, ang, fade)
    end
    local function with(id, fn)
        local h = proxy(id)
        if h then fn(h) end
    end

    local hasTray = bt3.setting("team") and f.switch_gauge ~= nil and min(f.count or 1, 5) >= 2
    if hasTray then with("tray", function(h) draw_team_tray(h, V, side, right, f, now, true) end) end
    with("window", function(h) draw_window(h, V, right, side, f, an, now) end)
    with("head", function(h) draw_head(h, V); draw_border(h, V) end)
    with("blast", function(h) draw_blast(h, V, an.blast, f.blast_max or 0, now) end)
    with("ptop", function(h) draw_plate_top(h, V) end)
    with("pki", function(h) draw_plate_ki(h, V) end)
    with("cells", function(h) draw_cells(h, V.inn, 0) end)
    draw_ki(hud, V.out, an, f, now, function(i) return proxy("ki" .. i) end)
    if bt3.setting("extras") then with("extras", function(h) draw_status(h, V.inn, f) end) end

    -- destello grande al empezar y fogonazo con chispas en cada pieza al saltar
    local hv = V.out
    local hx, hy = hv.X(FR.head.c[1]), hv.Y(FR.head.c[2])
    if tf < 0.3 then
        local k = 1 - tf / 0.3
        hud.glow(hx, hy, 95 * S * (0.7 + 0.5 * (1 - k)), rgba(255, 250, 225, 0.9 * k), rgba(255, 150, 50, 0.5 * k))
    end
    if tf < 0.7 then
        local k = tf / 0.7
        hud.circle(hx, hy, (10 + 150 * k) * S, rgba(255, 215, 130, 1 - k), (4.5 - 3.5 * k) * S)
    end
    local seed = 0
    for id, fr in pairs(FR) do
        seed = seed + 17
        local s = tf - fr.d
        if s > 0 and s < 0.6 and (id ~= "tray" or hasTray) then
            local v = V[fr.z]
            local px, py = v.X(fr.c[1]), v.Y(fr.c[2])
            if s < 0.2 then
                local k = 1 - s / 0.2
                hud.glow(px, py, 34 * S * (1.3 - 0.5 * k), rgba(255, 245, 205, 0.9 * k), rgba(255, 140, 40, 0.45 * k))
            end
            sparks(hud, px, py, s, 300 + #id * 11 + seed, 8, 1)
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
    local V = right and VR or VL
    local hpMax = (f.hp_max or 0) > 0 and f.hp_max or 10000
    local hp = min(max(f.hp or 0, 0), hpMax)
    track(an, f, hp, now)

    -- sin vida: primero explota la barra y, cuando acaba, explota el marco entero
    local tf = (hp <= 0 and an.expAt) and (now - an.expAt - FRAME_AT) or nil
    if tf and tf >= 0 then
        if not an.boomed then -- el sonido suena una sola vez, justo cuando salta el marco
            an.boomed = true
            if bt3.setting("boom") then bt3.audio("boom" .. side, "explosion.wav", false, bt3.setting("boom_vol") / 100) end
        end
        if tf < FRAME_LIFE + 0.35 then
            V.tray = acc_view(hud, right) -- (la vista de la bandeja, para la pieza "tray")
            draw_frame_explosion(hud, V, right, side, f, an, tf, now)
        end
        return
    end

    -- Equipo (Tag / 5VS5). Con la carga del relevo del juego: una bandeja propia bajo el marco, con su barra de relevo.
    -- Sin ese dato (puerto sin actualizar): se tapa el panel del juego y se deja una ventana para su barra del Tag.
    local ownTray = f.switch_gauge ~= nil
    if bt3.setting("team") then
        if ownTray then draw_team_tray(hud, V, side, right, f, now, false) else draw_team_cover(hud, right, f) end
    end

    -- de abajo arriba: fondo del personaje > retrato > marco metálico con todas sus piezas
    draw_window(hud, V, right, side, f, an, now)
    draw_head(hud, V)
    draw_blast(hud, V, an.blast, f.blast_max or 0, now)
    draw_plate_top(hud, V)
    draw_plate_ki(hud, V)
    local left = draw_health(hud, V.str, an, hp, hpMax, now)
    draw_border(hud, V)
    draw_cells(hud, V.inn, left)
    draw_ki(hud, V.out, an, f, now)
    if bt3.setting("lightning") then
        -- rayos azules con el ki al máximo (azul): mientras se carga el poder máximo y, una vez activado el modo potenciado,
        -- durante todo el estado (se quedan aunque se suelte la carga) hasta que termina; con el amarillo lleno no hay
        local kiMax = (f.ki_max or 0) > 0 and f.ki_max or 100000
        local powered = f.powered_up and true or false
        local full = powered or (f.ki or 0) >= kiMax - 1
        local blueCharge = f.charging and ((f.max_power or 0) > 0 or powered)
        if powered or (full and blueCharge) then draw_lightning(hud, V, now, true, true) end
    end
    if bt3.setting("extras") then draw_status(hud, V.inn, f) end
    if bt3.setting("team") and not ownTray then draw_team_cards(hud, side, right, f, now) end
end

return {
    name = "Infinite World HUD",
    version = "2.6.0",
    author = "Dragon LR",
    description = "El HUD de Dragon Ball Z: Infinite World: placas de acero hasta el borde de la pantalla, retrato, barra de vida verde, "
        .. "5 celdas de ki que se cargan de abajo arriba, barras de vida verdes con la penúltima amarilla y la última roja (explotan al vaciarse), barra de blast en la curva bajo el retrato y el emblema central con el infinito (o el tiempo).",
    settings = {
        { id = "opacity", label = "Opacidad", type = "slider", min = 30, max = 100, step = 5, default = 100 },
        { id = "lift", label = "Subir el HUD", type = "slider", min = 0, max = 16, step = 1, default = 11,
          tip = "Cuánto sube el HUD hacia el borde superior de la pantalla." },
        { id = "timer_y", label = "Reloj: ajuste vertical", type = "slider", min = -8, max = 8, step = 1, default = 0,
          tip = "Mueve el número del reloj dentro del círculo, por si en tu fuente queda alto o bajo (cada punto = 0.25 unidades). Positivo: hacia abajo." },
        { id = "timer", label = "Tiempo en el emblema", type = "toggle", default = true,
          tip = "Apagado: el emblema muestra siempre el infinito y el temporizador del juego se queda como está." },
        { id = "portraits", label = "Mostrar retratos", type = "toggle", default = true },
        { id = "portrait_zoom", label = "Tamaño del retrato", type = "slider", min = 60, max = 150, step = 5, default = 90,
          tip = "Encuadre del retrato dentro de su ventana." },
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
          tip = "Ataque, velocidad, defensa y ki (A, S, D, K) bajo la barra de vida, junto al emblema: flecha verde si suben, roja si bajan." },
        { id = "team", label = "Equipo (Tag / 5VS5)", type = "toggle", default = true,
          tip = "En los modos por equipos: una bandeja bajo el marco, como accesorio, con todos los miembros (cara y vida) y la barra de relevo propia. Tapa el panel del juego." },
        { id = "team_tag", label = "Equipo: dejar ver la barra del Tag", type = "toggle", default = true,
          tip = "Solo si el puerto no da la carga del relevo (switch_gauge): deja una ventana donde se ve la barra del Tag del juego. Con el puerto actualizado se usa la barra propia y este ajuste no hace nada." },
        { id = "team_x", label = "Equipo: ajuste horizontal", type = "slider", min = -30, max = 30, step = 1, default = 0,
          tip = "Mueve el panel de equipo: positivo, hacia el centro de la pantalla; negativo, hacia el borde." },
        { id = "team_y", label = "Equipo: ajuste vertical", type = "slider", min = -20, max = 20, step = 1, default = 0,
          tip = "Positivo: hacia abajo; negativo: hacia arriba." },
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

        S = hud.h / REF_H
        OXc = (hud.w - REF_W * S) / 2
        UP = bt3.setting("lift")
        -- las piezas del extremo se empujan hasta que la punta de la cabeza queda a 3 unidades del borde de la imagen
        DX = max(0, (OXc + 7 * S - 3) / S)
        alphaAll = clamp01((now - enterAt) / 0.2) * bt3.setting("opacity") / 100

        hud.hide_game("gauges")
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
