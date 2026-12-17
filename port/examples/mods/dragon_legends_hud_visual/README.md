# Dragon Ball Legends HUD (original asset layers)

This HUD composes the three PNGs supplied in `port/assets` whose names begin with `272`.
They are copied byte-for-byte into this mod and drawn at the same full-screen bounds, one over another, preserving their original transparent alignment.

- No newly illustrated card art, frames, tabs, portraits, or decorative HUD assets.
- The four cards and their labels come from the supplied image layer; Lua only places live cost values over their existing cyan tabs.
- Player portraits use the game's portrait renderer inside the existing portrait openings.
- Health fills, Ki/skill values, and the live technique name are dynamic text/indicators only.
- No input hooks, touch zones, camera hooks, or gameplay overrides.

Enable alongside the Dragon Ball Legends camera mod if desired.
