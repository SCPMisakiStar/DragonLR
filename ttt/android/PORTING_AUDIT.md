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

`ttt/android/CMakeLists.txt` currently builds these four sources:
- `runtime/cpu/interp.cpp`
- `runtime/cpu/vfpu.cpp`
- `runtime/core/interp_glue.cpp`
- `ttt/android/gles_presenter.cpp`

It links `GLESv3` and emits a static archive. The presenter uploads an RGBA8 software framebuffer and draws it with a GLES 3.0 fullscreen triangle while preserving the source aspect ratio. It requires the caller to own a current GLES context. It still does not build a shared runtime, JNI entry point, SDL3 backend, audio backend, or Android package.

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
- The Android CMake target is a four-source static archive and links GLESv3 for the standalone framebuffer presenter. It still has no SDL3 package discovery, EGL/context ownership, JNI source, or shared-library target. Its successful build validates compilation/link metadata for the interpreter core and presenter, not the complete runtime.

### Android work completed so far

- ARM64 NDK static interpreter archive builds in CI.
- A GLES 3.0 presenter now compiles into that archive. It uploads an RGBA8 framebuffer, uses an ES 3.0 shader, clears letterbox bars, and preserves the source aspect ratio. The caller must create and own the current EGL/GLES context.
- This presenter is not yet connected to the PSP GPU output or an Android window/event loop.

### Remaining platform implementation

Do not port the optional desktop post-processing stack first. Continue with these complete subsystems:

1. Introduce a platform-neutral window contract header for the existing `psp_window_*` functions, then keep the current Windows implementation unchanged.
2. Add a separate SDL3 Android source implementing lifecycle, event polling, touch/controller input, monotonic timing, and a minimal 480x272 framebuffer presentation path. Connect its surface/context lifecycle to the presenter.
3. Keep software GE rendering as the initial GPU backend. GLES is used only to present the completed PSP framebuffer.
4. Add SDL3 and GLES dependencies only to a new Android shared-runtime target; do not change the desktop executable's dependency graph.

### Integration blockers to resolve before linking

- Inventory every externally visible `psp_window_*` symbol referenced outside `window.cpp`; the SDL backend must implement the required contract or provide an explicit, documented unsupported result.
- Identify all non-window Windows API use in the runtime (filesystem dialogs, file watching, timers, threads, sockets, audio, and process helpers) before attempting a full Android link.
- The boot path currently configures environment variables and desktop-relative paths. Android must provide app-private paths and configuration injection rather than assuming a writable working directory.
- The app's imported EBOOT/ELF selection is storage plumbing only. It is not yet connected to ELF loading, PSP memory initialization, or module startup.

No runtime source is claimed as implemented by this audit. The next code change should be the isolated platform contract and baseline SDL3/GLES presentation slice, followed by an Android shared-library link test.
