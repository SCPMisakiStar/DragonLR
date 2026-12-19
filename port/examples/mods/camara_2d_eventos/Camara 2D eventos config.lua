-- Cámara 2D: cámara lateral al estilo Dragon Ball Z: Infinite World.
-- En cámara compartida, los dos luchadores se ven de perfil a cada lado y la cámara se aleja para encuadrarlos.
-- Si se separan demasiado, la pantalla se divide y cada mitad sigue a su propio luchador, siempre en 2D.
-- Al acercarse, las vistas se reúnen. Sin inclinación ni giro vertical.
--
-- Cómo funciona (docs/port/mods.md, "cam"): solo cambia la cámara que se DIBUJA (pos, rot, zoom). Los controles del
-- juego siguen yendo según SU cámara (arriba = hacia el rival), no según esta. Los cortes de técnicas, transformaciones
-- y cámaras fijas se dejan tal cual los hace el juego.
--
-- Convención de la vista (la misma que usa modern_camera): con pitch y roll a 0, la cámara mira hacia
-- (sin yaw, 0, cos yaw) y su derecha es (cos yaw, 0, -sin yaw). +Y es hacia abajo.

local pi = math.pi
local sin, cos, sqrt, abs, atan2, max, min = math.sin, math.cos, math.sqrt, math.abs, math.atan, math.max, math.min
local function clamp(v, a, b) return v < a and a or v > b and b or v end
local function wrap(a)
    while a > pi do a = a - 2 * pi end
    while a < -pi do a = a + 2 * pi end
    return a
end

-- proyección del juego: distancia focal 433, mitad de la altura de la imagen 224 (src/battle/btl_cam.c)
local TAN_V = 224 / 433
local aspect = 16 / 9 -- se corrige en on_hud con la imagen real

local sides = { {}, {} }
-- Lo que las dos cámaras (la del lado 1 y la del lado 2) tienen que decidir IGUAL: de qué lado de la pantalla queda cada
-- luchador. El juego construye las dos vistas y enseña la que tiene la prioridad (cambia según quién ataca); si cada una
-- eligiera por su cuenta, J1 saldría a un lado en una y al otro en la otra.
local shared = { yaw = nil, baseYaw = nil, avoid = false, splitYaw = nil, leftSide = 1 }

local function reset_all()
    sides[1], sides[2] = {}, {}
    shared.yaw, shared.baseYaw, shared.avoid, shared.splitYaw, shared.leftSide = nil, nil, false, nil, 1
end

return {
    name = "Cámara 2D",
    version = "1.8",
    author = "",
    description = "Cámara lateral 2D: encuadra a ambos luchadores en una vista compartida y divide la pantalla "
        .. "automáticamente cuando se alejan; cada mitad sigue a su jugador. Los controles siguen yendo según la "
        .. "cámara del juego.",
    settings = {
        { id = "fill", label = "Separación en pantalla", type = "slider", min = 40, max = 95, step = 1, default = 70,
          tip = "Cuánto del ancho de la pantalla ocupa la distancia entre los luchadores (95: casi en las esquinas)." },
        { id = "near", label = "Distancia mínima", type = "slider", min = 40, max = 160, step = 1, default = 100,
          tip = "Lo cerca que puede llegar la cámara, respecto a la distancia normal del juego (100 %)." },
        { id = "far", label = "Distancia máxima", type = "slider", min = 200, max = 6000, step = 100, default = 3000,
          tip = "Lo lejos que puede ir la cámara (% de la distancia normal). Si hace falta más, amplía la imagen (zoom)." },
        { id = "height", label = "Altura de la cámara", type = "slider", min = -50, max = 50, step = 1, default = 0,
          tip = "Más arriba (+) o más abajo (-), en % de la altura de un luchador." },
        { id = "smooth", label = "Suavidad", type = "slider", min = 0, max = 100, step = 1, default = 60,
          tip = "0: la cámara sigue al instante. 100: se mueve despacio." },
        { id = "sides", label = "Posición de los luchadores", type = "choice",
          choices = { "Libre (se cruzan en pantalla)", "Jugador 1 a la izquierda", "Jugador 1 a la derecha" }, default = 1,
          tip = "Libre: cada luchador se queda en el lado donde está y cambian si se cruzan, como en un juego 2D. "
              .. "Las otras dos: lado fijo; si se cruzan la cámara da la vuelta." },
        { id = "split_far", label = "Separar pantalla", type = "slider", min = 500, max = 10000, step = 100, default = 3000,
          tip = "La pantalla se divide cuando la distancia supera este porcentaje de la altura de un luchador." },
        { id = "split_near", label = "Unir pantalla", type = "slider", min = 300, max = 9500, step = 100, default = 2000,
          tip = "La pantalla vuelve a ser compartida al acercarse por debajo de este porcentaje. Debe ser menor que Separar pantalla." },
        { id = "split_zoom", label = "Zoom de cámaras divididas", type = "slider", min = 25, max = 100, step = 5, default = 100,
          tip = "25: imagen mucho más alejada; 100: zoom normal. Solo afecta a las cámaras divididas." },
        { id = "flip", label = "Invertir izquierda y derecha", type = "toggle", default = false,
          tip = "Por si en tu pantalla los lados salen al revés." },
        { id = "collide", label = "Evitar el escenario", type = "toggle", default = false,
          tip = "Activa la colisión nativa con el escenario. Si una pared bloquea la vista cerca de ambos luchadores, la cámara prueba el lado opuesto (giro de 180°). Solo detecta geometría con colisión." },
        { id = "cinematic_2d", label = "Mantener cámara 2D en eventos cinemáticos", type = "toggle", default = true,
          tip = "Activado: mantiene la cámara lateral 2D durante técnicas, transformaciones y cámaras guionadas. Desactivado: esos eventos usan la cámara original del juego." },
        { id = "grab_2d", label = "Mantener cámara 2D en agarres", type = "toggle", default = true,
          tip = "Activado: los agarres y lanzamientos mantienen la cámara lateral 2D. Desactivado: usan la cámara original del juego. Es independiente de la opción de eventos cinemáticos." },
    },

    on_frame = function(game)
        local wantSplit = false
        local leftSide = 1
        if game.battle and not game.online then
            local fighters = game.fighters
            local f1, f2 = fighters and fighters[1], fighters and fighters[2]
            if f1 and f2 and f1.pos and f2.pos then
                local dx, dz = f2.pos.x - f1.pos.x, f2.pos.z - f1.pos.z
                local sep = sqrt(dx * dx + dz * dz)
                local h1, h2 = tonumber(f1.height), tonumber(f2.height)
                -- height is read natively from each fighter camera target; retain a conservative fallback for old APIs.
                local h = max(((h1 and h1 > 0 and h1 or 1) + (h2 and h2 > 0 and h2 or 1)) * 0.5, 1)
                local far = bt3.setting("split_far")
                local near = min(bt3.setting("split_near"), far - 100)
                -- Umbral doble: evita alternar entre una y dos vistas justo en el límite.
                wantSplit = game.split and sep > h * near / 100 or (not game.split and sep > h * far / 100)
                local splitYaw = shared.splitYaw or shared.yaw
                if splitYaw then
                    -- La izquierda/derecha se mide sobre el eje horizontal de la cámara 2D.
                    -- Al cruzarse, se intercambian las mitades para que cada jugador siga estando junto a su cámara.
                    local rx, rz = cos(splitYaw), -sin(splitYaw)
                    local x1 = f1.pos.x * rx + f1.pos.z * rz
                    local x2 = f2.pos.x * rx + f2.pos.z * rz
                    local margin = h * 0.12 -- pequeña histéresis para que no parpadeen las mitades al cruzarse
                    if x2 - x1 > margin then
                        leftSide = 1
                    elseif x1 - x2 > margin then
                        leftSide = 2
                    else
                        leftSide = shared.leftSide or 1
                    end
                    shared.leftSide = leftSide
                end
            end
        end
        bt3.split_screen(wantSplit, leftSide)
    end,

    on_hud = function(hud, game)
        if hud.w and hud.h and hud.h > 0 then aspect = hud.w / hud.h end
        -- fuera de un combate no queda nada del anterior: el siguiente empieza de cero (J1 donde diga la opción)
        if not game.battle then reset_all() end
    end,

    on_camera = function(cam, game)
        if game.battle == false then reset_all() end
        local c = sides[cam.side]
        -- El juego solicita cámaras especiales durante agarres, técnicas, transformaciones
        -- y otros eventos guionados. Cada grupo tiene su propio ajuste.
        local fighters = game.fighters
        local function is_grab_action(f)
            local id = f and f.action_id or -1
            return id >= 0xB4 and id <= 0xBC or id == 0xBE or id == 0xBF
        end
        local grab_active = is_grab_action(fighters and fighters[1]) or is_grab_action(fighters and fighters[2])
        local keep_grab_2d = bt3.setting("grab_2d")
        local keep_cinematic_2d = bt3.setting("cinematic_2d")
        if cam.cut and ((grab_active and not keep_grab_2d) or (not grab_active and not keep_cinematic_2d)) then
            c.have = false
            return
        end
        local f1, f2 = game.fighters and game.fighters[1], game.fighters and game.fighters[2]
        local own = game.fighters and game.fighters[cam.side]
        if not (f1 and f2 and own and f1.pos and f2.pos and own.pos) then
            c.have = false
            return
        end
        if c.split ~= game.split then
            c.have = false
            c.split = game.split
        end

        local p1, p2 = f1.pos, f2.pos
        local tgt = cam.target
        -- altura de un luchador, a partir de dónde mira la cámara del juego (0.7 de su altura sobre su posición)
        local oy = tgt.y - own.pos.y
        local H = max(abs(oy) / 0.7, 1)
        local gx, gy, gz = cam.pos.x - tgt.x, cam.pos.y - tgt.y, cam.pos.z - tgt.z
        local gameDist = sqrt(gx * gx + gy * gy + gz * gz)

        -- la línea entre los dos (en el suelo) y lo que se ven separados
        local dx, dz = p2.x - p1.x, p2.z - p1.z
        local sep = sqrt(dx * dx + dz * dz)
        local flip = bt3.setting("flip") and pi or 0
        local mode = bt3.setting("sides")

        -- giro de la cámara: la derecha de la vista es la dirección de J1 a J2 (J1 queda a la izquierda).
        -- Hay dos giros posibles (base y base + pi, J1 a un lado o al otro); se elige igual para las dos cámaras:
        --   · "Jugador 1 a la izquierda" / "a la derecha": siempre el mismo, sin mirar nada más;
        --   · "Libre": el más cercano al que había (cambian de lado solo si se cruzan); al empezar, J1 a la izquierda.
        if sep > 1 then
            local base = atan2(-dz, dx) + flip
            if mode == 3 then base = base + pi end
            if mode == 1 and shared.baseYaw then
                if abs(wrap(base + pi - shared.baseYaw)) < abs(wrap(base - shared.baseYaw)) then base = base + pi end
            end
            base = wrap(base)
            local goalYaw
            if game.split then
                -- Congela el eje 2D al dividir: los luchadores pueden cruzarse y sus mitades intercambiarse
                -- sin que la cámara gire para volver a colocar siempre al mismo jugador a la izquierda.
                if not shared.splitYaw then shared.splitYaw = shared.yaw or base end
                goalYaw = shared.splitYaw
            else
                shared.splitYaw = nil
                -- Cambia al lado opuesto si la colisión obliga a acercar la cámara y los luchadores están cerca.
                -- obstacle indica si el trazado nativo del frame anterior chocó con la geometría del escenario.
                -- Al detectar un bloqueo cerca de ambos luchadores, invierte el lado de la cámara 180°.
                if sep < H * 2.8 and cam.obstacle then
                    shared.avoid = true
                elseif sep > H * 3.0 then
                    shared.avoid = false
                end
                goalYaw = wrap(base + (shared.avoid and pi or 0))
                shared.baseYaw = base
            end
            c.goalYaw = goalYaw
            shared.yaw = goalYaw
        end
        if not c.goalYaw then return end
        local yaw = c.goalYaw

        -- encuadre. Para una cámara (look, yaw) cada luchador pide una distancia mínima: que su cuerpo (con margen) quepa
        -- a lo ancho y a lo alto. `fillW` es la fracción del ancho / alto de la imagen que se le permite ocupar.
        local tanH = TAN_V * aspect
        local mW, mV = H * 0.55, H * 0.85
        local function needs(lk, yw, fillW)
            local rx, rz, fx, fz = cos(yw), -sin(yw), sin(yw), cos(yw)
            local out = {}
            for _, p in ipairs({ p1, p2 }) do
                local ox, oz = p.x - lk[1], p.z - lk[3]
                local lat, depth = ox * rx + oz * rz, ox * fx + oz * fz -- a lo ancho y hacia el fondo
                local vy = (p.y + oy) - lk[2]
                -- (zoom 1) distancia que hace falta: A - depth; con zoom z: z * A - depth
                out[#out + 1] = { A = (abs(lat) + mW) / (tanH * fillW), d = depth }
                out[#out + 1] = { A = (abs(vy) + mV) / (TAN_V * fillW), d = depth }
            end
            return out
        end

        -- punto al que mira: entre los dos
        if game.split then
            -- En pantalla dividida cada vista sigue a su propio luchador, con el mismo ángulo lateral 2D.
            local look = {
                own.pos.x,
                own.pos.y + oy - bt3.setting("height") / 100 * H,
                own.pos.z,
            }
            local dmin = gameDist * bt3.setting("near") / 100
            local k = 1 - bt3.setting("smooth") / 100 * 0.9
            if not c.have then
                c.look, c.dist, c.yaw, c.zoom = { look[1], look[2], look[3] }, dmin, yaw, 1
                c.have = true
            else
                for i = 1, 3 do c.look[i] = c.look[i] + (look[i] - c.look[i]) * k end
                c.dist = c.dist + (dmin - c.dist) * k
                c.yaw = wrap(c.yaw + wrap(yaw - c.yaw) * k)
            end
            c.dist = max(c.dist, dmin)
            local fx, fz = sin(c.yaw), cos(c.yaw)
            cam.pos.x = c.look[1] - fx * c.dist
            cam.pos.y = c.look[2]
            cam.pos.z = c.look[3] - fz * c.dist
            cam.zoom = bt3.setting("split_zoom") / 100
            cam.rot.x, cam.rot.y, cam.rot.z = 0, c.yaw, 0
            cam.collide = bt3.setting("collide")
            return
        end

        local look = {
            (p1.x + p2.x) / 2,
            (p1.y + p2.y) / 2 + oy - bt3.setting("height") / 100 * H,
            (p1.z + p2.z) / 2,
        }
        local dmin = gameDist * bt3.setting("near") / 100
        local dmax = dmin * bt3.setting("far") / 100
        local goal = dmin
        for _, n in ipairs(needs(look, yaw, bt3.setting("fill") / 100)) do goal = max(goal, n.A - n.d) end

        -- suavidad: una parte del camino cada vez
        local k = 1 - bt3.setting("smooth") / 100 * 0.9
        if not c.have then
            c.look, c.dist, c.yaw, c.zoom = { look[1], look[2], look[3] }, goal, yaw, 1
            c.have = true
        else
            for i = 1, 3 do c.look[i] = c.look[i] + (look[i] - c.look[i]) * k end
            c.dist = c.dist + (goal - c.dist) * k
            c.yaw = wrap(c.yaw + wrap(yaw - c.yaw) * k)
        end

        -- garantía: con la posición y el giro que ha dejado la suavidad, los dos tienen que verse. Si no, la cámara se
        -- aleja en el acto (el suavizado solo retrasa el acercarse, nunca el alejarse)
        local hard = needs(c.look, c.yaw, 0.97)
        for _, n in ipairs(hard) do c.dist = max(c.dist, n.A - n.d) end
        c.dist = max(c.dist, dmin)
        -- más lejos de la distancia máxima no se aleja: se amplía la imagen (zoom < 1) lo que falte
        local z = 1
        if c.dist > dmax then
            c.dist = dmax
            for _, n in ipairs(hard) do z = min(z, (dmax + n.d) / n.A) end
            z = clamp(z, 0.25, 1)
        end
        if z < c.zoom then c.zoom = z else c.zoom = c.zoom + (z - c.zoom) * k end -- (ensancha en el acto, recupera suave)

        local fx, fz = sin(c.yaw), cos(c.yaw) -- hacia dónde mira
        cam.pos.x = c.look[1] - fx * c.dist
        cam.pos.y = c.look[2]
        cam.pos.z = c.look[3] - fz * c.dist
        cam.zoom = c.zoom
        cam.rot.x, cam.rot.y, cam.rot.z = 0, c.yaw, 0
        cam.collide = bt3.setting("collide")
    end,
}
