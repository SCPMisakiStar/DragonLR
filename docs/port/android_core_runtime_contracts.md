# DragonLR Android Core Runtime — first reconstruction slice

**Status:** Phase 1 design contract. Implemented so far: the lifecycle observer `port/src/gs/core_runtime.c/.h` (section 9), observational only.
**Target branch:** `integration/android-reconstruction` (written against `Optimization`; the Android-only engine lives on both)
**Reference target:** ARM64 Android 10+, low-resource devices; X692 / Mali-G52 MC2 is the first validation device.

## 1. Scope of this slice

Establish the boundary between engine policy and Android/platform services. This is the first vertical slice of the reconstructed Android-first engine, not a replacement of the game runtime or PS2 compatibility layer.

This slice covers:
- monotonic time and frame-clock access;
- lifecycle and surface availability notifications;
- thread creation/join and stable thread identity;
- mutex/condition synchronization ownership;
- memory-pressure notifications and bounded-memory policy hooks;
- deterministic shutdown ordering.

It does not change rendering, simulation, worker counts, scheduling priorities, memory budgets, or gameplay behavior.

## 2. Design constraints

1. Core policy must not include Android Java/JNI types, Vulkan/SDL GPU objects, or Mali-specific decisions.
2. Platform services expose capabilities and events; Core decides what those events mean.
3. Hot-path calls must remain allocation-free and avoid virtual dispatch or unnecessary indirection.
4. All APIs must have explicit ownership, lifetime, failure, and shutdown semantics.
5. Existing `Port_*` and SDL facilities are the compatibility implementation until a call-site audit proves a safe replacement seam.
6. No global subsystem is physically moved merely to match the proposed directory map.
7. All new behavior is opt-in or observational until lifecycle and device tests pass.

## 3. Proposed logical contracts

These are contract shapes, not a mandate to introduce a new abstraction for every existing function. During implementation, map each contract to existing APIs first and add wrappers only where a real boundary is missing.

### Platform services

| Contract | Required behavior | Failure / lifetime rule |
|---|---|---|
| Clock | Monotonic nanosecond timestamp; never wall-clock time for durations | Stable across process lifetime; document suspend behavior |
| Thread | Create, join, stable name and diagnostic thread ID | Join or explicitly detach; no silent lifetime ambiguity |
| Synchronization | Mutex and condition operations with documented predicate-loop usage | No destruction while waiters remain |
| Lifecycle | Foreground/background, pause/resume, surface-created/destroyed | Events are serialized; surface handles are borrowed and generation-scoped |
| Memory pressure | Low/critical notifications and current memory class/capabilities | Notification path must not allocate or perform blocking cleanup |
| Storage | App-private paths and bounded I/O service | File ownership and async completion are explicit |

### Core runtime

Core owns:
- runtime state transitions;
- frame/tick coordination policy;
- shutdown sequence and dependency order;
- diagnostics aggregation;
- configuration and conservative device-tier policy.

Core does not own:
- Android Activity or JNI objects;
- Vulkan device/swapchain objects;
- GS/VU emulation state;
- game simulation memory or compatibility address mappings.

## 4. Lifecycle state model

The initial state model is:

```text
UNINITIALIZED
    -> INITIALIZING
    -> READY <-> PAUSED
    -> SURFACE_READY <-> READY
    -> STOPPING
    -> STOPPED
```

Implementation must define whether pause and surface loss can overlap; the state representation must support both independently rather than assuming that a resumed Activity always has a valid graphics surface.

Required invariants:
- No rendering submission occurs without a valid surface generation.
- Surface recreation does not recreate unrelated Core services.
- Pause/resume does not duplicate worker pools or audio devices.
- Shutdown is idempotent and stops producers before consumers.
- Every asynchronous callback is either drained or invalidated by a generation token before its owner is destroyed.

## 5. Shutdown dependency order

The concrete order must be reconciled with current ownership before implementation. The default dependency rule is:

1. Stop accepting new game/frame work.
2. Stop producers and wake blocked workers.
3. Join engine-owned workers and render/presentation tasks.
4. Retire or wait for GPU-owned resources using the existing completion protocol.
5. Release graphics/audio/input resources.
6. Release asset and memory services.
7. Destroy synchronization primitives and platform state.

Never replace GPU-completion-aware retirement with immediate destruction.

## 6. Device policy

Device classification is based on runtime capabilities and current conditions, not hard-coded model names. Initial policy inputs may include:
- logical CPU count and available scheduler hints;
- Android memory class and memory-pressure signals;
- GPU vendor/renderer/driver and supported backend features;
- display/presentation capabilities;
- thermal status where reliably available.

This first slice records capabilities only. It does not alter worker count, thread affinity, render-thread enablement, resolution, or quality settings.

## 7. Implementation sequence

1. Inventory current lifecycle entry points, thread creation sites, synchronization objects, and shutdown paths.
2. Build an ownership/dependency table for each service and identify existing `Port_*`/SDL APIs that already satisfy it.
3. Add the thinnest C-compatible adapter only for a proven boundary; avoid broad renames and source moves.
4. Add lifecycle transition and repeated surface recreation tests where the current harness permits.
5. Add diagnostics for state transitions, thread IDs, and shutdown completion; keep logging out of frame hot paths.
6. Validate Android CI, startup, gameplay, pause/resume, surface recreation, and clean shutdown before migrating another domain.

## 8. Acceptance gates

This slice is complete only when:
- the service ownership table is documented against actual source call sites;
- no duplicate clock/thread/synchronization implementation is introduced;
- lifecycle transitions are deterministic and safe under repeated pause/resume;
- surface recreation does not leak or duplicate resources;
- shutdown joins owned threads and respects GPU resource retirement;
- Android CI passes and runtime smoke tests show no regression.

A documentation commit or a successful CI build alone does not complete the runtime reconstruction.

## 9. Service ownership against the code (inventory, 2026-12-23)

| Contract | Who owns it today | Where |
|---|---|---|
| Lifecycle (pause/resume) | Java `GameActivity.onPause/onResume` -> JNI `nativeAppPause` -> `Android_GameApiAppPause` (loader_api.cpp, under `ApiCallGuard`) -> `Port_AndroidAppPause` (plat_stub.c) which stops the game at its next blank (`app_pause_wait`) and writes the settings | `GameActivity.java`, `loader.cpp`, `loader_api.cpp`, `plat_stub.c` |
| Surface / window | SDL3 (Android backend) and the render thread's event loop; the Vulkan swapchain is recreated by SDL_GPU. No Core record existed | `gs_gpu.c` (`vk_frame_end` event loop) |
| Memory pressure | `onTrimMemory` (RUNNING_LOW and up) and `onLowMemory` -> `nativeTrimCaches` -> `Android_GameApiTrimCaches` (own worker thread, synchronous fallback) -> `Port_AndroidTrimCaches` (plat_fcache.c) -> `Gs_AndroidTrimTransientMemory` | `GameActivity.java`, `loader_api.cpp`, `plat_fcache.c`, `gs_core.c` |
| Thermal | `PowerManager` listener -> `nativeThermal` -> `Port_AndroidThermal` (gs_interp.inc), which caps Smooth motion | `GameActivity.java`, `gs_interp.inc` |
| Threads | `Port_ThreadName` (port_thread.h) names every engine thread; the render thread `bt3-render`, the Mali present thread, the cache-trim worker and the game thread are created where they are used | `docs/port/threads.md` |
| Stop | `SDL_EVENT_QUIT` / Escape -> `exit(0)` in the render thread's event loop; `GameActivity.onDestroy` only records a diagnostic. There is no ordered join of the engine's threads | `gs_gpu.c`, `GameActivity.java` |

### What `core_runtime` does (this commit)

- Keeps one state (`UNINITIALIZED -> INITIALIZING -> READY <-> PAUSED -> STOPPING -> STOPPED`), the surface (available + generation) and counters (pauses, resumes, surfaces lost, memory-pressure events, duplicate and late events), under one mutex, with no allocation and no per-frame calls.
- Is fed from the existing entry points: `Port_AndroidAppPause`, `Port_AndroidThermal`, `Port_AndroidTrimCaches` and SDL's window / low-memory / terminating events in the render thread's event loop. Quit and Escape record `STOPPING` before `exit(0)`.
- Logs each change as `bt3: core: ...` (lifecycle, surface generation, memory pressure) and counts events that change nothing, so repeated pause/resume and surface loss can be read from a log.
- Does NOT change what the game does: the pause wait, the cache trim, the thermal cap and the exit stay as they were.

### Still open (next slices, each needs a device log first)

- Whether SDL reports the surface loss/creation of Android as the window events used here (the log will show it); if not, the surface hook moves to what SDL really sends.
- An ordered stop: today `exit(0)` ends the process without joining the render, present and trim threads. Defining that order (section 5) is the next behavioural change and needs its own test on a device.
- The invariant "no rendering submission without a valid surface generation" is not enforced yet; the observer only records.
