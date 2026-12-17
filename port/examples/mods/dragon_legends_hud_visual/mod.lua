-- Dragon Ball Legends HUD: use only the three supplied 272 PNG layers.
-- The original images are full-screen transparent overlays; keep their shared canvas/alignment.
-- Dynamic shapes below are limited to live values and circular portrait masks/frames.
local floor, ceil, max, min = math.floor, math.ceil, math.max, math.min
local function rgba(r,g,b,a) return bt3.rgba(r,g,b,a or 255) end
local white = rgba(255,255,255,255)
local black = rgba(0,0,0,255)
local cyan = rgba(45,235,245,255)
local blue = rgba(0,170,255,255)
local green1 = rgba(55,235,70,255)
local green2 = rgba(12,120,28,255)

local function load(name)
    local ok, image = pcall(function() return bt3.image(name) end)
    if ok then return image end
    return nil
end

-- These files are exact copies of the user's original assets from port/assets.
local layers = {
    load("272_83943.png"),
    load("cards.png"), -- original 272_84008.png
    load("272_84018.png"),
}

local function clamp(v,a,b) return v < a and a or (v > b and b or v) end

local function draw_portrait(h, side, fighter, cx, cy, radius, flip)
    -- Dark circular backing, circular fade on the game portrait, and cyan outline.
    h.disc(cx, cy, radius, black)
    h.portrait(side, cx-radius, cy-radius, radius*2, radius*2, {
        member = fighter.active or 1,
        head = 1.25,
        flip = flip == true,
        fade = { x=cx, y=cy, r0=radius*0.72, r1=radius*0.98 },
    })
    h.circle(cx, cy, radius, cyan, 1.7)
    h.circle(cx, cy, radius-2, black, 0.6)
end

local function draw_health(h, x, y, w, height, fighter)
    local ratio = clamp((fighter.hp or 0) / max(1, fighter.hp_max or 10000), 0, 1)
    if ratio > 0 then
        h.gradient(x, y, w*ratio, height, green1, green1, green2, green2)
    end
end

local function get_cost(m, divisor)
    if not m then return "—" end
    return tostring(ceil(max(0, m.cost or 0) / divisor))
end

local function draw_skill_gauge(h, fighter, cx, cy, radius, scale)
    local value = max(0, fighter.blast or 0)
    local ratio = clamp(value / max(1, fighter.blast_max or 100000), 0, 1)
    h.disc(cx, cy, radius, rgba(5,13,25,245))
    h.circle(cx, cy, radius, black, 2*scale)
    local points = {}
    for i=0,48 do
        local a = -math.pi/2 + (2*math.pi*ratio*i/48)
        points[#points+1] = {cx+math.cos(a)*(radius-2*scale), cy+math.sin(a)*(radius-2*scale)}
    end
    if #points > 1 then h.path(points, blue, 3*scale) end
    local stocks = floor(value/100000)
    h.text(cx, cy+4*scale, tostring(stocks), white, 13*scale, "center",
        {outline=black, outline_size=2*scale, baseline=true})
    -- The adjacent black plate is part of the supplied artwork; only its value is drawn.
    h.text(cx+radius+11*scale, cy+3*scale, tostring(stocks), white, 10*scale, "center",
        {outline=black, outline_size=1.2*scale, baseline=true})
end

return {
    name = "Dragon Ball Legends HUD (original asset layers)",
    version = "1.2",
    author = "Alxcs",
    description = "HUD visual con los tres PNG originales 272 superpuestos. No modifica controles ni gameplay.",
    settings = {
        {id="scale", label="Escala del HUD", type="slider", min=85, max=115, step=5, default=100},
    },
    on_hud = function(h, game)
        if not game.battle or not game.hud_shown then return end
        local W, H = h.w, h.h
        local S = (H/448) * (bt3.setting("scale")/100)
        local p1, p2 = game.fighters[1], game.fighters[2]
        if not p1 or not p2 then return end

        -- Draw all original transparent layers on the same full-screen canvas.
        for i=1,3 do
            if layers[i] then h.image(layers[i], 0, 0, W, H) end
        end
        h.hide_game("gauges", "timer", "combo", "prompt", "skill_panel")

        -- Health fills aligned to the visible green tracks in the supplied composition.
        draw_health(h, W*0.045, H*0.022, W*0.74, H*0.012, p2)
        draw_health(h, W*0.045, H*0.795, W*0.62, H*0.012, p1)

        -- Portrait centers match the two circular positions in the reference HUD.
        draw_portrait(h, 2, p2, W*0.855, H*0.105, 18*S, true)
        draw_portrait(h, 1, p1, W*0.125, H*0.785, 19*S, false)

        -- Native move slots: 3/4 Blast 2, 1/2 Blast 1, 1/2 skill, 5 ultimate.
        local moves = p1.moves or {}
        local blast2 = moves[3] or moves[4]
        local blast1 = moves[1] or moves[2]
        local skill
        for i=1,2 do
            if moves[i] and moves[i].kind == "skill" then skill = moves[i]; break end
        end
        local ultimate = moves[5]
        local costs = {
            get_cost(blast2, 20000),
            get_cost(blast1, 20000),
            get_cost(skill, 100000),
            "10",
        }
        -- Center each cost on its own card, not on the old, mismatched coordinates.
        local card_centers = {W*0.36, W*0.50, W*0.62, W*0.79}
        local cost_y = H*0.585
        for i=1,4 do
            h.text(card_centers[i], cost_y, costs[i], white, 8*S, "center",
                {outline=black, outline_size=1.5*S, baseline=true})
        end

        draw_skill_gauge(h, p1, W*0.285, H*0.615, 17*S, S)

        local shown = blast2 or blast1
        if shown and shown.name and shown.name ~= "" then
            h.text(W/2, H*0.575, shown.name, white, 7*S, "center",
                {outline=black, outline_size=1.2*S, fit=W*0.72})
        end
        h.text(W*0.86, H*0.012, tostring(floor(max(0,p2.hp or 0)+0.5)),
            white, 9*S, "right", {outline=black, outline_size=1.5*S, baseline=true})
    end
}
