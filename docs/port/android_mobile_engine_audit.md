# DragonLR Mobile Engine — audit and current-state characterization

**Audit status:** static code audit completed; runtime measurements are historical and not a controlled A/B baseline  
**Audited branch:** `Optimization`  
**Audited HEAD:** `63867caeb5789ac107b40edf4e9daf3272e03c58`  
**Reference device:** Infinix Note 8 / X692, Android 10, Mali-G52 MC2, 8 logical CPUs, approximately 5.67 GB RAM  
**Scope:** Android packaging/runtime, game/render thread topology, GS/VU capture path, Vulkan submission/presentation, resource pools and memory layout  
**Code changes:** none. This document is an audit artifact, not an implementation.

## 1. Executive summary

DragonLR is not simply the unmodified PC engine running on Android. The current Android port already has mobile-specific behavior:

- A separate game thread with a reserved stack inside the compatibility address window.
- A render thread for the Vulkan backend, enabled by default where the logical-core heuristic permits it.
- A bounded Android texture-decode worker count (up to three by default).
- A Mali-only presentation thread.
- Texture and render-target reservation mechanisms.
- Vulkan feature fallback and an OpenGL fallback path.
- Several GS/VU paths already specialized to avoid unnecessary geometry expansion and draw overhead.

The main architectural opportunity is therefore not to replace the whole game engine. It is to make the existing mobile execution model more explicit, bounded and measurable.

**Highest-priority findings:**

1. **Thread topology is selected by coarse heuristics, not by measured device capacity or runtime pressure.** On the reference 8-logical-CPU Mali device, the game, render, three texture workers and present thread can all exist. The decoder workers are mostly asleep outside texture decode, so this is not six continuously busy threads, but the design can create contention during asset-heavy frames.
2. **The threaded renderer copies the DMA/GIF list into a growable frozen buffer before handing it to the render thread.** This protects against the game mutating source data while rendering, but adds per-list memory traffic and can call `realloc` when capacity grows.
3. **The render loop uses a 1 ms timed wait to pump window/input events while idle.** This may create unnecessary wakeups; its real CPU and battery cost has not been measured.
4. **The GS capture layer allocates large maximum-capacity arrays up front.** Estimated capacity is about 68.1 MiB of virtual allocations for the principal arrays on arm64. Interpolation allocates another estimated 78.6 MiB of virtual capacity on first frame-end initialization even when the setting defaults to off. These are allocation capacities, not proof that all pages become resident in RAM.
5. **GPU submission/presentation ownership is split on Mali.** The code explicitly avoids this on Adreno because concurrent command-pool use has caused driver crashes there. This is a portability and synchronization boundary that the mobile backend should formalize.
6. **The spare texture pool is deliberately conservative but may not be able to refill during sustained heavy scenes.** Its current 6 ms quiet-frame gate and one-resource-per-frame policy avoid adding work to busy frames, but can leave misses during combat.

The evidence supports beginning the mobile redesign with **frame scheduling and ownership, DMA-list handoff, transient memory, and GPU resource lifetime**. It does not support a wholesale rewrite or a claim that the GPU itself is the only bottleneck.

## 2. Audit method and limits

Reviewed current source at the audited HEAD, including:

- `port/src/gs/gs_core.c`
- `port/src/gs/gs_draw.c`
- `port/src/gs/gs_draw.h`
- `port/src/gs/gs_gpu.c`
- `port/src/gs/gs_vu1.c`
- `port/src/plat_mem.c`
- `port/android/app/build.gradle`
- `port/android/app/src/main/AndroidManifest.xml`
- `port/android/app/src/main/java/com/dragonlr/bt3/GameActivity.java`
- `port/android/build.sh`
- `port/android/loader.cpp`

This is a static architecture audit plus characterization of previously supplied diagnostics. It is not a fresh Perfetto capture, a new benchmark, or a full line-by-line audit of SDL's Android Java implementation and every game subsystem.

The historical performance logs came from different sessions and are **not** a controlled comparison of the same map, temperature, settings and build. Use them to locate likely costs, not to rank builds or claim causal improvement.

## 3. Android target and packaging envelope

Current Android build configuration:

| Setting | Current value | Consequence |
|---|---|---|
| `minSdk` | 29 | Android 10 or newer. |
| `targetSdk` | 35 | Current target API configuration. |
| NDK | 27.2.12479018 by default | Toolchain version is pinned unless overridden by CI environment. |
| ABI filter | `arm64-v8a` only | 32-bit ARM-only devices are not supported by this APK. |
| SDL | 3.4.12 | SDL GPU Vulkan and OpenGL ES are built in Android script. |
| Vulkan manifest feature | Optional | Installation is not restricted to devices declaring Vulkan support; runtime backend fallback still matters. |

The Android build script configures SDL with `SDL_GPU=ON`, `SDL_VULKAN=ON` and `SDL_OPENGLES=ON`, then builds the game for `aarch64-linux-android29`.

**Implication:** “Android básico” currently means a relatively modern Android 10+ ARM64 phone, not every low-end Android device. If support for 32-bit ARM or Android versions older than 10 is desired, that is a separate compatibility and build-matrix decision. Do not widen support by changing ABI filters alone.

The manifest does not request `android:largeHeap`. The game activity runs in a separate Android process named `:game`. The custom `GameActivity` installs crash/session diagnostics and handles activity/UI behavior; it does not itself override `onTrimMemory` or `onLowMemory`. SDL's inherited lifecycle behavior needs a separate audit before adding memory-pressure callbacks.

## 4. Current execution and thread topology

### 4.1 Threads identified in source

| Thread / worker | Creation and role | Current policy | Audit note |
|---|---|---|---|
| Android launcher/UI | Java activity and SDL lifecycle | Android-managed | Separate launcher and game process. |
| Game thread | `Port_AndroidMain` creates a pthread and runs the game's `main` on a custom stack | One thread | Required by the 4 GB compatibility address-window arrangement. |
| GS render thread | `gs_core.c: render_thread` | Enabled by default for GPU mode unless OpenGL, macOS, or <=2 logical CPUs; setting/env can override | Runs backend initialization and consumes a frozen list while game computes. |
| Texture decode workers | `gs_draw.c: tex_decode_worker` | Default Android cap 3; computed from logical CPUs minus two; caller also decodes; created lazily and detached | Up to three persistent sleeping workers; only large texture jobs are shared. |
| Present thread | `gs_gpu.c: present_main` | Mali family only | Submits/presents command buffers separately from render thread. |
| Audio callback/system threads | SDL/Android audio stack | Platform-managed | At least one callback thread is explicitly referenced in Android shutdown handling. |

For the reference device (8 logical CPUs), default policy implies:
- Render thread: enabled if GPU backend is Vulkan and the setting remains at its default.
- Texture decode workers: 3.
- Present thread: enabled if GPU family detection identifies Mali.

That can mean **game + render + three decoder workers + present** exist during a large texture decode, in addition to platform-managed audio/UI threads. This is a thread-count observation, not proof of simultaneous full CPU utilization. The decoder workers sleep between jobs.

### 4.2 Render-thread handoff

Current sequence:

1. The game produces a DMA/GIF list.
2. With threaded rendering, `gs_core.c` walks the list and copies each tag and payload into `sFrozen`.
3. The render thread is signaled and replays the frozen copy through `run_frozen()`.
4. The game may compute the next tick while the renderer consumes the snapshot.
5. Other operations that touch shared GS/backend state wait for the renderer to become idle.

The frozen buffer starts at 1 MiB of 32-bit words (4 MiB) and doubles through `realloc` as required. It retains its high-water allocation. This is a correctness-oriented snapshot mechanism: it avoids the game mutating DMA list memory while the renderer reads it.

**Characterization:** this design has a clear ownership boundary but pays for a full CPU-side copy of the list and may grow dynamically during a frame. It is a strong candidate for a bounded, frame-owned snapshot/ring design, but only after the lifetime and two-list synchronization rules are formally documented. Removing the copy without a replacement ownership protocol would reintroduce a data race.

### 4.3 Idle event pumping

The render thread uses a 1 ms timed condition wait and pumps input/window events after timeout while no render job is pending.

**Risk to measure:** frequent wakeups may add CPU scheduling overhead and battery use during idle/wait periods. Do not change the interval until input latency and wakeup frequency are captured.

## 5. GS capture buffers and memory capacity

The public limits in `gs_draw.h` are large fixed maxima. The principal arrays are allocated with `malloc` during GPU initialization.

Estimated arm64 capacity from current limits and structure layouts:

| Buffer | Capacity | Approximate allocation |
|---|---:|---:|
| Standard vertices | 1,048,576 × 28 bytes | 28 MiB |
| VU vertices | 524,288 × 48 bytes | 24 MiB |
| VU indices | 1,048,576 × 4 bytes | 4 MiB |
| VU uniforms | 8,192 × 400 bytes | 3.13 MiB |
| Draw records | 65,536 × approximately 144 bytes | 9 MiB |
| **Principal total** | | **approximately 68.1 MiB** |

These are maximum allocation capacities, not measured resident-set size. Actual pages may remain uncommitted/unfaulted until touched. The draw-record estimate depends on the arm64 ABI layout; it should be confirmed with a compile-time `sizeof` report before any allocator redesign.

### 5.1 Interpolation allocations

On the first `GsGpu_FrameEnd` initialization, the code allocates interpolation buffers regardless of whether the configured interpolation mode is zero. The setting defaults to zero, but allocations are still requested.

Estimated additional virtual allocation capacity:

| Buffer | Approximate allocation |
|---|---:|
| Previous + blended VU uniform arrays | 6.25 MiB |
| Previous + blended standard vertex arrays | 56 MiB |
| Previous + current primitive arrays | 16 MiB |
| Primitive-used flags | 0.33 MiB |
| Signature arrays | 0.06 MiB |
| **Total** | **approximately 78.6 MiB** |

Again, this is allocated capacity, not proof that all pages are resident when interpolation is off. Nevertheless, allocating large optional-feature buffers when the feature is disabled is avoidable allocator/address-space pressure and complicates low-memory behavior.

**Recommended first memory improvement:** make optional interpolation storage lazy and allocate it only when interpolation is enabled, with checked allocation failure and clean fallback. This should be a small, isolated change after verifying lifecycle and setting transitions.

### 5.2 Compatibility memory regions

Android reserves a 4 GB address window for the original program layout. The current Android memory layer maps:

- The original game heap at its expected compatibility address (roughly 28 MiB).
- A 16 MiB custom game-thread stack.
- A 192 MiB low-address arena for port-owned blocks, with pages taken as used.
- GS/hardware/scratchpad compatibility regions at fixed offsets.

The 192 MiB arena is an address-space reservation, not a claim that 192 MiB of physical RAM is committed at startup. These addresses and save-state interactions are compatibility-critical. Do not relocate or shrink them as part of ordinary memory tuning.

## 6. Render and backend architecture

### 6.1 Existing separation

The current split is already useful:

- `gs_core.c`: DMA chain handling, VIF/VU execution coordination and render-thread handoff.
- `gs_draw.c`: GS state interpretation, texture lookup/decode, VU HLE output, geometry and draw-list capture.
- `gs_gpu.c`: SDL GPU device, Vulkan resources, pipelines, uploads, render passes, submission and presentation.
- `gs_gl.c`: OpenGL backend.

The `GsBackend` interface in `gs_draw.h` already provides a seam between captured GS draws and backend-specific GPU objects. The mobile renderer can evolve around this boundary rather than replacing GS compatibility.

### 6.2 Draw packet state contract

A draw record contains target, texture, sampler, pipeline, blend/misc state, scissor, geometry range, uniform index and related GS metadata. The backend replays this recorded list.

This is a promising packet architecture, but it is not yet a fully independent immutable command stream: it references shared arrays and backend handles, and the producer/replay lifetime is coordinated by existing global state.

**Recommendation:** formalize packet ownership and frame arenas before changing batching or sorting. Preserve order and all GS state dependencies. Only merge adjacent draws after proving identical relevant state and exact uniform compatibility.

### 6.3 Vulkan device and capability handling

Android attempts normal SDL GPU device creation, then retries without optional features that shaders do not require, and can fall back to a final path without depth clamping. The code records adapter/driver information. The app manifest marks Vulkan as optional, and SDL is built with OpenGL ES enabled.

This is a good capability-first starting point. Keep it. The next audit should enumerate every optional feature used by the renderer and verify that each fallback is correct on real Mali and Adreno devices.

### 6.4 Split presentation ownership

The Vulkan backend has a dedicated present thread on Mali. The source comment records that the present thread submits while the render thread acquires/begins other command buffers from the same pools. It notes Vulkan external-synchronization requirements and a history of Adreno driver crashes, so the extra thread is restricted to Mali.

This is an explicit device-family workaround and a portability boundary. It should not be generalized to other GPUs. The long-term mobile architecture should have a single, documented backend submission owner or an SDL/Vulkan-supported synchronization contract that is valid across drivers.

### 6.5 GPU timing limits

Previous reference-device diagnostics reported GPU timestamp queries unavailable (zero valid bits/period). Therefore:
- `submit`, `present`, acquire waits and CPU-side render timings are not GPU execution time.
- The project must continue to distinguish CPU preparation, driver blocking, queue submission and actual GPU execution.
- A future GPU timing path should be capability-checked and should emit an explicit unavailable reason.

## 7. Resource and texture management

### 7.1 Texture decode

Texture decoding divides large images into 16-row chunks. Up to three Android worker threads plus the caller can decode concurrently. Small textures below 16,384 pixels stay on the caller to avoid worker wakeup overhead.

This is already a sensible coarse-grained optimization. The missing piece is runtime scheduling: the number of workers is chosen once from logical CPU count and does not adapt to thermal pressure, game-thread stalls, render queue depth or memory pressure.

### 7.2 Texture spare pool

Current policy in `gs_gpu.c`:

- 24 possible size classes.
- Maximum 32 spare images per size class.
- 96 MiB total pool cap.
- Only RGBA8, one mip level, power-of-two dimensions up to 1024 are eligible.
- Demand is smoothed with a Q8 EMA (one-eighth new sample); target is approximately four lists of smoothed demand plus two spare images, capped at 32.
- Refill only when the previous draw/list took no more than 6 ms.
- At most one image is created per frame, with a 1 ms scheduling budget; a single SDL texture creation can exceed that budget.
- Released images are not returned to the spare pool because the GPU may still be reading them.

Historical pool diagnostics:
- Build 1122: approximately 3.5% reuse (145 hits / 4,182 eligible requests), 116 spare images made.
- Build 1179: approximately 13.4% reuse (537 hits / 4,006 eligible requests), 797 spare images made.
- These sessions were not a controlled same-scene A/B test. The higher reuse ratio is evidence that the revised reservation policy changed pool behavior, not proof of higher FPS.

The safe future improvement is not to recycle released images immediately. First introduce explicit GPU-completion-aware retirement, then measure whether retired resources can safely re-enter a compatible pool.

### 7.3 Resource-creation spikes

Previous logs showed occasional SDL GPU texture-creation spikes in the tens of milliseconds, while CPU texture decode and upload were often much smaller. This suggests driver/resource creation can be a source of frame spikes, but the logs do not prove every spike occurs in combat or that prewarming all textures is affordable.

Priority: collect creation latency by size/format/use and separate CPU-side creation call time from upload and GPU completion.

## 8. Historical performance characterization

These numbers are included as clues from prior supplied logs, not a current baseline:

| Build/log | Observation | Interpretation |
|---|---|---|
| 1107 | 117 3D pacing blocks; arithmetic average about 21.27 FPS; long middle segment around 19–22 FPS | Sustained pacing below 30 FPS in that session. |
| 1107 | Draw-list preparation averaged about 24.22 ms in sampled frames; VU1 vertex-program path about 15.97 ms; issue-draws about 12.99 ms | CPU-side preparation and submission are material costs; categories overlap and must not be summed. |
| 1122 | 120 3D pacing blocks; arithmetic average about 20.68 FPS | Similar broad performance range, but not controlled against 1107. |
| 1122 | Last samples showed list preparation about 15–18 ms, issuing draws about 8–12 ms, and wait-previous-present up to about 10 ms | Multiple CPU/driver pipeline stages contribute; not a direct GPU-time breakdown. |
| 1179 | Pool reuse approximately 13.4%; 3D average reported around 20.48 FPS | Pool behavior changed; no causal FPS conclusion because scene/test conditions were not controlled. |

Additional prior findings:
- VU1 HLE time was a persistent CPU cost in earlier samples, but per-program timing includes nested draw calls and is not pure interpreter compute.
- GS IMAGE transfer was usually a small cost in combat samples, with isolated spikes.
- Texture lookup/hash cache behavior was already highly effective; lookup was not the dominant recurring cost.
- Actual GPU timestamp data was unavailable on the reference device in the prior timestamp probe.

**Working diagnosis:** CPU-side GS/VU preparation, draw-list generation/replay, driver/resource creation and synchronization/presentation waits are all plausible contributors. Current evidence does not isolate one exclusive bottleneck.

## 9. Findings ranked by priority

| Priority | Finding | Confidence | Next evidence needed |
|---|---|---|---|
| P0 | Need explicit frame/thread/resource ownership model | High | Thread timeline and queue/ownership map. |
| P0 | DMA list is copied into a growable snapshot before render-thread replay | High | Bytes copied/list, copy duration, realloc count and capacity high-water mark. |
| P0 | Current frame timings cannot reliably separate GPU execution from driver waits | High | Validate timestamp support; Perfetto CPU/driver timeline. |
| P1 | Worker count is a one-time logical-core heuristic | High | Perfetto per-thread CPU utilization, wakeups, queue wait and thermal state. |
| P1 | Large optional interpolation buffers are allocated even when interpolation defaults off | High | Runtime allocation/RSS measurement and allocation-failure behavior. |
| P1 | Render thread polls events on a 1 ms timed wait | High (code fact), low (performance impact) | Wakeup frequency, CPU residency and input latency. |
| P1 | Mali-only split present submission is driver-specific | High | SDL/Vulkan synchronization review and cross-vendor validation. |
| P1 | Texture resource creation can spike; pool reuse is constrained by safe GPU lifetime | Medium-high | Creation latency histogram and deferred-retirement backlog. |
| P2 | Fixed maximum GS capture arrays may over-reserve capacity for low-end devices | High (capacity fact), medium (memory impact) | Resident-set/high-water usage by scene and overflow telemetry. |
| P2 | Android build currently excludes 32-bit ARM and Android <10 | High | Product support decision and separate compatibility/build tests. |

## 10. Phase 0 measurement plan

Before changing behavior, capture three repeatable runs on the reference device and one clean baseline run without intrusive diagnostics.

### Required test conditions

- Same demanding map, same combat setup and same camera/character conditions.
- Same internal resolution, render backend, frame cap and visual settings.
- Disable `gpu_time_probe` for ordinary FPS runs; it can introduce waits/flushes.
- Keep the device in comparable thermal condition; record Android thermal status and battery/charging state.
- Record exact APK build number and commit SHA in each log.
- Use short consistent runs and avoid comparing a cold first run with a thermally saturated later run.

### Required new or verified measurements

1. **Thread timeline:** game, render, texture decode, present and audio callback thread activity; runnable/blocked time; context switches; wakeups.
2. **Render handoff:** DMA blocks, bytes copied to `sFrozen`, copy duration, realloc count, buffer high-water capacity, wait time for render idle.
3. **Frame queues:** render job enqueue-to-start latency, render completion latency, present handoff/flush wait and maximum queue depth.
4. **Memory:** process RSS/PSS, native heap, graphics memory where available, allocation high-water marks and Android memory-pressure events.
5. **Capture arrays:** actual `sizeof` values and allocated bytes; peak used counts versus maximum capacities for vertices, VU vertices, indices, uniforms and draw records.
6. **Texture work:** decoder worker count, per-worker busy time, job size, wakeup/wait time, decode duration, texture create/upload latency by size.
7. **GPU:** supported timestamp query capabilities and a separate actual-GPU-time test if valid; otherwise label GPU time unavailable.
8. **Thermals:** thermal status/frequency changes alongside frame pacing.

Suggested tools: Perfetto/System Trace for scheduling and CPU slices, Simpleperf for hot functions, Android memory diagnostics for RSS/PSS/native heap, and the existing DragonLR diagnostics for GS/VU/resource counters.

## 11. Phase 0 instrumentation now implemented

The `Optimization` branch now contains low-frequency Android telemetry, enabled by default on Android and disabled on other platforms. Set `BT3_MOBILE_PROFILE=0` to suppress it where environment overrides are available. It does not change render policy, thread count, buffer capacity or GPU resource lifetime.

The session log captures:

| Log prefix | Cadence | Data |
|---|---|---|
| `mobile-freeze` | Every 60 frozen lists | Latest snapshot bytes/capacity, observed maximum snapshot size, block count, realloc count/time and snapshot traversal/copy elapsed time. |
| `mobile-render` | Every 60 rendered lists | Queue delay and replay elapsed-time averages/maxima, plus timed idle wakeup count. |
| `mobile-render-wait` | Every 60 waits that actually block | Total, average and maximum game-thread wait elapsed time. |
| `mobile-decode` | Every 60 GS frames | Configured decode workers, decode jobs, worker elapsed-time sum, caller elapsed time and caller wait for workers. Worker elapsed values can overlap and are not CPU utilization. |
| `present-thread` | Existing 30-frame summary | Present-thread submit/present elapsed time and render-side wait time; now emitted when mobile profiling is enabled. |
| `mobile-memory` | Every 120 GS frames | `/proc/self/status` RSS, HWM, virtual size and data size, game heap bump usage, and low-arena allocation high-water mark. |

Interpretation limits:
- Snapshot elapsed time includes walking the DMA chain and copying its blocks; it is not a pure memcpy benchmark.
- Queue/replay/present measurements are CPU-side elapsed durations and can include driver blocking. They are not GPU execution timestamps.
- Worker elapsed time is summed across workers, so parallel intervals overlap; do not sum it with caller time as if the values were serial.
- Low-arena high-water is allocated address range reached, not current live allocation. RSS/HWM are process-wide resident-memory readings, not graphics-only memory or PSS.
- Timed idle wakeups count the render thread's 1 ms event-pump timeouts; they do not establish CPU utilization.
- Logging is deliberately sampled and low frequency. Use Perfetto/System Trace for per-thread CPU scheduling, runnable time, context switches and true wakeup attribution.

The instrumentation is diagnostic only. It does not yet provide a complete per-thread CPU-time breakdown or Android PSS/graphics-memory accounting.

## 12. Phase 0 exit criteria

Do not start a broad refactor until the following artifacts exist:

- A thread/ownership diagram with every GPU API owner identified.
- A measured frame timeline separating CPU work, blocked waits, submit and present.
- A memory table with both allocation capacity and observed resident/high-water usage.
- A render-list snapshot report showing copy bytes/time and realloc behavior.
- A same-scene baseline from at least three runs, with median and p95 frame time.
- A capability report for Vulkan timestamps and optional GPU features on the reference device.
- A list of compatibility invariants and regression scenes.

## 13. Recommended order after the audit

1. Add low-overhead characterization counters only; no rendering policy changes.
2. Make interpolation allocations lazy if the audit confirms no hidden dependency and test disabled/enabled transitions.
3. Instrument frozen-list bytes, copy time, reallocations and capacity; design a bounded double/triple-buffered snapshot only after confirming source-list lifetime.
4. Add scheduler telemetry before changing worker counts or priorities.
5. Formalize single-owner GPU submission and resource retirement before modifying the Mali presentation strategy or recycling released resources.
6. Revisit pool refill and prewarming only after resource creation and completion timing are measurable.

## 14. Source navigation

- Thread and DMA-list handoff: `port/src/gs/gs_core.c`
- GS capture buffers, draw records, texture decode: `port/src/gs/gs_draw.c`, `port/src/gs/gs_draw.h`
- Vulkan resources, pools, command buffers, present thread: `port/src/gs/gs_gpu.c`
- VU HLE and interpreter selection: `port/src/gs/gs_vu1.c`
- Android compatibility address window and allocator: `port/src/plat_mem.c`
- Android ABI/API/toolchain: `port/android/app/build.gradle`, `port/android/build.sh`
- Android app lifecycle: `port/android/app/src/main/AndroidManifest.xml`, `GameActivity.java`

## 15. Audit decision

**Phase 0 static audit is complete. Initial in-engine runtime telemetry is implemented; device capture and Perfetto characterization are still pending.**

The first engineering task should be instrumentation of thread scheduling, frozen-list handoff and memory high-water usage. The first likely low-risk code change is lazy allocation of interpolation buffers when the feature is enabled, but it should be implemented only after a small targeted test confirms allocation failure and setting-transition behavior.

No game/render behavior was changed by this audit. Do not merge this proposal into `main` or begin a ground-up rewrite from these findings alone.
