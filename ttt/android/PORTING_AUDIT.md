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

`ttt/android/CMakeLists.txt` currently builds only:
- `runtime/cpu/interp.cpp`
- `runtime/cpu/vfpu.cpp`
- `runtime/core/interp_glue.cpp`

It intentionally emits a static archive. It does not build a shared runtime, JNI entry point, SDL3 backend, audio backend, or Android package.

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
