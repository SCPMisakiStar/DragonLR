# DragonLR — Android low-resource engine reconstruction roadmap

> **Branch note (2026-12-23):** the Android-only work is now merged on `integration/android-reconstruction` (the team's shared branch); `Optimization` is paused. References to `Optimization` below are the original target; do not read this document as a description of the current integration HEAD.

**Status:** architectural direction approved for staged investigation; this document does not authorize broad subsystem rewrites.
**Target branch:** `Optimization` only.
**Primary target:** low-resource Android devices, beginning with ARM64 / Android 10+ and the Infinix X692 reference device.
**Long-term scope:** a modular engine that can support future reconstruction targets beyond graphics optimization.

Related documents:
- [Mobile engine architecture](android_mobile_engine_architecture.md) — current proposed runtime/render/resource architecture.
- [Mobile engine audit](android_mobile_engine_audit.md) — current-state findings and constraints.

## 0. Android-only direction (2026-12-17)

The `Optimization` branch targets Android phones only. The desktop engine is being rebuilt as an Android engine, not
kept alongside it. `main` keeps the desktop port. Low-resource phones remain the reference hardware.

Removal order, one verified CI build per step:

1. Desktop installer and release packaging (done: `install.py`, `port/release`, the setup window, `port/run.sh`).
2. Windows, macOS and desktop Linux branches of the build tools (`port/tools`).
3. `_WIN32` and `__APPLE__` branches of the engine sources. `__linux__` branches need review: Android defines it too.
4. Desktop behaviour: settings passed through environment variables, restart by re-running the program,
   keyboard/mouse-first settings window, desktop audio and file assumptions.

Not desktop legacy, and kept: the recompiled game code, its software-float arithmetic and fixed-address memory
window, online determinism, and every mod format.

## 1. Product and architectural direction

DragonLR is to evolve from a PC-oriented engine port with mobile adaptations into an **Android-first, low-resource engine architecture**. This is a staged reconstruction, not a blind rewrite.

The engine must be specialized for constrained devices while remaining modular enough to support future changes to rendering, simulation, audio, input, platform integration, tools, and other engine capabilities.

Two requirements have equal standing:

1. **Low-resource Android specialization:** predictable frame time, bounded memory, low allocation pressure, controlled concurrency, efficient bandwidth use, thermal sustainability, lifecycle resilience, and broad GPU-driver compatibility.
2. **Long-term extensibility:** clear subsystem contracts, replaceable implementations, platform boundaries, testable interfaces, and the ability to rebuild individual engine domains without coupling every change to the renderer.

A future non-Android target must not dictate premature abstraction today. Interfaces should be introduced where they isolate real ownership, platform, or implementation boundaries.

## 2. Non-negotiable engineering principles

- Preserve game behavior, simulation timing, compatibility semantics, and deterministic ordering unless a separately reviewed feature explicitly changes them.
- Treat visual correctness as a release gate. No optimization may silently trade away blend, depth, alpha, texture, geometry, or draw-order behavior.
- Prefer measured, reversible migrations over large unverified rewrites.
- Keep the Android low-resource path as the primary design target; do not merely scale down a desktop-oriented design.
- Bound queues, pools, allocations, worker counts, and per-frame background work.
- Make memory ownership and resource lifetime explicit, including GPU-completion-aware retirement.
- Separate platform APIs from engine policy. Android-specific code belongs behind platform interfaces except where direct integration is essential and documented.
- Keep renderer/backend-specific code out of game simulation and engine-independent subsystems.
- Support capability-driven backend selection; never assume all Android devices expose the same Vulkan features or driver behavior.
- Do not add threads, caches, pools, or quality changes without measuring their total-system cost.
- Every migration needs a baseline, correctness checks, rollback path, and CI/build evidence.
- Keep risky or visually consequential options opt-in until validated.
- Do not modify `main` as part of this work. All implementation work remains on `Optimization` unless the user explicitly changes the branch instruction.

## 3. Target subsystem map

The long-term engine should be organized around explicit domains. This is a logical architecture first; physical source-file moves happen only when a domain is stable and there is a concrete benefit.

| Domain | Responsibility | Android low-resource requirements | Future extension seam |
|---|---|---|---|
| **Core** | Lifecycle, frame coordination, task scheduling, synchronization, diagnostics, configuration | Bounded work, low wakeup overhead, predictable frame budgets | Alternate schedulers, headless/test runtime |
| **Platform** | Android activity/lifecycle, filesystem, clocks, memory pressure, threads, storage, display, device capabilities | Correct pause/resume, trim-memory handling, conservative resource use | Other OS/platform adapters |
| **Memory** | Allocators, arenas, pools, budgets, telemetry, pressure response | Low fragmentation, lazy optional allocations, bounded high-water use | Allocator strategies by platform/workload |
| **Task system** | Worker pools, queues, priorities, dependencies, back-pressure | Small adaptive worker count; avoid oversubscription and priority inversion | Serial, fixed-pool, platform scheduler implementations |
| **Graphics / GS** | GS compatibility, draw preparation, render packets, state resolution | Reduce CPU preparation and memory traffic without changing semantics | Replaceable renderer implementations |
| **GPU backends** | Vulkan initially; capability detection, resource objects, submission, presentation | Mali/Adreno/other-driver correctness, graceful fallback | Additional backends only when justified |
| **Resources / Assets** | Texture/model/buffer loading, decoding, caching, streaming, residency | Async bounded decode, low peak memory, no combat-time allocation spikes | Asset formats, streaming policies, storage providers |
| **Simulation / Compatibility** | Original game logic, PS2 memory and GS/VU contracts, timing | Preserve behavior; isolate compatibility constraints | Future simulation or compatibility implementations |
| **Audio** | Mixer, device output, streaming, lifecycle | Low-latency without excess CPU/battery use | Different audio APIs and mixing strategies |
| **Input** | Touch, controller, keyboard, remapping, event routing | Lifecycle-safe, low-latency, device-independent mapping | New input devices and control schemes |
| **UI / Presentation** | Menus, overlays, display scaling, accessibility | Small memory footprint and correct display integration | Replaceable UI layer |
| **Tools / Diagnostics** | Logging, profiling, trace markers, asset inspection, validation | Low-overhead release-safe instrumentation | Offline tools and development workflows |
| **Extensions** | Optional features and independently replaceable modules | Disabled features consume no unnecessary memory/CPU | Future game modes, systems, integrations |

## 4. Android low-resource design envelope

The initial support envelope must be explicit rather than described as “all Android phones”.

### Initial baseline
- ARM64 Android devices, with Android 10+ as the currently audited floor.
- Vulkan where the driver is usable; a correctness-preserving fallback path where supported.
- Entry-level and older SoCs with limited CPU throughput, memory bandwidth, GPU throughput, and thermal headroom.
- The X692 / Mali-G52 MC2 remains the first reference device, not the only device that can define policy.

### Device tiers
The engine should classify runtime capabilities using observable properties, not hard-coded model names:
- CPU logical/performance capacity and scheduler hints when available.
- Memory class and current memory pressure.
- GPU vendor, renderer, driver, and supported features.
- Display refresh rate and presentation capabilities.
- Thermal status and sustained frame-time behavior.
- Storage and asset-streaming characteristics.

Each tier selects conservative budgets for worker concurrency, transient memory, resource residency, background work, and optional quality features. Tiering must not change simulation behavior.

### Compatibility expansion
Support for 32-bit ARM, Android versions below the current minimum, or devices without usable Vulkan is a separate compatibility project. Do not claim such support or change ABI/API floors without build, dependency, and device validation.

## 5. Reconstruction strategy: incremental vertical slices

The engine is not to be rewritten subsystem-by-subsystem in isolation. Each phase must deliver a working vertical slice and retain a usable build.

### Phase 0 — Baseline and observability
- Record build identity, device/driver, settings, map/scenario, and repeatable performance baseline.
- Name engine-owned threads and associate names with TIDs in diagnostics.
- Measure per-thread CPU runtime, runnable delay, blocked time, queue depth, and synchronization waits where available.
- Keep CPU execution, driver blocking, GPU execution, and present pacing as separate measurements.
- Validate trace import and parser output before using Perfetto-derived conclusions.
- Keep diagnostic overhead out of ordinary FPS comparisons.

**Exit gate:** repeatable baseline and reliable thread-to-code identity; no optimization claim based on ambiguous thread names.

### Phase 1 — Core runtime and platform boundary
- Define lifecycle, clock, thread, synchronization, storage, display, and memory-pressure interfaces.
- Audit Android pause/resume, surface recreation, audio interruption, and low-memory behavior.
- Move Android-specific policy behind the platform boundary without introducing needless indirection in hot paths.
- Add deterministic shutdown and resource teardown rules.

**Exit gate:** lifecycle tests and clean repeated pause/resume/surface recreation without resource leaks or deadlocks.

### Phase 2 — Frame scheduler and task system
- Document all existing game, render, texture, present, audio, and platform threads.
- Establish a bounded task model with explicit ownership, priorities, dependencies, and back-pressure.
- Replace fixed worker assumptions with conservative device-tier policy informed by measurements.
- Keep simulation-critical work non-droppable.
- Avoid CPU affinity pinning unless device tests prove a benefit.

**Exit gate:** lower or equal frame-time variance and no regression in input latency, thermal behavior, or correctness.

### Phase 3 — Memory and resource lifetime
- Make optional large allocations lazy.
- Define per-domain memory budgets and high-water telemetry.
- Formalize frame arenas/rings and resource ownership.
- Preserve GPU-completion-aware retirement.
- Bound texture/target pools by measured demand and current memory pressure.
- Handle Android memory-pressure callbacks safely.

**Exit gate:** lower peak resident memory or allocation spikes without increased stalls, corruption, or resource lifetime errors.

### Phase 4 — Graphics preparation and backend boundary
- Formalize immutable frame-owned render packets and state contracts.
- Reduce repeated GS/VU preparation only where profiling identifies cost.
- Preserve adjacent-only batching constraints and all GS state dependencies.
- Separate backend-independent preparation from Vulkan command encoding.
- Keep Mali-specific submission policy isolated and validate on Adreno before enabling cross-vendor behavior.

**Exit gate:** same-image correctness suite and repeatable improvement in CPU frame preparation or frame pacing.

### Phase 5 — Assets, audio, input, and UI modularization
- Extract stable interfaces for asset loading/decoding, audio, input, and UI.
- Keep resource streaming and decoding bounded.
- Make optional modules genuinely optional at runtime and avoid loading their memory when disabled.
- Add subsystem-level tests and lifecycle contracts.

**Exit gate:** each subsystem can be tested or replaced without destabilizing core runtime or graphics.

### Phase 6 — Extension and alternate-target readiness
- Document stable module contracts and dependency direction.
- Add headless/test configurations where useful.
- Allow alternative renderer, asset, audio, and input implementations behind existing interfaces.
- Evaluate other platforms or use cases only when a concrete target is selected.

**Exit gate:** at least one subsystem implementation can be substituted without rewriting unrelated modules.

## 6. Dependency direction

Preferred dependency direction:

```text
Game / Compatibility
        |
        v
Engine Core <------ Tools / Diagnostics
   |       |
   v       v
Subsystem contracts
   |   |   |   |   |
   v   v   v   v   v
Graphics Assets Audio Input UI
   |       |
   v       v
Backend / Platform services
        |
        v
Android platform implementation
```

Rules:
- Core must not depend on Vulkan, SDL GPU objects, Android Java classes, or Mali-specific details.
- Graphics may depend on Core contracts and Platform-provided capabilities, but game simulation must not depend on a specific graphics backend.
- Assets own CPU-side decoded data and resource metadata; GPU residency belongs to the graphics resource layer.
- Audio and Input must not depend on the renderer.
- Tools observe subsystem interfaces and must not alter release behavior when disabled.
- Extensions depend on published contracts, not private globals from unrelated modules.

## 7. Immediate work queue

The next work should be narrow and evidence-led:

1. **Thread identity:** assign stable names to engine-owned threads and log TIDs at startup; map Perfetto tracks to source creation sites.
2. **Thread topology inventory:** include thread creation, lifetime, wakeups, CPU work, waits, and ownership—not just thread count.
3. **Frame handoff:** quantify frozen DMA-list copy cost, capacity growth, and synchronization before designing a replacement.
4. **Scheduler policy:** measure whether the current render + decoder + present topology oversubscribes the reference device during asset-heavy scenes.
5. **Memory audit** (done in `docs/port/memory_map.md`, 2026-12-19: interpolation storage is already lazy; reservations documented; device measurements pending).
6. **Module boundaries:** identify stable interfaces first; defer physical file moves until ownership and tests are established.

No thread-count change, render-thread removal, decoder rewrite, DMA snapshot removal, backend replacement, or broad source reorganization is authorized by this roadmap alone.

## 8. Validation and release gates

Every architectural change must pass:
- Android build and CI.
- Correct startup, gameplay, map transitions, pause/resume, and shutdown.
- Visual comparison for affected rendering paths.
- No new race, lifetime, deadlock, or memory-pressure failure.
- At least three comparable performance runs for material performance claims.
- Reporting of median and tail frame times, not only mean FPS.
- Memory high-water and resource-retirement checks for memory changes.
- Cross-vendor testing before enabling GPU-driver-specific behavior globally.

A build passing CI proves buildability, not runtime correctness or performance improvement.

## 9. Definition of success

The reconstructed engine is successful when it:
- Sustains the target frame pacing on constrained Android hardware under demanding gameplay.
- Uses bounded memory and concurrency and survives Android lifecycle/memory pressure.
- Preserves original game behavior and visual correctness.
- Adapts policy to device capabilities without relying on fragile model-name checks.
- Has replaceable, documented subsystem boundaries so future work can rebuild graphics, audio, input, assets, platform integration, or other systems independently.
- Can evolve beyond optimization without requiring another monolithic rewrite.
