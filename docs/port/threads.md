# Thread map of the Android engine

Every thread the engine owns is named at its start with `Port_ThreadName()` (`port/src/port_thread.h`), which also prints
`bt3: thread <name> tid=<n>` to the log. Names are cut at 15 characters by Linux. Read from the sources on 2026-12-19;
none of this was measured on a device yet (see "To measure").

| Name | Created in | When | Lifetime | Notes |
|---|---|---|---|---|
| `bt3-game` | `plat_android_entry.c` (`game_thread`) | once, from the launcher | process | The recompiled game: `Game_Main`, the menus, the fight, the audio/IO emulation calls. Detached. |
| `bt3-render` | `gs/gs_core.c` (`render_thread`) | at GPU back-end start, if the setting `render_thread` is on and the device has more than 2 logical cores; not with OpenGL | process | Runs the back end, the window and the draw list while the game computes the next tick. Toggled by "Render on a second processor core" (needs "Apply now"). |
| `bt3-present` | `gs/gs_gpu.c` (SDL thread) | at back-end start, only on devices where `sPresentAllowed` (Mali) | process | Hands finished frames to the swapchain so the render thread is not blocked by present. |
| `bt3-lag-wait` | `gs/gs_gpu.c` (`lag_waiter`) | first low-input-lag fence | process | Waits on GPU fences for the "Low input lag (experimental)" option. |
| `bt3-tex-0` .. `bt3-tex-6` (texture decode workers) | `gs/gs_draw.c` (`tex_decode_worker`) | first texture decode job | process | Count = logical cores - 2, capped at 3 on mobile (7 max); `BT3_TEX_THREADS` overrides. The calling thread also decodes rows. |
| `bt3-texpack` | `gs/gs_texpack.c` (SDL thread) | when a texture pack is opened and not in synchronous mode | until the pack closes | Reads replacement textures ahead of use. |
| `a11y` | `gs/a11y.c` (SDL thread) | when screen-reader speech is enabled | process | Speaks text through the Android TTS bridge. |
| `bt3-mlabels`, `bt3-mitem`, `bt3-mart` | `gs/menu_text.c` | when the menu text system starts | until done (detached) | Prepare menu labels, item text and art from the engine fonts. |
| `bt3-uitext` | `gs/ui_text_extract.c` | per extraction job, when the output file is missing | until done (detached) | Extracts UI text to a file. |
| `bt3-verify` | `plat_verify.c` | at start, once (detached) | until done | Compares the game data with the disc and computes the fingerprint. |
| `bt3-fprint` | `plat_fprint.c` | only if something asks for the fingerprint before `bt3-verify` has begun | until done (detached) | Was needed by online play; see below. |
| (Java side) cache trim worker | `port/engines/bt3/android/native/loader_api.cpp` (`std::thread`) | first cache-trim request from Android (`onTrimMemory`) | until `Android_GameApiReset` | Falls back to a synchronous trim if the thread cannot be created. |

## Ownership and waiting
- Only `bt3-game` runs game logic. `bt3-render` consumes the draw list posted by `bt3-game` through `render_post`; the game thread waits for it only when it needs a result from the back end.
- Workers (texture decode, texpack, menu text, UI text) never touch game state; they take a job, fill a buffer and signal.
- `bt3-verify` / `bt3-fprint` only read data files.

## Candidates to simplify (not done)
- The fingerprint (`bt3-verify`, `bt3-fprint`) existed so two players could confirm they had the same game data before an online match. The online system was removed on 2026-12-18; the data comparison with the disc may still be useful, but the "pending" gate for online screens is dead. A new online system would want it back, so it was left alone.
- Texture decode workers are created lazily on first use; on weak devices the first texture burst pays the creation cost.

## To measure on a device
Capture a Perfetto trace of a fight and the menus and check: the thread list matches this table; `bt3-game` and `bt3-render` utilisation and their frame pacing; whether the `bt3-tex-N` workers contend with the game thread on 4-core devices; the memory each thread's stack adds.

## Performance statistics (`perf_log`)

Setting `perf_log` (launcher: Avanzado > Diagnóstico, "Registrar estadísticas de rendimiento"; off by default, applies at once). Every two seconds each channel logs one line,
`perf: <channel> n= avg= max= bins(<8,<17,<25,<34,<50,>=50 ms)=...`. Channels: `tick` and `work` (game thread, from
`vblank_wait` in `plat_stub.c`; a fight tick is two blanks, so 33.4 ms is on time), `frame_end` and `picture` (render thread,
around `GsGpu_FrameEnd` in `gs_core.c`). Code: `port/src/gs/perf_stats.c`. Use: turn it on, play a fight, send the log.
