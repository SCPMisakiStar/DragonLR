# DragonLR Mobile Engine — architecture proposal

> **Branch note (2026-12-23):** the Android-only work is now merged on `integration/android-reconstruction` (the team's shared branch); `Optimization` is paused. References to `Optimization` below are the original target; do not read this document as a description of the current integration HEAD.

**Status:** proposal for review; no implementation authorized by this document alone  
**Current-state audit:** [android_mobile_engine_audit.md](android_mobile_engine_audit.md)  
**Target branch:** `Optimization`  
**Primary target:** Android devices with constrained CPU, memory bandwidth and GPU resources  
**Reference device:** Infinix Note 8 / X692, Android 10, Mali-G52 MC2, approximately 5.67 GB RAM  
**Primary performance objective:** stable 30 FPS in demanding 3D combat without changing game behavior or introducing visible rendering regressions

## 1. Executive decision

Build a mobile-specialized execution and rendering architecture incrementally inside the existing port. Do **not** discard the game port, PS2 compatibility layer, GS/VU semantics, or validated optimizations. Do **not** start with a ground-up rewrite.

The highest-value initial scope is the Android runtime, render submission path, resource lifetime/allocation strategy, and CPU scheduling. The original game simulation and its compatibility contracts remain authoritative.

The proposal is deliberately staged: each subsystem must have a measurable baseline, a narrow interface, a reversible migration, and a correctness gate before the next subsystem moves.

## 2. Goals and non-goals

### Goals

1. Improve sustained frame pacing on entry-level Android hardware, not just short peak-FPS bursts.
2. Reduce CPU time and variance in GS/VU preparation, draw recording, resource creation and submission.
3. Bound memory use and avoid expensive allocations/resource creation during combat.
4. Respect mobile GPU behavior, including tile-based rendering and memory bandwidth constraints.
5. Keep the renderer correct across Mali and other supported Android GPU families.
6. Preserve the original game's simulation timing, ordering, blend/depth/texture semantics, and deterministic behavior.
7. Retain the ability to compare the mobile path with the existing renderer during migration.

### Non-goals

- Reimplementing the game logic or rewriting the PS2 decompilation.
- Removing GS/VU compatibility in favor of approximate rendering.
- Assuming that every optimization for Mali is beneficial on Adreno or PowerVR.
- Forcing a single graphics API or device-specific code path before capability testing.
- Promising a particular FPS gain before controlled measurements.
- Increasing texture/target pools or concurrency without measured memory and scheduling budgets.

## 3. Current architecture: observed facts

The current code already contains mobile-aware work. This proposal must build on it rather than duplicate it.

| Area | Current observation | Architectural implication |
|---|---|---|
| GS rendering | `port/src/gs/gs_draw.c` prepares and records draw operations; `gs_gpu.c` consumes them through SDL GPU. | The CPU-side record/submit boundary is a key seam for a mobile renderer. |
| GPU backend | Android initializes SDL GPU with Vulkan and retries device creation with optional features disabled when necessary. | Keep capability-driven Vulkan initialization; do not assume optional features exist. |
| Submission | A Mali-gated presentation thread exists in `gs_gpu.c`. | Scheduling and queue ownership need an explicit model, not another unconditional thread. |
| VU | Recognized VU programs are handled through HLE paths; VU0/VU4 strip batching and VU uniform storage already exist. | Preserve program-specific behavior and use existing fast paths as baselines. |
| Texture resources | Texture caches and a spare texture pool exist, with demand telemetry and bounded refill work. | Improve policy based on observed demand and safe resource retirement. |
| CPU work | Texture decoding can use worker threads; renderer and presentation may also run separately. | Total runnable work and contention matter as much as per-task speed. |
| Diagnostics | Frame pacing, draw/VU/texture/pool diagnostics exist. Actual Vulkan GPU timestamps were unavailable on the reference device in previous logs. | Separate CPU timings, driver wait times and real GPU execution; never infer GPU time from present/submit duration. |

Relevant implementation files:

- `port/src/gs/gs_core.c`
- `port/src/gs/gs_draw.c`
- `port/src/gs/gs_gpu.c`
- `port/src/gs/gs_vu1.c`
- `port/src/plat_mem.c`
- Android build configuration under `port/android/`

These are code-navigation starting points, not a claim that every current behavior has been exhaustively audited.

## 4. Proposed target architecture

The mobile engine is a set of explicit layers. Existing code can initially implement an interface; modules are extracted only when a measured benefit or maintainability need justifies it.

```text
Original game / PS2 compatibility
  - game simulation and fixed-step timing
  - DMA, GS registers, VU program semantics
                 |
                 v
Compatibility boundary
  - validated GS/VU commands and resource references
  - exact ordering and state dependencies
                 |
                 v
Mobile frame scheduler
  - frame budget and work admission
  - bounded worker queues
  - back-pressure and ownership rules
                 |
                 v
Render preparation
  - VU HLE / geometry preparation
  - state and uniform resolution
  - compact draw packets
                 |
                 v
Mobile resource manager
  - texture / buffer / target caches
  - upload staging and residency budgets
  - GPU-completion-aware retirement
                 |
                 v
Graphics backend interface
  - Vulkan implementation (initial target)
  - optional future backend only when justified
                 |
                 v
Android GPU + presentation
```

### 4.1 Compatibility boundary

**Responsibility:** preserve the behavior that the original game and its GS/VU workloads require.

Contracts:

- Keep the original simulation step and frame-dependent game behavior unchanged.
- Preserve draw order unless a formal dependency analysis proves reordering safe.
- Treat blend mode, depth/stencil behavior, texture, sampler, scissor, target, uniforms, alpha/DATE dependencies and layer as part of draw compatibility.
- Do not merge draws across differing matrices/uniforms or hidden state.
- Keep PS2 memory/address assumptions isolated from Android pointer width and allocator details.
- Keep any approximation or visual trade-off opt-in and independently validated.

The compatibility boundary must be testable independently of the selected mobile scheduling policy.

### 4.2 Mobile frame scheduler

**Responsibility:** control when CPU work is produced, consumed and submitted.

Proposed components:

- Frame coordinator with explicit states: begin, simulation-ready, render-prep, record, submit, present, retire.
- Bounded job queues; no unbounded task creation during combat.
- Worker count selected from detected CPU capacity and runtime measurements, not a fixed assumption that more workers are faster.
- Work stealing or queue partitioning only if profiling demonstrates load imbalance.
- Back-pressure when the renderer falls behind; never drop simulation-critical work.
- Optional low-priority background work for pool refill, shader/pipeline preparation and non-urgent uploads.
- Thread affinity or priority changes only after device-specific measurements; avoid pinning all work to big cores.

Initial policy should be conservative: preserve the existing threads and add instrumentation for queue depth, task wait time, task duration and per-thread CPU utilization before changing scheduling.

### 4.3 Render preparation and command packets

**Responsibility:** reduce repeated CPU work between GS/VU interpretation and GPU submission.

Proposed design:

- Convert validated draws into compact, frame-owned packets.
- Resolve frequently reused state once where possible, while preserving exact per-draw values.
- Keep geometry, uniform references and resource handles immutable for the lifetime of a recorded frame.
- Use arena/ring allocation for transient frame data where ownership and reset points are explicit.
- Separate packet generation from backend-specific command encoding.
- Retain specialized VU0/VU4 paths and add per-program profiling before considering changes to VU1 HLE.
- Batch only adjacent compatible draws; do not sort globally if that changes painter's order or GS dependencies.

A packet should carry, directly or through immutable references, every state element needed to prove equivalence: target, pipeline, texture/sampler, blend, depth/stencil, scissor, uniforms, geometry range, layer and relevant auxiliary/DATE state.

### 4.4 Mobile resource manager

**Responsibility:** control resource creation, residency, reuse and retirement.

Subsystems:

1. Texture cache and lookup.
2. Texture upload staging.
3. Geometry and uniform buffer arenas.
4. Render-target/depth/auxiliary target manager.
5. Spare-resource pools with per-size demand estimates.
6. GPU completion tracking and deferred destruction.

Rules:

- Every resource has an explicit owner and lifetime state.
- A resource cannot be returned to a reusable pool until all GPU work referencing it has completed.
- Memory budgets are based on available memory and measured pressure, with conservative headroom for the OS and other app allocations.
- Pool refill is background/low-priority work and must not create long frame stalls.
- Demand estimates should be per resource class and size; cold/rare sizes should not reserve the same quantity as hot sizes.
- Keep texture format, dimensions, mip-level and usage eligibility explicit.
- Record allocation count, bytes resident, high-water mark, evictions, reuse hits/misses, creation duration and deferred-retirement backlog.

The current pool's 96 MB cap and eligibility rules remain unchanged until measurements justify a separately reviewed policy change.

### 4.5 Graphics backend

**Initial backend:** current SDL GPU Vulkan implementation.

The backend interface should own:

- Device and capability discovery.
- Swapchain and present mode selection.
- Pipeline creation/cache.
- Command buffer and render/copy pass recording.
- Buffer/texture allocation and uploads.
- GPU completion/fence/timeline integration where available.
- Device-loss and surface-recreation handling.

Capability discovery must be explicit. Optional features such as depth clamp, indirect first instance, anisotropy, storage buffers and timestamp queries must be checked before use. A fallback path must preserve rendering correctness, not silently assume feature availability.

Do not create a second GLES backend as part of the first milestone. Evaluate GLES only if Vulkan support or driver behavior on a meaningful device segment makes it necessary.

### 4.6 Device adaptation

Use capability and runtime signals, not hard-coded model-name checks wherever possible.

Inputs:

- GPU vendor/renderer and supported Vulkan features.
- CPU core count and available performance hints.
- RAM class and current memory pressure.
- Display refresh rate and selected frame cap.
- Thermal status and sustained performance signals.
- Measured frame-time distribution and queue pressure.

Outputs:

- Worker concurrency limits.
- Resource/pool budgets.
- Background refill/upload budget.
- Optional frame pacing policy.
- Optional quality controls, only where the user has approved the visual trade-off.

Thermal adaptation must prioritize stable sustained behavior. It must not change simulation speed or silently alter game logic.

## 5. Threading and ownership model

The first implementation should document and enforce ownership before introducing more parallelism.

| Work | Preferred owner | Constraints |
|---|---|---|
| Game simulation | Existing game thread | Fixed-step behavior; no dropped simulation work. |
| GS/VU preparation | Render-preparation worker or existing render thread | Ordered inputs; immutable output packets. |
| Texture decode | Bounded worker pool | CPU-only decode output; no unsynchronized GPU calls. |
| GPU resource creation/upload | Backend-owned submission context | Respect SDL GPU threading contract and device ownership. |
| Command recording/submission | Backend submission owner | Explicit command-buffer lifetime and back-pressure. |
| Present | Existing supported presentation path | One clear owner for swapchain/present operations. |
| Pool refill | Low-priority resource worker/coordinator | Never compete with critical frame work; obey memory and GPU lifetime rules. |

Do not move SDL GPU calls to arbitrary workers unless the SDL GPU API explicitly permits that operation. Worker tasks should produce CPU-side data; backend-owned code performs GPU operations.

## 6. Measurement and benchmark contract

### 6.1 Baseline

Before structural changes, capture at least three repeatable runs on the same device:

- Same demanding map and combat scenario.
- Same internal resolution and graphics settings.
- Same frame cap/presentation mode.
- Same diagnostic configuration.
- Device allowed to return to a comparable thermal state.
- Short, repeatable runs; record ambient/device temperature if available.
- One run without intrusive diagnostics for the FPS baseline.

Disable `gpu_time_probe` for ordinary FPS comparisons because diagnostic waits/flushes can contaminate pacing. Enable it only for a dedicated experiment.

### 6.2 Metrics

| Metric | Source/approach | Interpretation |
|---|---|---|
| 3D frame time / FPS | Existing frame-pacing log | Sustained frame pacing; report median, p90/p95 and worst intervals, not only arithmetic mean FPS. |
| CPU thread utilization | Perfetto / Simpleperf | Identify contention, idle gaps and expensive functions. |
| Queue depth and wait | New scheduler counters | Detect producer/consumer imbalance and back-pressure. |
| VU/GS preparation | Existing draw/VU timers | CPU cost by stage/program; account for nested timers. |
| Resource creation | Pool/cache telemetry | Identify spikes and avoid combat-time creation. |
| Memory residency | Explicit resource accounting + Android memory tools | Verify bounded growth and headroom. |
| GPU execution | Vulkan timestamp queries only when supported and validated | Actual GPU time; do not substitute submit/present duration. |
| Thermal state | Android thermal APIs / Perfetto | Distinguish architecture limits from sustained thermal throttling. |

Timer categories may overlap. Never sum nested or overlapping durations as if independent.

### 6.3 Acceptance gates

A phase can advance only if all applicable gates pass:

1. No crash, hang, device-loss loop or unbounded memory growth in the test matrix.
2. No reproducible visual regression in menus, HUD, shadows, transparency, effects, split-screen and demanding combat.
3. No change to game simulation or deterministic behavior.
4. No increase in p95 frame time or worst-frame frequency that outweighs a median improvement.
5. Improvement is repeatable across multiple runs; one favorable run is insufficient.
6. Memory and thermal behavior remain stable over a sustained session.
7. The old path remains available until the new path passes its phase gate.

The primary target is stable 30 FPS where the device can sustain it. If hardware limits prevent that, report the measured ceiling and bottleneck rather than weakening correctness.

## 7. Migration plan

### Phase 0 — Freeze and characterize (no behavior changes)

Deliverables:
- Record current branch/commit and build identity.
- Capture repeatable baseline logs on the reference device.
- Map current threads, queues, resource owners and GPU submission lifecycle.
- Document all frame-time timers and identify overlaps.
- Verify which Vulkan timestamp/capability queries are supported.

Exit gate: reproducible baseline and a resource/thread ownership map.

### Phase 1 — Mobile runtime contracts

Deliverables:
- Define frame lifecycle and thread ownership.
- Add bounded queue-depth, task-duration and wait-time telemetry.
- Define memory/resource budgets and high-water reporting.
- Add runtime capability snapshot to diagnostics.

No renderer behavior changes in this phase.

Exit gate: telemetry has low overhead and identifies scheduling/queue bottlenecks.

### Phase 2 — Render packet boundary

Deliverables:
- Define immutable draw packet and frame-arena contracts.
- Separate GS/VU preparation from backend encoding behind an internal interface.
- Preserve existing draw order and state semantics.
- Add a comparison mode or deterministic packet counters to compare old/new output paths.

Exit gate: packet stream equivalence for covered scenes and no visual regressions.

### Phase 3 — Resource manager

Deliverables:
- Centralize resource ownership and retirement.
- Add GPU-completion-aware deferred destruction/reuse.
- Tune per-size pool reservations from measured demand.
- Move safe preparation/refill work out of critical frame windows.

Exit gate: fewer combat-time resource creations without memory growth or use-after-free/device errors.

### Phase 4 — CPU scheduling

Deliverables:
- Bound worker concurrency and queue capacity.
- Separate critical frame tasks from background tasks.
- Measure and reduce avoidable wakeups, waits and contention.
- Compare one-worker, conservative multi-worker and current policies.

Exit gate: repeatable improvement in CPU frame-time distribution with no regression on other Android CPU classes.

### Phase 5 — Vulkan mobile backend

Deliverables:
- Explicit capability matrix and feature fallbacks.
- Pipeline/resource prewarming where safe.
- Review render-pass load/store and transient attachment usage for tile-based GPUs.
- Validate synchronization and swapchain pacing on Mali and at least one non-Mali Android GPU.

Exit gate: correctness across tested vendors and measured reduction in CPU/driver overhead or memory traffic.

### Phase 6 — Device profiles and sustained tuning

Deliverables:
- Capability-based device tiers.
- Memory and worker budgets by tier.
- Thermal-aware background work and pacing policy.
- Long-session tests and regression suite.

Exit gate: stable sustained behavior, documented limitations and no device-specific correctness regressions.

## 8. Risks and safeguards

| Risk | Safeguard |
|---|---|
| Visual differences from changed ordering/batching | Preserve ordering; only batch adjacent draws with proven identical state and dependencies. |
| GPU resource reused too early | Explicit completion tracking and deferred retirement. |
| More threads make performance worse | Bounded concurrency; compare against single/conservative-worker baselines. |
| Device-specific optimization harms other GPUs | Capability-based paths and multi-vendor validation. |
| Diagnostic instrumentation distorts timings | Sampling, separate diagnostic runs, and a clean FPS run. |
| Thermal throttling misread as code regression | Record thermal context and repeat after cooldown. |
| Rewrite becomes too broad to validate | One subsystem per phase; old path retained until acceptance. |
| Memory savings damage compatibility | No format/precision/quality changes without explicit A/B and visual review. |

## 9. Initial engineering backlog

Ordered by dependency and information value:

1. Add a concise runtime architecture note documenting current thread ownership and GPU call ownership.
2. Add scheduler telemetry: queue depth, enqueue/dequeue wait, task duration, worker busy/idle.
3. Add resource lifetime telemetry: live bytes, pending-retirement bytes, creation/eviction counts.
4. Verify timestamp query support on the reference device and add a clear “unavailable” diagnostic when unsupported.
5. Define draw packet fields from the existing `GsDraw` and backend consumption path.
6. Build a packet-equivalence test/diagnostic before changing batching or ordering.
7. Prototype the new packet boundary behind a compile-time or runtime development switch.
8. Benchmark old and new paths on the same demanding scene before promoting the new path.

No item in this backlog should be implemented by a broad rewrite or by modifying `main`.

## 10. Decision record

- **Chosen direction:** A — mobile-specialized architecture for constrained Android devices.
- **Implementation strategy:** progressive extraction and replacement inside `Optimization`.
- **Preserve:** game simulation, PS2 compatibility, GS/VU semantics, verified optimizations and existing diagnostic history.
- **Initial focus:** execution scheduling, render preparation/command boundary, resource ownership and GPU lifetime.
- **Graphics API:** retain SDL GPU/Vulkan as the initial backend; reconsider only with evidence.
- **Default safety posture:** no visual approximations, no global draw reordering, no unbounded memory pools, no unbounded worker concurrency.
- **Current status:** design only. No code changes, runtime switches or build changes are authorized by this proposal.

## 11. References

Repository implementation:
- `port/src/gs/gs_core.c`
- `port/src/gs/gs_draw.c`
- `port/src/gs/gs_gpu.c`
- `port/src/gs/gs_vu1.c`
- `port/src/plat_mem.c`
- `port/android/`

Platform guidance:
- Android game optimization: https://developer.android.com/games/optimize
- Android Dynamic Performance Framework: https://developer.android.com/games/optimize/adpf
- Android Perfetto: https://developer.android.com/tools/perfetto
- Vulkan tile-based rendering best practices: https://docs.vulkan.org/guide/latest/tile_based_rendering_best_practices.html
- Vulkan synchronization: https://docs.vulkan.org/guide/latest/synchronization.html
