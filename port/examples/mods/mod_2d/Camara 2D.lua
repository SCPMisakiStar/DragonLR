-- Cámara 2D: cámara lateral al estilo Dragon Ball Z: Infinite World.
-- Los dos luchadores se ven siempre de perfil, uno a cada lado de la pantalla (cerca de las esquinas cuando están
-- lejos), con la cámara fija en el plano perpendicular a la línea que los une. Cuando se separan, la cámara se aleja
-- para que quepan los dos; cuando se acercan, vuelve a su distancia normal. Sin inclinación ni giro vertical.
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
local shared = { yaw = nil, baseYaw = nil, avoid = 0 }

local function reset_all()
    sides[1], sides[2] = {}, {}
    shared.yaw, shared.baseYaw, shared.avoid = nil, nil, 0
end

return {
    name = "Cámara 2D",
    version = "1.0",
    author = "",
    description = "Cámara lateral como la de Dragon Ball Z: Infinite World: los luchadores de perfil, uno a cada "
        .. "lado de la pantalla, y la cámara se aleja cuando se separan. Los controles siguen yendo según la "
        .. "cámara del juego.",
    settings = {
        { id = "fill", label = "Separación en pantalla", type = "slider", min = 40, max = 95, step = 1, default = 78,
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
        { id = "flip", label = "Invertir izquierda y derecha", type = "toggle", default = false,
          tip = "Por si en tu pantalla los lados salen al revés." },
        { id = "collide", label = "Evitar el escenario", type = "toggle", default = false,
          tip = "Mantiene la cámara fuera de las paredes y relieves, pero puede acercarla y dejar a un luchador fuera de la imagen." },
    },

    on_hud = function(hud, game)
        if hud.w and hud.h and hud.h > 0 then aspect = hud.w / hud.h end
        -- fuera de un combate no queda nada del anterior: el siguiente empieza de cero (J1 donde diga la opción)
        if not game.battle then reset_all() end
    end,

    on_camera = function(cam, game)
        if game.battle == false then reset_all() end
        local c = sides[cam.side]
        if cam.cut then
            c.have = false
            return
        end
        local f1, f2 = game.fighters and game.fighters[1], game.fighters and game.fighters[2]
        local own = game.fighters and game.fighters[cam.side]
        if game.split or not (f1 and f2 and own and f1.pos and f2.pos and own.pos) then
            c.have = false
            return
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
            -- Cambia al lado opuesto si la colisión obliga a acercar la cámara y los luchadores están cerca.
            -- obstacle es el trazado del frame anterior: 1 = libre; cerca de 0 = obstáculo junto al personaje.
            if sep < H * 2.4 and (cam.obstacle or 1) < 0.58 then
                shared.avoid = 24
            elseif shared.avoid > 0 then
                shared.avoid = shared.avoid - 1
            end
            local goalYaw = wrap(base + (shared.avoid > 0 and pi or 0))
            c.goalYaw = goalYaw
            shared.baseYaw = base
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
