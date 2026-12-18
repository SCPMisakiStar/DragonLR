# Lua mod screen orientation

Android mods can change the app orientation while a match is running:

```lua
bt3.orientation("portrait")  -- vertical
bt3.orientation("landscape") -- horizontal
```

The request belongs to the mod that made it. Disabling or reloading that mod, or stopping it after a Lua error, releases its request. If no enabled mod has a request, the game returns to its original landscape default.

When several mods request an orientation, the first loaded mod with an active request takes priority. The Android bridge only changes the activity orientation; it does not yet change the game's internal render target, camera projection, viewport or HUD layout. Those are a separate renderer adaptation stage.
