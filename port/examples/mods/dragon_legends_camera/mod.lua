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
    version = "1.4",
    author = "Alxcs",
    description = "Portrait battles with a low rear-follow camera and Legends-style left/right fighter framing.",
    settings = {
        { id = "vertical", label = "Vertical battles", type = "toggle", default = true,
          tip = "Rotate the game to portrait only during battles." },
        { id = "framing", label = "Camera zoom", type = "slider", min = 90, max = 125, step = 5, default = 110,
          tip = "Higher values reduce the field of view; lower values show more of the arena." },
        { id = "sideOffset", label = "Legends side framing", type = "slider", min = 0, max = 60, step = 5, default = 50,
          tip = "Offsets the camera farther to Player 1's right so Player 1 sits left and the opponent right, like Legends." },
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
        local distance = clamp(10.5 + math.max(0, separation - 8) * 0.035, 10.5, 14.0)
        local lift = bt3.setting("height") * 0.035
        local side = bt3.setting("sideOffset") * 0.12

        -- +Y points down. Keep the eye low and behind Player 1, but move it
        -- modestly to the fighter's right: parallax places Player 1 on screen-left
        -- and the opponent on screen-right, like Dragon Ball Legends.
        local want = {
            x = ap.x - sin(yaw) * distance + cos(yaw) * side,
            y = ap.y - bodyHeight * 0.56 - lift,
            z = ap.z - cos(yaw) * distance - sin(yaw) * side,
        }

        -- Values near 1 keep the game's field of view. Avoid the old strong
        -- distance-based zoom-out, which made the arena and fighters look tiny.
        local distanceZoom = 1.0 / (1.0 + math.max(0, separation - 7.0) * 0.010)
        local framing = bt3.setting("framing") / 100
        local zoom = clamp(distanceZoom * framing, 0.82, 1.18)

        local anchorX = ap.x * 0.30 + bp.x * 0.70
        local anchorZ = ap.z * 0.30 + bp.z * 0.70
        local aimYaw = math.atan2(anchorX - want.x, anchorZ - want.z)

        local s = state[1]
        local k = 0.08 + bt3.setting("follow") / 100 * 0.42
        if not s then
            s = { x = want.x, y = want.y, z = want.z, yaw = yaw, aimYaw = aimYaw }
            state[1] = s
        else
            s.x = lerp(s.x, want.x, k)
            s.y = lerp(s.y, want.y, k)
            s.z = lerp(s.z, want.z, k)
            local turn = (yaw - s.yaw + pi) % (2 * pi) - pi
            s.yaw = s.yaw + turn * k
            local aimTurn = (aimYaw - s.aimYaw + pi) % (2 * pi) - pi
            s.aimYaw = s.aimYaw + aimTurn * k
        end

        cam.pos.x, cam.pos.y, cam.pos.z = s.x, s.y, s.z
        cam.rot.x, cam.rot.y, cam.rot.z = -0.045, s.aimYaw, 0
        cam.zoom = zoom
        cam.collide = true
    end,
}
