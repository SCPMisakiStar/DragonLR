# DragonLR Mobile Engine — audit and current-state characterization

> **Branch note (2026-12-23):** the Android-only work is now merged on `integration/android-reconstruction` (the team's shared branch); `Optimization` is paused. References to `Optimization` below are the original target; do not read this document as a description of the current integration HEAD.

**Audit status:** static code audit completed; first runtime characterization captured on the reference device; repeated baseline and Perfetto trace still pending  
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
- `port/engines/bt3/android/native/loader.cpp`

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

**Phase 0 static audit and first device capture are complete. Repeated same-scene runs and a Perfetto trace are still pending.**

The first capture confirms that the new telemetry is active and provides a usable initial baseline. It does not yet satisfy the three-run baseline gate. Before structural refactoring, repeat the same scenario and add system-level scheduling and memory attribution.

No game/render behavior was changed by this audit. Do not merge this proposal into `main` or begin a ground-up rewrite from these findings alone.


## 16. First runtime characterization — build 1291

**Capture:** `diagnostics/session_20261216_072602_1291.txt`  
**Build:** `0.1.39.6-android.1291`  
**Device:** Infinix X692, Android 10 / API 29, 5.67 GB RAM  
**Backend:** SDL GPU / Vulkan, ARM Mali-G52 MC2, driver 20.0.0  
**Internal resolution:** 512 × 448 (1.00×)  
**Session window:** 07:26:02–07:32:06, 6 minutes  
**GPU timestamps:** unavailable (valid bits 0, period 0 ns).

### 16.1 Frame pacing

The log contains 131 blocks of 60 backend intervals:

| Metric | Result |
|---|---:|
| Arithmetic mean of block FPS | 25.67 FPS |
| Median block FPS | 26.3 FPS |
| 10th percentile block FPS | 20.8 FPS |
| 90th percentile block FPS | 29.9 FPS |
| Lowest / highest block | 19.8 / 30.7 FPS |
| Mean block interval | 39.50 ms |

The first 30 blocks averaged about 26.81 FPS, the middle 70 about 26.33 FPS, and the final 31 about 23.09 FPS. This shows meaningful variation and a weaker final segment, but the log does not contain thermal-state or CPU-frequency data. It is therefore not enough to attribute the decline to thermal throttling. The capture is one run, not a controlled comparison against an earlier build.

### 16.2 Render thread and game-thread synchronization

- Render queue delay: average **0.054 ms**, 95th percentile about **0.089 ms**, maximum **3.103 ms**.
- Render-list replay elapsed time: average **27.07 ms**, median **33.10 ms**, 90th percentile **40.80 ms**, maximum **82.08 ms**.
- The game thread reported 104 groups of 60 blocking waits. The mean of the group averages was **22.13 ms**; median group average **21.65 ms** and 90th percentile **25.35 ms**. One maximum wait of **3.92 seconds** is an outlier and must not be treated as normal combat-frame cost.

**Interpretation:** the queue itself is not showing sustained backlog; jobs generally begin quickly. The expensive part is the work performed after the render thread receives a list, and the game thread frequently has to wait for that work to finish. This makes render-list replay, draw preparation and backend calls a higher-priority investigation than queue data structure changes. Replay elapsed time is CPU-side wall time and may include driver blocking; it is not pure CPU compute or GPU execution time.

### 16.3 DMA snapshot / frozen-list handoff

Across 174 telemetry windows:

- Average snapshot traversal/copy elapsed time: **2.02 ms**.
- 90th percentile: **3.07 ms**; maximum: **5.79 ms**.
- Average latest snapshot size: about **3.54 MiB**.
- Maximum observed snapshot size: **7.64 MiB**.
- Frozen buffer capacity reached **8 MiB**.
- No reallocations were reported inside the sampled 60-list windows.

**Interpretation:** the snapshot is measurable work, but this capture does not identify it as the dominant recurring cost. Keep the ownership-safe copy for now. Any ring/double-buffer replacement must preserve the producer/consumer lifetime contract and should be justified by repeated measurements.

### 16.4 Texture decode workers

Three workers were configured. Most 60-frame windows contained no decode jobs; occasional bursts occurred during resource loading. The largest observed window reported 11 decode jobs, with worker elapsed-time sum below 1 ms in the sampled records.

**Interpretation:** texture decoding is not a persistent bottleneck in the measured combat portion. Do not reduce or increase worker count based on this single capture. The current counters measure elapsed work, not per-thread CPU utilization.

### 16.5 Process memory

The process-wide `/proc/self/status` readings from build #1291 show:

| Metric | Beginning of capture | Peak / end |
|---|---:|---:|
| RSS | 694,656 KiB (~678 MiB) | Peak 1,398,288 KiB (~1,366 MiB); end 1,391,176 KiB |
| HWM | 698,512 KiB | 1,398,320 KiB |
| Game heap bump usage | 27,890 KiB | 27,890 KiB |
| Low-arena high-water | 672 KiB | 697 KiB |

RSS rose progressively through the session. The game heap and low arena remained nearly constant, so the growth is not explained by those two counters. RSS is process-wide and is neither PSS nor graphics-only memory; it can include native allocations and mapped driver/GPU-related memory. A single run cannot establish a leak.

**Priority follow-up:** add or collect `/proc/self/smaps_rollup` PSS/private/shared breakdown and Android `dumpsys meminfo` for the game process, then repeat the same route after a clean process restart. Check whether RSS reaches a plateau, continues growing, or falls after returning to menus. Do not change pool caps or allocator behavior based on RSS alone.

### 16.6 Draw preparation and presentation observations

Across 223 sampled `draw:` records, arithmetic averages were approximately:

- Draw-list preparation: **18.85 ms**.
- VU vertex-program path: **10.92 ms**.
- GS IMAGE transfers: **2.80 ms**.
- Texture lookups: **5.23 ms**.
- Issuing draws: **10.47 ms**.
- Waiting for previous present: **5.43 ms**.

These categories are nested/overlapping and must not be summed. The sample set also includes loading and resource-creation periods. In the final samples, list preparation ranged about 8.3–16.9 ms, VU work 4.9–11.1 ms, and issuing draws 5.7–9.9 ms.

The present-thread timings vary substantially over the full capture and are lower in the final samples (about 2.1–2.8 ms per frame). They are CPU-side elapsed times and may include driver waits. With Vulkan timestamp queries unavailable, they cannot be interpreted as GPU execution time.

### 16.7 Characterization conclusions

1. **Primary investigation target:** render-list replay and the work it performs. Queue delay is very low while replay time and game-thread waits are substantial.
2. **Secondary investigation target:** process memory growth. RSS increases by roughly 700 MiB during this session while the instrumented game heap and low arena remain almost unchanged. Attribute this before making allocator or resource-pool changes.
3. **Not currently primary:** DMA snapshot copy (about 2 ms average), texture decode workers (mostly idle), and GS IMAGE transfer in the final combat samples.
4. **Still unknown:** actual GPU execution time, per-thread CPU utilization, PSS/private memory attribution, thermal state and CPU frequency.
5. **No optimization is authorized by this capture alone.** Keep rendering semantics, thread count, pool limits and buffer ownership unchanged until the follow-up measurements distinguish the causes.

### 16.8 Next characterization gate

- Repeat the same demanding map and combat route twice more after clean process restarts.
- Keep the same build, resolution, settings and diagnostic configuration.
- Record whether the scene and test duration match; avoid comparing a loading segment with steady combat.
- Capture a Perfetto/System Trace covering game, render, present, texture workers and audio threads.
- Capture PSS/private/shared memory attribution and a post-session memory reading.
- Only then select the first structural change. The current evidence points first to render scheduling/replay and memory attribution, not a ground-up engine rewrite.


### 16.9 PSS instrumentation and trace collection

A follow-up instrumentation change now samples `/proc/self/smaps_rollup` every 600 GS frames (approximately every 10 seconds at 60 GS frames per second). It emits a separate `mobile-memory-pss:` record with PSS total, anonymous/file/shared-memory PSS, private clean+dirty, shared clean+dirty, SwapPss and an availability flag.

This is intentionally less frequent than the existing `mobile-memory:` status sample because `smaps_rollup` walks the process mappings and can cost more. If the kernel does not expose the file, the record reports `available 0`; no failure is raised and normal logging continues.

A companion capture procedure is documented in [android_mobile_engine_perfetto_guide.md](android_mobile_engine_perfetto_guide.md). It defines two more clean-process runs on the same build, a scheduler-focused Perfetto/System Trace, and memory observations after returning to menus. This is the remaining evidence gate before changing thread policy, resource pools, buffer capacities or renderer ownership.


## 17. Three clean-process runtime runs (build 1301)

Three additional independent Android process sessions were collected on the reference Infinix X692 using build `0.1.39.6-android.1301`:

| Session | 3D pacing blocks | Mean block FPS | Median block FPS | P10–P90 | PSS at last sample |
|---|---:|---:|---:|---:|---:|
| `075112` | 77 | 21.42 | 20.5 | 18.5–25.6 | 205,721 KiB (about 201 MiB) |
| `075556` | 43 | 21.30 | 19.3 | 17.0–26.8 | 226,101 KiB (about 221 MiB) |
| `075902` | 55 | 21.17 | 20.2 | 19.2–24.2 | 211,763 KiB (about 207 MiB) |

Across the 175 3D pacing blocks, the combined arithmetic mean is approximately **21.31 FPS**. The close per-session means (21.17–21.42 FPS) make the performance result repeatable across these process launches. The logs do not encode a machine-verifiable map identifier, so exact scene equivalence still depends on the test procedure.

### 17.1 Render handoff and replay

| Metric | Session 1 | Session 2 | Session 3 |
|---|---:|---:|---:|
| Render queue average across 60-list windows | 0.062 ms | 0.056 ms | 0.060 ms |
| Replay elapsed average across windows | 30.78 ms | 26.39 ms | 27.98 ms |
| Replay-window P90 | 45.09 ms | 47.70 ms | 43.84 ms |
| Maximum replay-window maximum | 118.18 ms | 110.81 ms | 120.81 ms |
| Game-thread blocking wait average | 24.00 ms | 25.23 ms | 24.06 ms |

**Interpretation:** enqueue-to-render queue delay remains negligible, while replay elapsed and game-thread waits remain substantial. The next investigation should focus on work performed during list replay and its scheduling/driver interactions, not on increasing queue capacity. Replay elapsed is wall-clock time and can include driver blocking; it is not a pure CPU-on-core measurement or GPU execution time.

### 17.2 DMA snapshot and texture workers

- Snapshot copy/traversal average: 2.49–2.76 ms per 60-list window; maximum observed window: 6.66 ms.
- Largest observed snapshot: approximately 7.61 MiB; no snapshot-buffer reallocations occurred in the sampled windows.
- Three texture decode workers were configured. Most telemetry windows reported zero decode jobs; caller wait for workers remained very small when jobs did occur.

This makes snapshot copying and texture decode less likely to be the dominant sustained cost in these sessions. The ownership-safe snapshot must remain in place until a replacement lifetime protocol is designed.

### 17.3 PSS and resident memory

PSS increased during every process session:

| Session | First PSS sample | Last PSS sample | Increase |
|---|---:|---:|---:|
| `075112` | 126,895 KiB | 205,721 KiB | +78,826 KiB |
| `075556` | 150,037 KiB | 226,101 KiB | +76,064 KiB |
| `075902` | 125,886 KiB | 211,763 KiB | +85,877 KiB |

The growth is predominantly reflected in the reported private clean+dirty total. RSS also rose during each session, reaching approximately 1.23–1.35 GiB, while the game's fixed heap and low-arena high-water counters remained stable. These measurements show a repeatable increase in the process working set, but **do not establish a memory leak**: texture/resource residency, allocator retention, mapped/shared memory and scene warm-up have not yet been separated. The `Pss_Anon`, `Pss_File` and `Pss_Shmem` subfields were reported as zero on all three runs; treat that breakdown as unavailable on this device/kernel rather than evidence that those categories consume no memory.

Next memory test: capture PSS/RSS after leaving the demanding scene and remaining in the menu, then after returning to the same scene. Compare whether private PSS falls, plateaus or continues increasing across another clean process.

### 17.4 Current conclusions and next evidence gate

1. The sustained 3D result is approximately 21.3 FPS across three independent launches; this remains below the 30 FPS target.
2. Render queue delay is not the limiting factor. Replay work and associated blocking remain the strongest software-side investigation target.
3. Snapshot copies are measurable but bounded, with no reallocations in these runs. Do not remove the snapshot ownership boundary.
4. Process PSS rises by roughly 76–86 MiB per session. This warrants memory attribution, not an immediate pool-size or allocator change.
5. GPU timestamp queries remain unavailable. No actual GPU execution-time conclusion can be drawn from present, acquire, submit or replay wall-clock measurements.

**Next required artifact:** one Perfetto/System Trace captured during the demanding scene, using the procedure in [android_mobile_engine_perfetto_guide.md](android_mobile_engine_perfetto_guide.md). It must include scheduler activity and CPU frequency/idle tracks so game, render, present and decoder threads can be classified as running, runnable or blocked. Until that trace and the post-scene memory samples are available, do not change thread count, queue policy, buffer capacities, texture-pool limits or renderer ownership based on these logs alone.


## 18. Runtime characterization — build 1350

**Capture:** `diagnostics/session_20261216_094927_1350.txt`  
**Build:** `0.1.39.6-android.1350`  
**Device:** Infinix X692, Android 10 / API 29, 5.67 GB RAM  
**Backend:** SDL GPU / Vulkan, ARM Mali-G52 MC2, driver 20.0.0  
**Internal resolution:** 512 × 448 (1.00×)  
**Session:** 09:49:27–09:52:17 (about 2 min 50 s); 5,044 GS frames  
**GPU timestamps:** unavailable (valid bits 0, period 0 ns).

### 18.1 Frame pacing

The log contains 63 blocks of 60 backend intervals marked `frame-pacing: 3D`:

| Metric | Result |
|---|---:|
| Arithmetic mean of block FPS | 27.86 FPS |
| Median block FPS | 28.5 FPS |
| 10th–90th percentile block FPS | approximately 22.1–30.0 FPS |
| Lowest / highest block FPS | 22.1 / 30.7 FPS |
| Mean block interval | 36.19 ms |
| Worst block maximum interval | 121.88 ms |

This is a better measured average than the three build-1301 sessions (~21.31 FPS), but it is **not a controlled build-to-build improvement claim**: the log spans startup/menu transitions and a single gameplay capture, and the scene identity is not machine-verifiable. The final gameplay windows vary around the 24–30 FPS range, with occasional long intervals.

### 18.2 Render queue, replay and game-thread waits

Across 84 `mobile-render` windows:

- Queue delay average: **0.050 ms** (maximum window average 0.133 ms).
- Replay elapsed average across windows: **24.64 ms**; median **26.54 ms**, P90 **36.89 ms**.
- Maximum replay-window maximum: **136.01 ms**.
- Game-thread blocking waits: 43 groups; mean of group averages **21.51 ms**, median **20.50 ms**. One 4.11-second maximum is an outlier and should not be treated as normal frame cost.

The queue remains negligible. The work after dequeue and the associated game-thread synchronization remain important. Replay is elapsed wall time and may include driver blocking; it is not pure CPU execution time or GPU time.

### 18.3 Vulkan presentation and draw preparation

Across 84 `bt3-vk-present` samples, `vkQueuePresentKHR` averaged **20.91 ms** (median 24.35 ms; P90 33.03 ms), with a maximum sample of **51.97 ms**. In the later heavy-scene windows, presentation commonly averaged roughly **26–30 ms** per 60-frame sample. Corresponding `bt3-vk` records explicitly state that GPU timestamps are unavailable. The CPU duration of `vkQueuePresentKHR` can include driver/queue pacing or blocking and must not be labelled GPU execution time.

Sampled `draw:` records near the end show draw-list preparation around 9–27 ms, issue-draw time around 8–19 ms, and variable wait-for-previous-present time (including samples above 10 ms). These fields overlap and are not additive. The evidence points to a pipeline where CPU draw preparation and Vulkan presentation/back-pressure both matter; it does not isolate the physical GPU as the sole bottleneck.

### 18.4 Snapshot and texture decode

- Snapshot traversal/copy elapsed average across 84 windows: **1.62 ms**; maximum **2.97 ms**.
- Snapshot capacity reached **8 MiB**; maximum observed payload **7.61 MiB**; no reallocations in the sampled windows.
- Three decode workers were configured during gameplay. Most 60-frame windows had zero decode jobs; the largest shown burst was 10 decode jobs. Caller wait remained small in the sampled windows.

These measurements do not justify changing worker count or removing the ownership-safe frozen-list snapshot.

### 18.5 Process memory and PSS

RSS rose from approximately **653 MiB** at the first 120-frame sample to approximately **1,098 MiB** at frame 4,920 and **1,099 MiB** at frame 5,040. The instrumented game heap remained at **27,890 KiB** and low-arena high-water moved only from **672 to 697 KiB**.

Eight PSS samples rose from **117,534 KiB** at frame 600 to **184,893 KiB** at frame 4,800 (increase **67,359 KiB**, about **65.8 MiB**). Reported private clean+dirty rose from **111,832 to 178,944 KiB**. The `anon`, `file` and `shmem` breakdown fields were all zero in every sample; treat those subfields as unavailable/unreliable on this device/kernel, not proof that the categories are absent.

This is a repeatable-in-session resident/attributed-memory increase, not proof of a leak. The stable custom game heap and low arena do not explain it. Resource residency, allocator retention, mappings and graphics-driver allocations still need attribution. The RSS and PSS figures are different accounting measures and must not be compared as if interchangeable.

### 18.6 Thread naming limitation

The build contains the Android thread-name changes, but this session log does **not** record OS scheduler events or print the names `bt3-render`, `bt3-tex-*`, `bt3-present` or `bt3-lag-wait`. Therefore it cannot provide per-thread CPU running/runnable/blocked time or context-switch attribution. Those names are intended to make the threads identifiable in a Perfetto/System Trace; they are not themselves a replacement for that trace.

### 18.7 Conclusions and next gate

1. Render queue delay remains negligible; render replay and game-thread waits remain substantial.
2. Vulkan present elapsed time is also substantial in heavy-scene windows, but it is CPU-side driver/pacing time, not GPU execution time.
3. Snapshot copying and texture decode workers are not supported as the dominant sustained costs in this capture.
4. RSS/PSS increase merits attribution, but no leak has been established.
5. The 27.86 FPS arithmetic mean is descriptive of this single session, not a controlled comparison against build 1301.
6. Do not change worker count, synchronization, snapshot ownership, resource-pool limits or presentation policy from this log alone.

**Next evidence:** obtain a scheduler trace covering the heavy scene so the named render/present/decode threads can be measured for running, runnable and blocked time, and repeat the memory observation after leaving the scene and returning to it. Until then, retain the current thread and resource policies.
