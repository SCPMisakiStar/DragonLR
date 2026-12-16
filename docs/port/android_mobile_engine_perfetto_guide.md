# Android runtime characterization — repeat runs and Perfetto

**Target:** DragonLR Android port, reference device Infinix X692 / Android 10 / Mali-G52 MC2  
**Branch:** `Optimization`  
**Purpose:** distinguish render-thread work, scheduler contention, driver waits and process memory growth before structural engine changes.

## 1. Keep the test comparable

For each run:

- Use the exact same APK build, internal resolution, graphics settings and frame cap.
- Use the same demanding map, camera position and combat route as closely as practical.
- Disable `gpu_time_probe` for ordinary performance runs.
- Close DragonLR completely before each run, then relaunch it. Keep device temperature and battery/charging conditions reasonably comparable.
- Capture about 5–6 minutes. Include the same loading/menu transition and a steady combat segment.
- Do not change experimental graphics options between runs.
- Save the normal DragonLR diagnostic log from each run. Keep the build number and log filename together.

Complete three runs in total on the same build. The first run (#1291) is the initial reference capture; two additional clean-process runs are required.

## 2. What the new memory telemetry records

The existing `mobile-memory` line remains a lightweight read from `/proc/self/status`, emitted every 120 GS frames:

- RSS and process high-water RSS.
- Virtual size and data size.
- Game heap usage/capacity.
- Low-arena allocation high-water mark.

A separate `mobile-memory-pss` line is now sampled every 600 GS frames from `/proc/self/smaps_rollup`:

- PSS total and anonymous/file/shared-memory components.
- Private clean + dirty memory.
- Shared clean + dirty memory.
- Swap PSS.
- Availability flag, because some Android kernels restrict or omit `smaps_rollup`.

The `smaps_rollup` read is intentionally less frequent because it walks process mappings and is more expensive than reading `status`. If unavailable, use Android's system memory report as the independent source. Do not interpret RSS as graphics memory, and do not call rising RSS a leak without repeated post-restart measurements.

## 3. Capture a Perfetto / System Trace on Android 10

The built-in Android System Tracing interface is the preferred route because it records scheduler activity on the device.

1. Open **Settings → System → Developer options → System Tracing**. The exact menu location can vary by Android vendor.
2. If Developer options are hidden, open **Settings → About phone** and tap **Build number** repeatedly until Android confirms developer options are enabled.
3. In System Tracing, enable the available categories closest to:
   - CPU scheduling / thread scheduling (`sched`).
   - CPU frequency and CPU idle states (`freq`, `idle`).
   - Graphics / frame activity (`gfx`, `view`).
   - Activity Manager and window management (`am`, `wm`).
   - Memory counters, if offered.
4. Keep the trace buffer at the default or a moderate setting (for example 64 MB). Avoid enabling every category; extra tracing increases overhead.
5. Start recording, launch DragonLR, and reproduce the same demanding combat route.
6. Record approximately 30 seconds at the menu/loading stage, 90 seconds of steady combat, and 15–30 seconds after returning to a menu.
7. Stop the trace and export/share the resulting `.perfetto-trace` or `.ctrace` file.
8. Review the trace before sharing. System traces can contain process names, thread names and other device activity; share only the trace you intend to provide.

If the phone's System Tracing menu is missing or does not expose scheduler categories, use Android Studio's **Profiler → System Trace** with the device connected, or the official Perfetto recording workflow supported by that Android build. Do not substitute a screen recording: it cannot show thread scheduling.

## 4. What to inspect in the trace

Filter to the DragonLR game process (the game may run in a separate process) and identify:

- Game thread: running, runnable, sleeping and blocked intervals.
- GS render thread: replay duration, CPU running time, preemption and blocked waits.
- Mali present thread: submission/present work and time blocked.
- Texture decode workers: actual CPU activity, wakeups and contention.
- Audio callback thread: check for long scheduling delays, without changing its priority.
- CPU frequency/idle tracks: correlate sustained frame-time changes with frequency changes and device activity.
- Frame timeline / graphics tracks, where available.

The key distinction is **wall-clock duration versus on-CPU duration**. A 30 ms render replay that runs on CPU for 8 ms and is blocked/preempted for 22 ms requires a different fix from 30 ms of actual CPU work.

Perfetto scheduler slices are system-level evidence. They complement DragonLR's own elapsed-time counters; neither should be mislabeled as actual Vulkan GPU execution time. The reference Mali device previously reported Vulkan timestamp queries unavailable.

## 5. Memory attribution

For each run, compare:

- `mobile-memory` RSS and HWM trend.
- `mobile-memory-pss` PSS, anonymous PSS, file PSS and private dirty memory.
- Android's process memory report (Settings → Apps → DragonLR → App info, if the vendor exposes memory details; Android Studio Profiler is an alternative).
- Memory at the start, during steady combat, after returning to menu and at process exit/relaunch.

Interpretation guide:

- RSS rises while PSS stays flat: shared mappings or residency changes may explain part of the difference.
- PSS anonymous/private dirty rises continuously: investigate native allocations and caches.
- PSS rises during loading then plateaus: likely a retained working set; still inspect whether it is bounded and expected.
- PSS falls after returning to menu or process restart: this helps distinguish transient use from process-lifetime retention.
- A single monotonic run is not enough to diagnose a leak.

## 6. Required evidence before the first structural refactor

- Three same-build, same-scene DragonLR logs after clean process starts.
- One Perfetto trace covering the same steady combat segment.
- PSS/private/shared memory attribution, including at least one post-menu reading.
- Build number, backend, internal resolution and test conditions for every capture.

Until these are available, keep thread counts, render ownership, pool limits, buffer capacities and draw ordering unchanged. The goal is to identify the first subsystem boundary to modularize, not to optimize by guesswork.
