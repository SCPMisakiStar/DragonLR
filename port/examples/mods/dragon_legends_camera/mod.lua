-- Dragon Ball Legends-style portrait battle camera.
-- Requests Android portrait only while a battle is active; the launcher and menus stay landscape.
local sqrt = math.sqrt
local sin = math.sin
local cos = math.cos
local pi = math.pi
local atan = math.atan
local atan2 = function(y, x)
    -- Lua builds differ: some expose math.atan2, others only math.atan.
    -- This quadrant-aware fallback uses only the one-argument math.atan.
    if x > 0 then return atan(y / x) end
    if x < 0 then
        if y >= 0 then return atan(y / x) + pi end
        return atan(y / x) - pi
    end
    if y > 0 then return pi * 0.5 end
    if y < 0 then return -pi * 0.5 end
    return 0
end
local clamp = function(v, lo, hi) return v < lo and lo or v > hi and hi or v end
local lerp = function(a, b, t) return a + (b - a) * t end
local state = {}
local activeMember = nil
return {
    name = "Dragon Ball Legends Camera",
    version = "1.7",
    author = "Alxcs",
    description = "Portrait battles with a low rear-follow camera and Legends-style left/right fighter framing.",
    settings = {
        { id = "vertical", label = "Vertical battles", type = "toggle", default = true,
          tip = "Rotate the game to portrait only during battles." },
        { id = "framing", label = "Camera zoom", type = "slider", min = 90, max = 125, step = 5, default = 110,
          tip = "Higher values reduce the field of view; lower values show more of the arena." },
        { id = "sideOffset", label = "Legends side framing", type = "slider", min = 0, max = 70, step = 5, default = 60,
          tip = "Moves the camera around Player 1's right shoulder to separate the opponent on the right, like Legends." },
        { id = "follow", label = "Camera follow", type = "slider", min = 10, max = 100, step = 5, default = 65,
          tip = "How quickly the camera follows Player 1." },
        { id = "height", label = "Camera height", type = "slider", min = -30, max = 30, step = 5, default = 0,
          tip = "Raise or lower the camera behind Player 1." },
    },
    on_frame = function(game)
        bt3.orientation(bt3.setting("vertical") and game.battle == true and "portrait" or "landscape")
    end,
    on_camera = function(cam, game)
        -- The Lua camera API exposes sides as 1 = Player 1, 2 = Player 2.
        -- Drive only Player 1's camera; changing side 2 would attach this framing
        -- to the opponent and put Player 1 in the wrong place.
        if cam.side ~= 1 then return end
        if not game.battle or not game.fighters or not game.fighters[1] or not game.fighters[2] then
            state[1] = nil
            activeMember = nil
            return
        end
        if cam.cut then state[1] = nil; return end

        local a, b = game.fighters[1], game.fighters[2]

        -- Keep the Legends camera active through team relays. On a tag-in,
        -- seed the smoothing state from the current native view instead of
        -- snapping to the incoming fighter's temporary spawn position.
        local currentMember = a.active or 1
        if activeMember == nil then
            activeMember = currentMember
        elseif currentMember ~= activeMember then
            activeMember = currentMember
            state[1] = {
                x = cam.pos.x, y = cam.pos.y, z = cam.pos.z,
                yaw = cam.rot.y, aimYaw = cam.rot.y,
            }
        end

        local ap, bp = a.pos, b.pos
        if not ap or not bp then return end

        local yaw = a.yaw or cam.rot.y
        local dx, dy, dz = bp.x - ap.x, bp.y - ap.y, bp.z - ap.z
        local separation = sqrt(dx * dx + dy * dy + dz * dz)
        local bodyHeight = math.max(1, a.height or 18)
        -- During team relays the incoming member can briefly be placed high or
        -- far away while its entrance action finishes. Keep the Legends framing
        -- anchored to the active fight: limit the camera's focus height and
        -- horizontal reach relative to the opponent, without touching fighter
        -- position, movement, collision or input.
        local focus = { x = ap.x, y = ap.y, z = ap.z }
        if (math.max(a.count or 1, b.count or 1) > 1) then
            focus.y = clamp(focus.y, bp.y - 5.0, bp.y + 5.0)
            local fx, fz = focus.x - bp.x, focus.z - bp.z
            local flat = sqrt(fx * fx + fz * fz)
            if flat > 18.0 then
                local scale = 18.0 / flat
                focus.x = bp.x + fx * scale
                focus.z = bp.z + fz * scale
            end
        end
        local distance = clamp(10.5 + math.max(0, separation - 8) * 0.035, 10.5, 14.0)
        local lift = bt3.setting("height") * 0.035
        local side = bt3.setting("sideOffset") * 0.14

        -- +Y points down. Keep the eye low and behind Player 1, orbiting around
        -- the fighter's right shoulder. This moves Player 1 toward screen-left and
        -- opens a clear lane for the opponent on screen-right.
        local want = {
            x = focus.x - sin(yaw) * distance + cos(yaw) * side,
            y = focus.y - bodyHeight * 0.56 - lift,
            z = focus.z - cos(yaw) * distance - sin(yaw) * side,
        }

        -- Values near 1 keep the game's field of view. Avoid the old strong
        -- distance-based zoom-out, which made the arena and fighters look tiny.
        local distanceZoom = 1.0 / (1.0 + math.max(0, separation - 7.0) * 0.010)
        local framing = bt3.setting("framing") / 100
        local zoom = clamp(distanceZoom * framing, 0.82, 1.18)

        -- Keep the look target closer to Player 1 than the opponent.
        -- This deliberately places the rival to the right of center in frame.
        local anchorX = focus.x * 0.70 + bp.x * 0.30
        local anchorZ = focus.z * 0.70 + bp.z * 0.30
        local aimYaw = atan2(anchorX - want.x, anchorZ - want.z)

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
