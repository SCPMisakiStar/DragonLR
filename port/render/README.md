# Render source snapshots

Independent snapshots for the two Android render implementations.

- `main/`: renderer and battle sources based on branch `main`.
- `alxcs/`: starts from the same Main baseline and contains only portrait projection, stage/effect culling, and native-HUD marker changes needed by the vertical presentation.

The Android build compiles each renderer in an isolated pass. Before each pass it copies that variant's renderer, platform, camera, effects, and HUD sources into the shared build tree, then clears the shared object and generated-source directories. Character input and unrelated gameplay features remain shared and are not overwritten by the renderer switch.

The `gs/` directory contains the draw layer, Vulkan/OpenGL backends, and settings UI. `plat_*.c` contains display/platform settings. `game/battle/` contains the isolated battle loop, camera, effects, native HUD, and stage-culling sources.
