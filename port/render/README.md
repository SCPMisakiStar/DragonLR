# Render source snapshots

Independent snapshots of the screen/rendering source files.

- `main/`: exact source copies from branch `main`.
- `alxcs/`: exact source copies from branch `Alxcs`.

The snapshots are not yet part of the build source list. They are kept separate to preserve both implementations without duplicate symbol linkage. Runtime selection and build integration are a subsequent step.

The `gs/` directory contains the shared draw layer, Vulkan/OpenGL backends, and settings UI. `plat_*.c` contains display/platform settings. `game/battle/btl_cam.c` contains battle camera projection.
