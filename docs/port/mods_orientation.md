# Lua mod screen orientation

Android mods can change the app orientation while a match is running:

```lua
bt3.orientation("portrait")  -- vertical
bt3.orientation("landscape") -- horizontal
```

The request belongs to the mod that made it. Disabling or reloading that mod, or stopping it after a Lua error, releases its request. If no enabled mod has a request, the game returns to its original landscape default.

When several mods request an orientation, the first loaded mod with an active request takes priority. The Android bridge changes the activity orientation. The renderer also has a separate portrait presentation/projection path, documented below; it does not alter the landscape path.


## Portrait rendering (9:20)

When a mod requests `portrait`, the Android presentation path uses a 9:20 output aspect while the menus retain their normal landscape layout. The battle projection expands the vertical field of view instead of cropping the left and right sides; stage-frustum culling is widened vertically to match. The existing landscape aspect and projection path remains unchanged. The portrait bridge is isolated in `mods_orientation.c`; renderer integration is limited to the aspect/projection hooks in `plat_stub.c` and `src/battle/stg_a.c`.
