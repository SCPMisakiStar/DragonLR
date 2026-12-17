-- Dragon Ball Legends-style portrait battle camera.
-- Requests Android portrait only while a battle is active; the launcher and menus stay landscape.
local sqrt = math.sqrt
local function clamp(v, lo, hi) return v < lo and lo or v > hi and hi or v end
local function lerp(a, b, t) return a + (b - a) * t end
local state = {}
return {
    name = "Dragon Ball Legends Camera",
    version = "1.0",
    author = "Alxcs",
    description = "Portrait battles with a centered, smoothly tracking camera. Menus remain landscape.",
    settings = {
        { id = "vertical", label = "Vertical battles", type = "toggle", default = true,
          tip = "Rotate the game to portrait only during battles." },
        { id = "framing", label = "Fighter framing", type = "slider", min = 70, max = 130, step = 5, default = 100,
          tip = "Lower values keep more space around both fighters." },
        { id = "follow", label = "Camera follow", type = "slider", min = 10, max = 100, step = 5, default = 65,
          tip = "How quickly the camera recenters as the fighters move." },
        { id = "height", label = "Camera height", type = "slider", min = -30, max = 30, step = 5, default = 0,
          tip = "Raise or lower the center of the portrait framing." },
    },
    on_frame = function(game)
        bt3.portrait(bt3.setting("vertical") and game.battle == true)
    end,
    on_camera = function(cam, game)
        if not game.battle or not game.fighters or not game.fighters[1] or not game.fighters[2] then
            state[cam.side] = nil
            return
        end
        if cam.cut then state[cam.side] = nil; return end
        local a, b = game.fighters[1].pos, game.fighters[2].pos
        if not a or not b then return end
        local mid = { x = (a.x + b.x) * 0.5, y = (a.y + b.y) * 0.5, z = (a.z + b.z) * 0.5 }
        local dx, dy, dz = b.x - a.x, b.y - a.y, b.z - a.z
        local separation = sqrt(dx * dx + dy * dy + dz * dz)
        local span = clamp(separation / 7.0, 0.75, 1.8)
        local scale = clamp(span * bt3.setting("framing") / 100, 0.7, 2.2)
        local target = cam.target
        local ox, oy, oz = cam.pos.x - target.x, cam.pos.y - target.y, cam.pos.z - target.z
        local want = {
            x = mid.x + ox * scale,
            y = mid.y + oy * scale - bt3.setting("height") * 0.035,
            z = mid.z + oz * scale,
        }
        local s = state[cam.side]
        local k = 0.08 + bt3.setting("follow") / 100 * 0.42
        if not s then
            s = { x = want.x, y = want.y, z = want.z }
            state[cam.side] = s
        else
            s.x, s.y, s.z = lerp(s.x, want.x, k), lerp(s.y, want.y, k), lerp(s.z, want.z, k)
        end
        cam.pos.x, cam.pos.y, cam.pos.z = s.x, s.y, s.z
        cam.zoom = clamp(1 / scale, 0.55, 1.25)
    end,
}
