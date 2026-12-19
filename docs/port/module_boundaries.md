# Module boundaries (roadmap item 6)

Status 2026-12-19. This describes the seams that exist in the code today, measured on branch `Optimization`. It moves
no files. A seam is listed only if a file implements or calls it now.

## Seams that exist

| Seam | Interface | Implementations / users | Rule |
|---|---|---|---|
| Graphics backend | `GsBackend` table, `port/src/gs/gs_draw.h` | `sVulkanBackend` (`gs_gpu.c`, SDL_GPU/Vulkan), `sGlBackend` (`gs_gl.c`, OpenGL ES) | All GPU state stays in the backend. `gs_draw.c` hands it handles and asks few questions. |
| Online | `PortOnlineBackend` hook table, `port/src/gs/online_seam.h` | none installed (inert `Port_Net*` stubs) | The game only talks to `Port_Net*`; a new online system plugs in with `PortOnline_Install()`. |
| Android services | `Port_Android*` exports (`loader_api.cpp` dlsym of optional exports in libbt3, `exports.map`) and JNI in `GameActivity.java` | thermal, app pause, trim caches, memory, menu touch, MISC button, UI open, device info | Engine code receives events through `Port_Android*`; it never includes JNI or Java types. |
| Settings | `Port_Setting / Port_SettingSave / Port_SettingsWrite`, `plat_settings.c` | everything | One store; the settings window (`ui.cpp`) is the only editor. |
| Threads | `Port_ThreadName`, `port/src/port_thread.h`; map in `docs/port/threads.md` | all engine threads | Every engine thread is named and logs its TID. |
| Game state | `PORT_HOST` marks, `state.c`, window map in `docs/port/memory_map.md` | game memory vs host variables | A host variable must be `PORT_HOST` or it enters the state snapshot. |
| Mods | `mods.c`, `mods_lua.c`, `docs/port/mods.md` (`api = N`) | content mods and Lua mods | Mods depend on the published API version, not on engine globals. |

## Dependency check (grep, 2026-12-19)

- JNI / `<jni.h>` / `android/` headers: none in `port/src` (only the loader, `port/android/`, uses them).
- `SDL_GPU` API calls: only in `gs_gpu.c`. `gs_draw.c` names Vulkan only in comments and diagnostics about the backend's texture pool. `plat_mem.c` matched the `android/` pattern only in a stale comment about a macOS window (it points at `port/android/loader.c`, which is now `loader.cpp`); the comment needs rewriting.
- Android-specific functions called from `gs_draw.c`: one, `Port_AndroidThermal` (it is defined there; the caller is the Java side through the loader). It is a capability input, so it is allowed by the rule "Platform services expose events, Core decides".

## Known gaps (not changed)

1. `gs_draw.c` (7.4k lines) holds the shared draw layer, Smooth motion, environment effects and the thermal input. Splitting it is the largest candidate; it needs ownership and tests first (roadmap: no broad reorganization yet).
2. `gs_gl.c` is the second backend but is exercised far less than Vulkan; treat it as unverified on devices.
3. Per-frame lists (`gsVuIdx`, `gsVuVerts`, `gsDraws`) are shared globals read by the Smooth motion code; reads were unchecked until `544c7e3`. A small accessor layer (like `interp_vu_vertex`) for those lists is the next stable interface to define.
4. `make_dat.py` / `make_state.py` only mention other platforms in explanatory comments; no code paths remain.

## Next steps (proposals, need approval)

- Accessors for the per-frame lists and use them in `gs_draw.c`'s interpolation code.
- Move Smooth motion out of `gs_draw.c` into its own file after the accessors exist (pure move, identical object code check).
