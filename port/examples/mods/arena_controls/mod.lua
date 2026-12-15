-- Arena controls: a classic, chord-based BT3 layout.
-- Copy this folder into the game's mods/ directory and enable it in F1 > Mods.
-- All bindings are local to this mod and are restored when it is disabled.

-- Movement: "forward" and "back" are resolved against the opponent's side.
bt3.input.bind("forward", "forward")
bt3.input.bind("back", "back")

-- Core actions.
bt3.input.bind("charge", "l1")       -- Hold L1 to charge Ki.
bt3.input.bind("blast", "circle")    -- Circle: Ki blast.
bt3.input.bind("guard", "cross")     -- X: guard.
bt3.input.bind("rush", "square")     -- Square: rush / melee.
bt3.input.bind("dash", "r1")         -- Hold R1 to dash.
bt3.input.bind("triangle", "triangle") -- Triangle remains available as a combo modifier;
                                        -- Ki blast itself is moved to Circle above.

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
    version = "1.0",
    author = "DragonLR",
    description = "Directional techniques, classic melee chords and shoulder-button controls.",
}
