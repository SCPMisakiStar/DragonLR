# Render source snapshots

Independent snapshots for the two Android render implementations.

- `main/`: exact source copies from branch `main`.
- `alxcs/`: exact source copies from branch `Alxcs`.

The Android build compiles each renderer in an isolated pass. Before each pass it copies that variant's renderer, platform, and battle sources into the shared build tree, then clears the shared object and generated-source directories. The exit trap restores the Alxcs working sources.

The `gs/` directory contains the draw layer, Vulkan/OpenGL backends, and settings UI. `plat_*.c` contains display/platform settings. `game/battle/` contains the battle loop, camera, character/input handling, effects, native HUD, and stage-culling sources. These files must be switched together: keeping only the GPU files separate leaves camera/projection/HUD changes shared between modes.
