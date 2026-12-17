-- Dragon Ball Legends-style portrait battle camera.
-- Requests Android portrait only while a battle is active; the launcher and menus stay landscape.
local sqrt = math.sqrt
local sin = math.sin
local cos = math.cos
local pi = math.pi
local clamp = function(v, lo, hi) return v < lo and lo or v > hi and hi or v end
local lerp = function(a, b, t) return a + (b - a) * t end
local state = {}
return {
    name = "Dragon Ball Legends Camera",
    version = "1.2",
    author = "Alxcs",
    description = "Portrait battles with a low rear-follow camera locked to Player 1. Menus remain landscape.",
    settings = {
        { id = "vertical", label = "Vertical battles", type = "toggle", default = true,
          tip = "Rotate the game to portrait only during battles." },
        { id = "framing", label = "Fighter framing", type = "slider", min = 70, max = 130, step = 5, default = 100,
          tip = "Lower values show more of the arena and keep the opponent visible at greater distances." },
        { id = "follow", label = "Camera follow", type = "slider", min = 10, max = 100, step = 5, default = 65,
          tip = "How quickly the camera follows Player 1." },
        { id = "height", label = "Camera height", type = "slider", min = -30, max = 30, step = 5, default = 0,
          tip = "Raise or lower the camera behind Player 1." },
    },
    on_frame = function(game)
        bt3.portrait(bt3.setting("vertical") and game.battle == true)
    end,
    on_camera = function(cam, game)
        -- Camera sides are one-based in Lua (1 = Player 1, 2 = Player 2).
        -- The old check for side 0 meant this callback never changed either view.
        if cam.side ~= 1 then return end
        if not game.battle or not game.fighters or not game.fighters[1] or not game.fighters[2] then
            state[1] = nil
            return
        end
        if cam.cut then state[1] = nil; return end

        local a, b = game.fighters[1], game.fighters[2]
        local ap, bp = a.pos, b.pos
        if not ap or not bp then return end

        local yaw = a.yaw or cam.rot.y
        local dx, dy, dz = bp.x - ap.x, bp.y - ap.y, bp.z - ap.z
        local separation = sqrt(dx * dx + dy * dy + dz * dz)
        local bodyHeight = math.max(1, a.height or 18)
        local distance = clamp(10.5 + math.max(0, separation - 8) * 0.045, 10.5, 15.0)
        local lift = bt3.setting("height") * 0.035

        -- In the game's axes +Y points down. Put the eye just below the fighter's
        -- shoulder/head line, directly behind his facing direction (not above him).
        local want = {
            x = ap.x - sin(yaw) * distance,
            y = ap.y - bodyHeight * 0.56 - lift,
            z = ap.z - cos(yaw) * distance,
        }

        -- Zoom out to retain the opponent in the narrow portrait frame, without
        -- moving the camera toward the midpoint or losing Player 1.
        local distanceZoom = 1.0 / (1.0 + math.max(0, separation - 7.0) * 0.055)
        local framing = bt3.setting("framing") / 100
        local zoom = clamp(distanceZoom * framing, 0.38, 1.30)

        local s = state[1]
        local k = 0.08 + bt3.setting("follow") / 100 * 0.42
        if not s then
            s = { x = want.x, y = want.y, z = want.z, yaw = yaw }
            state[1] = s
        else
            s.x = lerp(s.x, want.x, k)
            s.y = lerp(s.y, want.y, k)
            s.z = lerp(s.z, want.z, k)
            local turn = (yaw - s.yaw + pi) % (2 * pi) - pi
            s.yaw = s.yaw + turn * k
        end

        cam.pos.x, cam.pos.y, cam.pos.z = s.x, s.y, s.z
        cam.rot.x, cam.rot.y, cam.rot.z = -0.07, s.yaw, 0
        cam.zoom = zoom
        cam.collide = true
    end,
}
