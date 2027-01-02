# Android GPU drivers in DragonLR

## Current baseline

- Development branch: `drivers-gpu-mali-adreno`.
- Stable baseline: `backup/stable-3420-gpu-drivers` at commit `255f96ecda1309a7ac91b13d91cc86b530823d22`.
- The launcher already targets ARM64 and Android API 29+, and Gradle uses `jniLibs.useLegacyPackaging = true`.
- The BT3 renderer uses SDL 3.4.12 with SDL_GPU Vulkan and OpenGL ES enabled.

## First implementation target: per-game Vulkan drivers

Do not replace the Android system driver. Load an optional user-selected Vulkan driver only inside the BT3 process, and preserve the system driver as the default and recovery path.

The most promising loader is [libadrenotools](https://github.com/bylaws/libadrenotools). Its `adrenotools_open_libvulkan` API creates a private Vulkan loader and can load a custom driver from the app's internal files directory. Its hook libraries must be packaged in the APK's native library directory; the API specifically requires legacy JNI library packaging. The driver directory must not be on shared storage.

### SDL integration point

SDL 3.4.12's Android Vulkan loader is `src/video/android/SDL_androidvulkan.c`. It currently calls `SDL_LoadObject` for `libvulkan.so`, resolves `vkGetInstanceProcAddr`, and keeps the resulting handle in SDL's Vulkan configuration. The SDL GPU Vulkan backend calls `SDL_Vulkan_LoadLibrary` and `SDL_Vulkan_GetVkGetInstanceProcAddr`.

A controlled integration can therefore be made at the Android Vulkan loader boundary: try `adrenotools_open_libvulkan` with the selected package, resolve the same Vulkan entry point from that handle, and fall back to the stock `libvulkan.so` if the custom load fails. Do not create a second independent Vulkan loader in the renderer.

The BT3 loader already has access to SDL's internal app-storage path and the Android activity. It can pass the selected package directory, library name, and `ApplicationInfo.nativeLibraryDir` to the SDL loader before the Vulkan backend initializes.

### Driver package handling

- Store extracted packages under the app's private internal files directory, never on shared storage.
- Accept a documented ZIP package format with `meta.json`, a declared main library, and any packaged dependencies/notices.
- Reject path traversal, duplicate/conflicting library names, malformed metadata, unsupported ABI/API levels, and packages whose declared library is missing.
- Verify SHA-256 for catalog downloads before extraction. Keep the system driver selectable even after a failed install or failed custom-driver startup.
- Keep package install, selection, deletion, and activation separate. A selection takes effect only after a full game-process restart.

## Initial compatibility targets

### Qualcomm Adreno — Mesa Turnip

Turnip is the first candidate for Adreno GPUs. The public package catalogue currently documents Adreno 6xx and 7xx support. Do not advertise compatibility with Mali, PowerVR, or older Adreno generations. Treat vendor/community builds with experimental support for additional GPU generations as separate, explicitly experimental entries.

Reference: https://github.com/TomerGamerTV/adreno-vulkan-drivers

### Arm Mali — Mesa PanVK

PanVK is a Vulkan driver for supported Mali GPUs using the device's existing Arm kbase kernel interface (`/dev/mali0`). The upstream-adjacent Android package project publishes ZIPs intended for emulators and launchers that load custom Vulkan drivers.

The release notes list Bifrost GPUs (G31, G51, G52, G71, G72, G76), first-generation Valhall (G57, G68, G77, G78), and selected later command-stream GPUs (G610, G710, G615, G715, G720, Immortalis-G925, G1-Ultra). Some listed devices are explicitly untested; the launcher must show that distinction and must not infer compatibility from the word "Mali" alone.

Reference: https://github.com/JimVulkan/mali-panvk

## OpenGL ES scope

libadrenotools' documented API opens Vulkan; it is not an OpenGL ES driver replacement API. Panfrost and other Mesa OpenGL packages need a separate EGL/GLES loading design and device validation. Do not label Vulkan package selection as an OpenGL driver change.

## Recovery and validation requirements

1. System Vulkan driver remains the default.
2. Validate the exact GPU family, ABI, Android API, and driver package metadata before offering a package.
3. Record the selected driver and its SHA-256 in diagnostics.
4. If loading the custom driver fails, fall back to the system driver before Vulkan initialization continues.
5. Add a startup recovery path for repeated early crashes, so a bad driver can be deselected without reinstalling the APK or deleting game data.
6. Test OpenGL ES and Vulkan independently. Do not change the existing FXAA/FSR/CAS implementation as part of this work.
7. Verify the final APK keeps application ID `com.tenkaichi.duo`, the stable signing key, and a strictly higher `versionCode` before calling it an in-place update.
