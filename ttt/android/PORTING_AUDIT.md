# Android backend porting audit

Audit base: `tag-team-android` at the revision where the ARM64 interpreter core was verified by CI.

## Findings

### Window and platform layer

- `runtime/ui/window.cpp` places the native window, event/input handling, presentation, and most platform services inside `#ifdef _WIN32`.
- The non-Windows branch is deliberately a headless stub: it reports no open window, no buttons, no local input, and performs no painting or texture presentation. It is not an Android backend.
- The Windows path depends on Win32 types and APIs (HWND/HDC, message handling, performance counters, bitmap presentation, and Windows-specific controller/OSK helpers).
- The Windows presentation path embeds desktop GLSL shaders using `#version 330`. These shaders cannot be assumed to compile unchanged on OpenGL ES 3.x.

### Graphics

- `runtime/gpu/gpu.cpp` contains the PSP GE emulation and software-side rendering/state machinery, but it also has Windows-guarded native/accelerated rendering paths.
- `runtime/gpu/gl.h` and `runtime/gpu/gpu_gl.h` are part of the desktop GL implementation boundary. The current Android core target does not compile or link these files.
- Therefore, getting the interpreter library to compile for ARM64 does not establish that the GPU pipeline can create an ES context, compile shaders, upload textures, or present frames on Android.

### Current Android target

`ttt/android/CMakeLists.txt` currently builds these sources:
- `runtime/cpu/interp.cpp`
- `runtime/cpu/vfpu.cpp`
- `runtime/core/interp_glue.cpp`
- `runtime/core/boot.cpp`
- `runtime/core/threads.cpp`
- `runtime/core/hooks.cpp`
- `runtime/gpu/ge.cpp` (GE command layer; full software rasterizer remains desktop-coupled)
- `runtime/net/online.cpp` and `runtime/net/udp.cpp`
- `runtime/ui/window.cpp` (Android SDL3 branch)
- `ttt/android/gles_presenter.cpp`

It fetches pinned SDL 3.4.12, links SDL3 and `GLESv3`, and emits static runtime archives. The SDL backend owns an ES 3.0 context, maps gamepad and touchscreen input, initializes SDL audio, converts the software canvas to RGBA8, and presents through the GLES presenter. The boot/scheduler, hooks and GE command layer are in the compile target. The full software rasterizer still has desktop GL dependencies and is excluded; there is no shared runtime or playable boot path yet.

## Implementation sequence

1. **SDL3 platform boundary:** add a dedicated Android implementation instead of broadening the current Windows-specific source with scattered platform conditionals. Preserve the existing `psp_window_*` API so the emulator core remains platform-agnostic.
2. **Context ownership:** create and destroy an SDL3 Android window and GLES 3.x context on the Android UI/render thread; handle pause/resume, surface loss, resize, and context recreation.
3. **Presentation first:** implement the minimum stable framebuffer/texture upload and fullscreen draw path in GLES 3.x. Start with nearest/linear filtering; port optional desktop-only shader effects separately after the baseline works.
4. **GPU compatibility:** isolate desktop-only accelerated paths behind platform guards and keep the PSP GE software path available as a correctness fallback. Replace unsupported desktop GL calls and shader syntax only where the Android path needs them.
5. **Input/audio:** map SDL3 touch, keyboard, and game-controller events to PSP controls; connect audio output and lifecycle-safe audio pause/resume.
6. **Runtime entry point:** build a shared `libtttrecomp.so` with JNI-facing create/start/pause/resume/stop functions. Initialize PSP memory and runtime state, validate the user-selected EBOOT input format, then dispatch the module entry point.
7. **App integration:** load the shared library from the isolated TTT Beta mode and pass app-private file descriptors/paths for user-provided game files. Do not bundle game data.
8. **Device validation:** test boot, menus, match start, sustained gameplay, audio, controls, pause/resume, and repeated launches on ARM64 Android 10+ before publishing an installable engine release.

## Acceptance gates

- Android CI builds and links the **shared** runtime, not only the static interpreter archive.
- GLES context and first frame succeed on a physical ARM64 device.
- EBOOT validation errors are surfaced without crashing the launcher.
- A real match can be started and played; a successful native build alone is not a playability claim.
- Release ZIP contains a manifest, ABI-specific shared library, and SHA-256 digest; no EBOOT, ISO, or proprietary game assets.

## Explicitly not claimed

This audit does not claim that the current engine is playable, that the EBOOT loader is complete, or that the Android renderer/audio/input layers exist.

## Source-level compatibility inventory (follow-up review)

The following points were confirmed by reading the current source files, not inferred from the desktop build:

- `runtime/gpu/gl.h` defines the desktop GL types, constants, function-pointer table, and WGL setup only inside `#ifdef _WIN32`. It is not a portable GL header and does not currently expose GLES declarations on Android.
- `runtime/gpu/gpu_gl.h` is also guarded by `_WIN32`. Its accelerated rasterizer is therefore not an Android implementation. The Android port must initially preserve the software GE/raster path and must not compile the desktop GL acceleration by simply removing platform guards.
- `runtime/ui/window.cpp` has a broad Windows implementation, not merely a small window-creation section. It owns Win32 message dispatch, keyboard/controller state, OSK/editor hooks, frame pacing, desktop GL presentation, settings, and platform utility functions. Replacing only `psp_window_init()` would leave many required services unresolved or inert.
- The Android CMake target now fetches SDL3 and compiles the SDL window/input branch alongside the interpreter and GLES presenter. It remains a static archive; no JNI source, shared-library target, complete boot path, or audio backend is present. A successful build validates these platform components, not the complete game runtime.

### Android work completed so far

- ARM64 NDK static interpreter archive builds in CI.
- A GLES 3.0 presenter compiles into the Android archive. It uploads an RGBA8 framebuffer, uses an ES 3.0 shader, clears letterbox bars, and preserves the source aspect ratio.
- `runtime/ui/window.cpp` now has an Android SDL3 backend: SDL window/context creation, event handling, gamepad discovery and input, two-thumb touch mapping, framebuffer conversion and GLES presentation.
- CMake fetches the pinned SDL 3.4.12 release and builds it as a static dependency for the Android core target.
- The backend is connected to the presenter's canvas path, but the current target still compiles only the interpreter core and window layer. The complete PSP boot path, GPU GE execution path, audio and JNI/app lifecycle integration remain unfinished.

### Remaining platform implementation

Do not port the optional desktop post-processing stack first. Continue with these complete subsystems:

1. Add a formal platform-neutral window contract and an explicit shutdown/context-loss lifecycle. The current backend lives behind `__ANDROID__` in `runtime/ui/window.cpp`.
2. Complete SDL lifecycle handling for pause/resume, surface recreation, input focus and app shutdown.
3. Connect the software GE output and full boot/runtime path to this backend; verify pixel channel order against an actual game frame.
4. Add the Android audio backend and JNI/app lifecycle bridge, then build a shared runtime only after all native dependencies are linked.
5. Keep the Windows implementation and desktop dependency graph unchanged.

### Integration blockers to resolve before linking

- Inventory every externally visible `psp_window_*` symbol referenced outside `window.cpp`; the SDL backend must implement the required contract or provide an explicit, documented unsupported result.
- Identify all non-window Windows API use in the runtime (filesystem dialogs, file watching, timers, threads, sockets, audio, and process helpers) before attempting a full Android link.
- The boot path currently configures environment variables and desktop-relative paths. Android must provide app-private paths and configuration injection rather than assuming a writable working directory.
- The app's imported EBOOT/ELF selection is storage plumbing only. It is not yet connected to ELF loading, PSP memory initialization, or module startup.

No runtime source is claimed as implemented by this audit. The next code change should be the isolated platform contract and baseline SDL3/GLES presentation slice, followed by an Android shared-library link test.


### Renderer compile probe (2026-12-27)

A temporary Android build probe added `runtime/gpu/gpu.cpp` to the ARM64 target. CMake configuration and SDL3 setup succeeded, but compilation stopped in the GPU source because desktop-GL vertex acceleration types and controls are unavailable outside the Windows guard. The first reported blockers include `VtxGL`, `GvX`, `GvAg`, `glr_copy_part_v`, `glr_lite_var`, and `atb_var`. This confirms that the file is not yet a drop-in Android software renderer.

The probe was removed from the Android target rather than adding fake types or no-op rendering stubs. The stable target remains buildable and the full renderer remains explicitly incomplete. The next porting task is to separate the platform-neutral GE command/state and software pixel-rasterization code from the desktop GL vertex batching, deferred worker, and post-processing paths, then add tests for the platform-neutral path before linking it into Android.


### Software GE renderer integration probe (2026-12-27)

- Re-enabled `runtime/gpu/gpu.cpp` in the Android core target to compile the existing software GE rasterizer rather than replacing it with a stub renderer.
- Kept the desktop-only GL vertex/deferred pipeline behind `_WIN32`; Android takes the existing software triangle/sprite rasterization path.
- Desktop-only GL toggles are retained as no-op platform hooks on Android, while the actual software rasterizer remains compiled.
- This is a compile/integration probe only. It does not yet prove that GE commands are connected to a live PSP boot or that a rendered game frame is presented on device. CI must validate the compile, followed by framebuffer and on-device tests.
