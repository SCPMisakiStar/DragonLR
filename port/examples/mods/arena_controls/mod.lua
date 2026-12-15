-- Arena controls: a classic, chord-based BT3 layout.
-- Copy this folder into the game's mods/ directory and enable it in F1 > Mods.
-- All bindings are local to this mod and are restored when it is disabled.

-- Horizontal D-pad: approach / retreat relative to the opponent.
bt3.input.bind("forward", "left")
bt3.input.bind("back", "right")

-- Vertical D-pad: sidestep across the screen.
-- The logical left/right directions are resolved relative to the fighter's side.
bt3.input.bind("left", "up")
bt3.input.bind("right", "down")

-- Core actions.
bt3.input.bind("charge", "l1")        -- Hold L1 to charge Ki.
bt3.input.bind("blast", "triangle")   -- Triangle also fires a Ki blast.
bt3.input.bind("guard", "cross")      -- X: guard.
bt3.input.bind("rush", "square")      -- Square: rush / melee.
bt3.input.bind("dash", "r1")           -- R1: dash only.
bt3.input.unbind("jump")               -- Do not let R1 trigger jump / vertical lift.
bt3.input.bind("triangle", "triangle") -- Keep Triangle available as a combo modifier.

-- Character technique slots. These native queries preserve the selected fighter's move slots.
bt3.input.bind_action(108, { button = "circle", direction = "forward" }) -- Blast 1
bt3.input.bind_action(109, { button = "circle", direction = "back" })    -- Blast 2
bt3.input.bind_action(110, { button = "circle", direction = "up" })      -- Ultimate
bt3.input.bind_action(111, { button = "circle", direction = "down" })    -- Transformation

-- Skill actions (the game still checks the character's available skill and skill-point cost).
bt3.input.bind_action(113, { button = "triangle", direction = "up" })    -- Skill 1
bt3.input.bind_action(114, { button = "triangle", direction = "down" })  -- Skill 2

-- Native held-action queries.
bt3.input.bind_action(95, "l2") -- Energy explosion / explosive-wave command.
bt3.input.bind_action(57, "r2") -- Charged rush attack.

return {
    name = "Arena controls",
    version = "1.1",
    author = "DragonLR",
    description = "Opponent-relative movement, screen-relative sidesteps, triangle Ki blast and dash-only R1.",
}
