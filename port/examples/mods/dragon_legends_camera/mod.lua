-- Dragon Ball Legends-style portrait battle camera.
-- Requests Android portrait only while a battle is active; the launcher and menus stay landscape.
local sqrt = math.sqrt
local clamp = function(v, lo, hi) return v < lo and lo or v > hi and hi or v end
local lerp = function(a, b, t) return a + (b - a) * t end
local state = {}
return {
    name = "Dragon Ball Legends Camera",
    version = "1.1",
    author = "Alxcs",
    description = "Portrait battles with a Player 1 rear-follow camera. Menus remain landscape.",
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
        if cam.side ~= 0 then return end
        if not game.battle or not game.fighters or not game.fighters[1] or not game.fighters[2] then
            state[cam.side] = nil
            return
        end
        if cam.cut then state[cam.side] = nil; return end

        local a, b = game.fighters[1], game.fighters[2]
        local ap, bp = a.pos, b.pos
        if not ap or not bp or not cam.target then return end

        -- Keep the native Player 1 camera's rear-facing direction. The old script moved
        -- the camera to the midpoint and multiplied its distance by the fighters' spacing;
        -- at long range that sent Player 1 out of frame and made the camera lose its subject.
        local tx, ty, tz = cam.target.x, cam.target.y, cam.target.z
        local ox, oy, oz = cam.pos.x - tx, cam.pos.y - ty, cam.pos.z - tz
        local length = sqrt(ox * ox + oy * oy + oz * oz)
        if length < 0.01 then
            ox, oy, oz, length = 0, -4, -12, sqrt(160)
        end
        local distance = clamp(length, 8.0, 18.0)
        local nx, ny, nz = ox / length, oy / length, oz / length
        local height = bt3.setting("height") * 0.035
        local want = {
            x = tx + nx * distance,
            y = ty + ny * distance - height,
            z = tz + nz * distance,
        }

        local dx, dy, dz = bp.x - ap.x, bp.y - ap.y, bp.z - ap.z
        local separation = sqrt(dx * dx + dy * dy + dz * dz)
        -- Zoom out smoothly as the rival moves away, but never move the camera away
        -- from Player 1. The minimum keeps the portrait view useful at long range.
        local distanceZoom = 1.0 / (1.0 + math.max(0, separation - 7.0) * 0.075)
        local framing = bt3.setting("framing") / 100
        local zoom = clamp(distanceZoom * framing, 0.38, 1.30)

        local s = state[cam.side]
        local k = 0.08 + bt3.setting("follow") / 100 * 0.42
        if not s then
            s = { x = want.x, y = want.y, z = want.z }
            state[cam.side] = s
        else
            s.x = lerp(s.x, want.x, k)
            s.y = lerp(s.y, want.y, k)
            s.z = lerp(s.z, want.z, k)
        end
        cam.pos.x, cam.pos.y, cam.pos.z = s.x, s.y, s.z
        cam.zoom = zoom
    end,
}
