# Address-space reservations and memory notes (Android engine)

Read from the sources on 2026-12-19. Nothing here was measured on a device; sizes are address space unless stated.
Anything marked "compatibility-critical" is fixed by the recompiled game's 32-bit addresses and must not move.

## The 4 GB window (compatibility-critical)
The loader (`port/engines/bt3/android/native/loader.cpp`) reserves a 4 GB range that starts on a 4 GB boundary, loads `libbt3.so` 0x20000000
into it, and runs the game on a thread of its own. A game address `a` is the pointer `PORT_WINDOW + a`
(`port/src/port_addr.h`: `Port_Ptr` / `Port_Addr`; `PORT_WINDOW = __ehdr_start - 0x20000000`). `map_at()` in
`port/src/plat_mem.c` only maps `MAP_FIXED` ranges that lie wholly inside that window, and `plat_android_entry.c`
refuses to start if the library is not where it needs to be.

| Window address | Size | What | Notes |
|---|---|---|---|
| 0x00100000 .. 0x002FF180 | ~2 MB | The game's program data, copied in from the user's disc at start (`gPortDataStripped`, `<program>.dat`) | Compatibility-critical |
| 0x003BE000 .. 0x02000000 | ~28 MB | The game heap (`HEAP_BASE`/`HEAP_END`); `Port_Malloc` is a bump allocator starting at `HEAP_FIRST` 0x003BE730 | Mapped in full at start; a block that does not fit ends the program with a message |
| 0x02000000 .. 0x03000000 | 16 MB | The game's stack (`STACK_BASE`/`STACK_SIZE`); the Android thread's own stack lies here | Compatibility-critical |
| 0x10000000 | 64 KB | Hardware registers | |
| 0x12000000 | 8 KB | GS registers | |
| 0x13000000 .. 0x1F000000 | 192 MB (`LOW_ARENA_SIZE`) | Port blocks the game points at (`Port_LowAlloc`); pages are taken on first use | Address space only |
| 0x20000000 .. | the library | `libbt3.so` (code and the data tables; their pointers are fixed up by section `bt3_fix`, `port/tools/elfwin.py`) | Compatibility-critical |
| 0x70000000 | 16 KB | Scratchpad | |

Everything between those ranges is unmapped on purpose: a stray game pointer faults instead of reading garbage.

## Page tracking for rollback (state.c)
`port/src/gs/state.c` can write-protect the heap and the low arena (`mprotect` + a SIGSEGV handler, `track_start()`) to know
which pages changed, and keeps shadow copies in `MAP_NORESERVE` mappings. It is armed lazily by the first `roll_save()`.
That only happens through the session calls in `state.c`; the online system that used it was removed on 2026-12-18, so
a normal run should never arm it. To confirm on a device: no "page tracking" lines in the log and no SIGSEGV handler
installed (`grep Sig /proc/<pid>/status`). If so, it is dormant cost-free code that a future online system will use.

## Interpolation storage (gs_draw.c)
"Smooth motion" keeps a previous picture, a blend picture and their signatures. They are allocated only when the setting
`interp` is above 0 (`interp_uniform_reserve`, grown together so capacities cannot diverge, previous picture kept if an
allocation fails). With the default 0 nothing is allocated. Nothing to change here.

## Candidates (not done; need measurements)
- The 28 MB heap and 16 MB stack are mapped up front. They are small next to the 4 GB reservation; the real pressure is the
  GPU texture caches (budget up to 32 MB on Android, `plat_device.c`) and the decoded textures, not this table.
- `LOW_ARENA_SIZE` is address space, not memory, so it costs nothing until used. Its high-water mark is not logged;
  adding a one-line log at shutdown would tell how much the low arena really needs.
