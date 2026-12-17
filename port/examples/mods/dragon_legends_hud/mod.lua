-- Dragon Ball Legends-inspired portrait HUD for Dragon LR.
-- Draws only with the public Lua HUD API; no engine/APK changes.
-- Card actions are mapped to native game inputs when the mod loads.

local floor, ceil, min, max = math.floor, math.ceil, math.min, math.max
local sin, cos, pi = math.sin, math.cos, math.pi

local function clamp(v, lo, hi)
    return v < lo and lo or (v > hi and hi or v)
end

local function rgba(r, g, b, a)
    return bt3.rgba(r, g, b, a or 255)
end

local C = {
    black = rgba(5, 9, 18, 235),
    plate = rgba(12, 22, 38, 238),
    plate2 = rgba(25, 43, 62, 245),
    edge = rgba(125, 165, 190, 235),
    white = rgba(250, 253, 255, 255),
    muted = rgba(168, 190, 207, 255),
    green = rgba(45, 230, 82, 255),
    green2 = rgba(8, 128, 45, 255),
    red = rgba(242, 48, 42, 255),
    blue = rgba(35, 205, 255, 255),
    blue2 = rgba(20, 92, 210, 255),
    gold = rgba(255, 194, 48, 255),
    orange = rgba(255, 132, 34, 255),
}

local function fmt(n)
    n = max(0, floor((n or 0) + 0.5))
    local s = tostring(n)
    local out = s:reverse():gsub("(%d%d%d)", "%1,"):reverse()
    if out:sub(1, 1) == "," then out = out:sub(2) end
    return out
end

local function polygon(hud, x, y, w, h, cut, colour)
    hud.poly({
        x + cut, y, x + w, y,
        x + w - cut, y + h, x, y + h
    }, colour)
end

local function panel(hud, x, y, w, h, accent)
    polygon(hud, x + 2, y + 3, w, h, 7, rgba(0, 0, 0, 150))
    polygon(hud, x, y, w, h, 7, C.plate)
    hud.path({
        x + 7, y + 1, x + w - 1, y + 1,
        x + w - 7, y + h - 1, x + 1, y + h - 1
    }, C.edge, 1.1, true)
    hud.fill(x + 3, y + 3, 3, h - 6, accent)
end

local function health_bar(hud, x, y, w, h, f, isEnemy)
    local hpMax = max(1, f.hp_max or 10000)
    local hp = clamp(f.hp or 0, 0, hpMax)
    local ratio = hp / hpMax
    local trail = clamp(f.hp_trail or ratio, ratio, 1)
    hud.fill(x, y, w, h, rgba(3, 8, 15, 245), 2)
    hud.fill(x + 2, y + 2, (w - 4) * trail, h - 4, rgba(160, 36, 34, 255), 1)
    hud.gradient(x + 2, y + 2, (w - 4) * ratio, h - 4,
        C.green, C.green, C.green2, C.green2)
    hud.rect(x, y, w, h, rgba(3, 6, 12, 255), 1.4)
    hud.line(x + 3, y + 2, x + w - 3, y + 2, rgba(255, 255, 255, 95), 1)
    local number = fmt(hp)
    hud.text(isEnemy and x + w or x, y - 3, number, C.white, 14,
        isEnemy and "right" or "left", {
            outline = rgba(0, 0, 0, 255), outline_size = 2,
            shadow = rgba(0, 0, 0, 220), shadow_x = 1, shadow_y = 1,
            baseline = true
        })
end

local function total_life_bars(f)
    local total = 0
    if f.members then
        for _, m in ipairs(f.members) do
            if m.present then total = total + max(0, m.hp or 0) end
        end
    end
    if total <= 0 then total = max(0, f.hp or 0) end
    return clamp(ceil(total / 10000), 0, 7)
end

local function dragon_orbs(hud, x, y, count, size, spacing)
    for i = 1, 7 do
        local cx = x + (i - 1) * spacing
        local lit = i <= count
        hud.glow(cx, y, size * 1.5, lit and rgba(255, 143, 28, 90) or rgba(0, 0, 0, 0))
        hud.disc(cx, y, size, lit and rgba(246, 139, 34, 245) or rgba(42, 52, 62, 235))
        hud.circle(cx, y, size, lit and rgba(255, 224, 120, 255) or rgba(104, 120, 137, 220), 1.1)
        if lit then
            hud.disc(cx - size * 0.28, y - size * 0.28, size * 0.22, rgba(255, 245, 194, 220))
            for star = 1, min(7, i) do
                local a = (star - 1) * (2 * pi / min(7, i)) - pi / 2
                hud.disc(cx + cos(a) * size * 0.42, y + sin(a) * size * 0.42, size * 0.10, rgba(150, 40, 20, 235))
            end
        end
    end
end

local function draw_enemy(hud, side, f, W, S, showPortrait)
    local x, y = 8 * S, 8 * S
    local w = W - 16 * S
    panel(hud, x, y, w, 45 * S, C.red)
    local portraitW, portraitH = 34 * S, 36 * S
    if showPortrait then
        hud.portrait(side, x + w - portraitW - 5 * S, y + 4 * S, portraitW, portraitH, {
            member = f.active or 1, head = 1.15, flip = true
        })
    end
    local barX, barY = x + 9 * S, y + 22 * S
    local barW = w - portraitW - 24 * S
    health_bar(hud, barX, barY, barW, 10 * S, f, true)
    hud.text(barX, y + 8 * S, "RIVAL", C.muted, 8 * S, "left", {
        outline = rgba(0, 0, 0, 230), outline_size = 1 * S
    })
    local bars = total_life_bars(f)
    hud.text(barX, y + 38 * S, "HP x" .. tostring(bars), C.white, 8 * S, "left", {
        outline = rgba(0, 0, 0, 230), outline_size = 1 * S
    })
end

local function draw_portrait(hud, side, f, x, y, size, S)
    local h = size * 1.18
    panel(hud, x, y, size + 8 * S, h + 8 * S, C.gold)
    hud.gradient(x + 3 * S, y + 3 * S, size + 2 * S, h + 2 * S,
        rgba(32, 72, 112, 255), rgba(11, 25, 48, 255),
        rgba(4, 10, 25, 255), rgba(24, 43, 69, 255))
    hud.portrait(side, x + 5 * S, y + 5 * S, size, h, {
        member = f.active or 1, head = 1.25, tint = C.white
    })
    hud.line(x + 5 * S, y + h + 5 * S, x + size + 5 * S, y + h + 5 * S, C.gold, 1.4 * S)
end

local function draw_ki(hud, f, cx, cy, radius, S)
    local kiMax = max(1, f.ki_max or 100000)
    local ratio = clamp((f.ki or 0) / kiMax, 0, 1)
    hud.glow(cx, cy, radius * 1.65, rgba(20, 160, 255, 65), rgba(20, 160, 255, 0))
    hud.circle(cx, cy, radius, rgba(6, 18, 35, 245), 5 * S)
    local pts = {}
    local start = -pi / 2
    for i = 0, 40 do
        local a = start + (2 * pi * ratio) * (i / 40)
        pts[#pts + 1] = { cx + cos(a) * radius, cy + sin(a) * radius }
    end
    if #pts > 1 then hud.path(pts, C.blue, 4 * S) end
    hud.circle(cx, cy, radius - 5 * S, rgba(88, 190, 255, 150), 1 * S)
    hud.text(cx, cy + 5 * S, tostring(floor(ratio * 100 + 0.5)), C.white, 17 * S, "center", {
        outline = rgba(0, 15, 40, 255), outline_size = 2 * S,
        bottom = rgba(130, 225, 255, 255), baseline = true
    })
end

local function draw_card(hud, x, y, w, h, title, symbol, colour, key, S)
    polygon(hud, x + 1 * S, y + 2 * S, w, h, 6 * S, rgba(0, 0, 0, 180))
    polygon(hud, x, y, w, h, 6 * S, rgba(14, 26, 42, 245))
    polygon(hud, x + 2 * S, y + 2 * S, w - 4 * S, h - 4 * S, 5 * S, colour)
    hud.path({
        x + 5 * S, y + 3 * S, x + w - 3 * S, y + 3 * S,
        x + w - 7 * S, y + h - 3 * S, x + 2 * S, y + h - 3 * S
    }, rgba(255, 255, 255, 185), 1 * S, true)
    hud.text(x + w / 2, y + h * 0.48, symbol, C.white, 18 * S, "center", {
        outline = rgba(0, 0, 0, 245), outline_size = 2 * S,
        bottom = rgba(225, 235, 255, 255)
    })
    hud.text(x + w / 2, y + h - 5 * S, title, C.white, 7.5 * S, "center", {
        outline = rgba(0, 0, 0, 255), outline_size = 1.5 * S,
        fit = w - 5 * S, baseline = true
    })
    hud.text(x + w - 4 * S, y + 4 * S, key, C.white, 7 * S, "right", {
        outline = rgba(0, 0, 0, 255), outline_size = 1 * S
    })
end

local function draw_player(hud, side, f, W, H, S, now)
    local margin = 8 * S
    local portraitSize = 47 * S
    local px, py = margin, H - 169 * S
    if bt3.setting("show_portrait") then
        draw_portrait(hud, side, f, px, py, portraitSize, S)
    end

    -- Health plate and exact current HP.
    local barX, barY = margin, H - 190 * S
    health_bar(hud, barX, barY, W - 16 * S, 11 * S, f, false)
    hud.text(barX, barY - 5 * S, "PLAYER 1", C.white, 8 * S, "left", {
        outline = rgba(0, 0, 0, 255), outline_size = 1.5 * S
    })

    -- Seven Dragon Balls represent the remaining health bars across the team.
    if bt3.setting("show_orbs") then
        local orbX = 77 * S
        local orbY = H - 150 * S
        dragon_orbs(hud, orbX, orbY, total_life_bars(f), 4.2 * S, 10.2 * S)
    end

    -- Blue circular energy gauge, shown as 0..100 like Legends.
    if bt3.setting("show_ki") then
        draw_ki(hud, f, W - 38 * S, H - 135 * S, 23 * S, S)
        hud.text(W - 38 * S, H - 104 * S, "KI", C.blue, 7 * S, "center", {
            outline = rgba(0, 0, 0, 255), outline_size = 1 * S
        })
    end

    -- Four cards in the same order requested: melee, ki blast, guard, Blast 1.
    do
        local gap = 3 * S
        local cardW = (W - 2 * margin - 3 * gap) / 4
        local cardH = 49 * S
        local cardY = H - cardH - 7 * S
        local cards = {
            { "GOLPE", "F", rgba(196, 55, 48, 255), "□" },
            { "KI", "K", rgba(222, 164, 40, 255), "△" },
            { "GUARDIA", "G", rgba(45, 146, 104, 255), "×" },
            { "BLAST 1", "B1", rgba(62, 126, 212, 255), "○→" },
        }
        for i, card in ipairs(cards) do
            local x = margin + (i - 1) * (cardW + gap)
            draw_card(hud, x, cardY, cardW, cardH, card[1], card[2], card[3], card[4], S)
        end
    end
end

-- Lua gesture controls.
-- Movement is applied continuously while the finger moves; native controls/cards
-- are filtered by Android before events reach this full-screen zone.
local frame, comboFrames = 0, 0
local comboUsesL2, kiCharging = false, false
local kiButtonPointer, gesturePointer = nil, nil
local gestureStartX, gestureStartY = 0, 0
local gestureDirection, gestureComboTriggered = nil, false
local lastSwipeDir, lastSwipeFrame = nil, -1000

local function updateL2()
    bt3.input.axis("l2", (comboUsesL2 or kiCharging) and 1 or 0)
end

local function clearMovement()
    bt3.input.axis("left_x", 0)
    bt3.input.axis("left_y", 0)
end

local function startDirectionalCombo(direction)
    comboFrames = 9
    clearMovement()
    bt3.input.axis("left_y", direction == "up" and -1 or 1)
    bt3.input.set("cross", true)
    bt3.input.set("circle", false)
    comboUsesL2 = direction == "up"
    updateL2()
end

local function startDragonDash()
    -- Dragon Dash: the original game's L2 + Triangle chord.
    -- Keep both inputs held for the same short pulse used by other gesture combos.
    comboFrames = 9
    clearMovement()
    bt3.input.set("cross", false)
    bt3.input.set("circle", false)
    bt3.input.set("triangle", true)
    comboUsesL2 = true
    updateL2()
end

local function isKiCounter(x, y)
    -- Tight ellipse around the visible blue ring. A hold must START here.
    local dx = (x - 0.8115) / 0.082
    local dy = (y - 0.6987) / 0.043
    return dx * dx + dy * dy <= 1.0
end

local function stopKiButton(pointer)
    if kiButtonPointer == pointer then
        kiButtonPointer = nil
        kiCharging = false
        updateL2()
    end
end

local function directionFromDelta(dx, dy)
    local ax, ay = math.abs(dx), math.abs(dy)
    if math.sqrt(dx * dx + dy * dy) < 0.028 then return nil end
    if math.max(ax, ay) < math.min(ax, ay) * 1.12 then return nil end
    if ax > ay then return dx < 0 and "left" or "right" end
    return dy < 0 and "up" or "down"
end

local function registerDirectionalSwipe(direction)
    if direction ~= "up" and direction ~= "down" then
        lastSwipeDir, lastSwipeFrame = direction, frame
        return false
    end
    if lastSwipeDir == direction and frame - lastSwipeFrame <= 24 then
        startDirectionalCombo(direction)
        lastSwipeDir, lastSwipeFrame = nil, -1000
        return true
    end
    lastSwipeDir, lastSwipeFrame = direction, frame
    return false
end

local function updateGestureMovement(x, y)
    if gesturePointer == nil or gestureComboTriggered then return end
    local dx, dy = x - gestureStartX, y - gestureStartY
    local direction = directionFromDelta(dx, dy)
    if not direction then
        clearMovement()
        gestureDirection = nil
        return
    end

    if gestureDirection == nil then
        gestureDirection = direction
        gestureComboTriggered = registerDirectionalSwipe(direction)
        if gestureComboTriggered then return end
    end

    local distance = math.sqrt(dx * dx + dy * dy)
    local intensity = clamp((distance - 0.028) / 0.16, 0.20, 1.0)
    if gestureDirection == "left" then
        bt3.input.axis("left_x", -intensity)
        bt3.input.axis("left_y", 0)
    elseif gestureDirection == "right" then
        bt3.input.axis("left_x", intensity)
        bt3.input.axis("left_y", 0)
    elseif gestureDirection == "up" then
        bt3.input.axis("left_x", 0)
        bt3.input.axis("left_y", -intensity)
    else
        bt3.input.axis("left_x", 0)
        bt3.input.axis("left_y", intensity)
    end
end


-- The blue Ki ring is a dedicated press-and-hold button, not a gesture.
-- Pressing inside the circular hit area starts charging immediately; releasing
-- or cancelling the pointer releases L2.
bt3.touch.create({
    id = "legends_ki_button",
    area = { x = 0.7295, y = 0.6557, width = 0.164, height = 0.086 },
    gesture = "hold",
    priority = 30,
    on_begin = function(x, y, dx, dy, pointer)
        if isKiCounter(x, y) and kiButtonPointer == nil then
            kiButtonPointer = pointer
            kiCharging = true
            updateL2()
        end
    end,
    on_move = function(x, y, dx, dy, pointer)
        if kiButtonPointer == pointer and not isKiCounter(x, y) then
            stopKiButton(pointer)
        end
    end,
    on_end = function(x, y, dx, dy, pointer)
        stopKiButton(pointer)
    end,
    on_cancel = function(x, y, dx, dy, pointer)
        stopKiButton(pointer)
    end,
})

bt3.touch.create({
    id = "legends_fullscreen_gestures",
    area = { x = 0, y = 0, width = 1, height = 1 },
    gesture = "swipe",
    priority = 1,
    on_begin = function(x, y, dx, dy, pointer)
        -- The dedicated Ki button owns its own hitbox and is not a swipe.
        if not isKiCounter(x, y) and gesturePointer == nil then
            gesturePointer = pointer
            gestureStartX, gestureStartY = x, y
            gestureDirection, gestureComboTriggered = nil, false
        end
    end,
    on_move = function(x, y, dx, dy, pointer)
        if gesturePointer == pointer then updateGestureMovement(x, y) end
    end,
    on_end = function(x, y, dx, dy, pointer)
        if gesturePointer == pointer then
            if not gestureComboTriggered then clearMovement() end
            gesturePointer = nil
            gestureDirection, gestureComboTriggered = nil, false
        end
    end,
    on_cancel = function(x, y, dx, dy, pointer)
        if gesturePointer == pointer then
            if not gestureComboTriggered then clearMovement() end
            gesturePointer = nil
            gestureDirection, gestureComboTriggered = nil, false
        end
    end,
    on_double_tap = function()
        startDragonDash()
    end,
})


return {
    name = "Dragon Ball Legends HUD",
    version = "1.0",
    author = "Dragon LR",
    description = "Portrait Legends-style HUD: health, exact HP, portraits, Dragon Ball life pips, Ki ring and four native action cards.",
    settings = {
        { id = "show_enemy", label = "Mostrar HUD del rival", type = "toggle", default = true },
        { id = "show_orbs", label = "Esferas = barras de vida", type = "toggle", default = true },
        { id = "show_ki", label = "Círculo de energía", type = "toggle", default = true },
        { id = "show_portrait", label = "Retrato del jugador", type = "toggle", default = true },
        { id = "scale", label = "Tamaño del HUD", type = "slider", min = 80, max = 120, step = 5, default = 100 },
    },
    on_frame = function(game)
        -- This HUD is designed for portrait battles. Request portrait every frame so
        -- Android's touch overlay remains active even when the decorative gamepad is hidden.
        bt3.portrait(game.battle == true)
        frame = frame + 1
        if not game.battle then
            comboFrames = 0
            comboUsesL2, kiCharging = false, false
            kiButtonPointer, gesturePointer = nil, nil
            gestureDirection, gestureComboTriggered = nil, false
            lastSwipeDir, lastSwipeFrame = nil, -1000
            bt3.input.set("cross", false)
            bt3.input.set("circle", false)
            bt3.input.set("triangle", false)
            clearMovement()
            updateL2()
        end
        if comboFrames > 0 then
            comboFrames = comboFrames - 1
            if comboFrames == 0 then
                bt3.input.set("cross", false)
                bt3.input.set("circle", false)
                bt3.input.set("triangle", false)
                bt3.input.axis("left_y", 0)
                comboUsesL2 = false
                updateL2()
            end
        end
    end,
    on_hud = function(hud, game)
        if not game.battle or not game.hud_shown then return end

        hud.hide_game("gauges", "timer", "combo", "prompt", "skill_panel")

        local S = (hud.h / 448) * (bt3.setting("scale") / 100)
        local W, H = hud.w, hud.h
        local own = game.me or (game.swapped and 2 or 1)
        local rival = own == 1 and 2 or 1
        local player = game.fighters[own]
        local enemy = game.fighters[rival]
        if bt3.setting("show_enemy") and enemy then
            draw_enemy(hud, rival, enemy, W, S, bt3.setting("show_portrait"))
        end
        if player then
            draw_player(hud, own, player, W, H, S, game.time or 0)
        end
    end,
}
