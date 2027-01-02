# Android GPU drivers in DragonLR

## Current baseline

- Development branch: `drivers-gpu-mali-adreno`.
- Stable baseline: `backup/stable-3420-gpu-drivers` at commit `255f96ecda1309a7ac91b13d91cc86b530823d22`.
- The launcher already targets ARM64 and Android API 29+, and Gradle uses `jniLibs.useLegacyPackaging = true`.
- The BT3 renderer uses SDL 3.4.12 with SDL_GPU Vulkan and OpenGL ES enabled.

## In-app download catalogue (implemented)

The launcher now offers direct downloads for three Android ZIP packages:

- **MaliSX2 latest** from `bmdhacks/malisx2` (`releases/latest`, Android ZIP only).
- **Turnip stable** from `TomerGamerTV/adreno-vulkan-drivers` (`releases/latest`, stable Mesa release ZIP).
- **Turnip AIO experimental** from `The412Banner/Banners-Turnip` (`releases/latest`, `-Banners-AIO.zip` only; do not select Linux or Wayland variants).

The downloader resolves the latest GitHub release at runtime, requires the release asset's SHA-256 digest and a GitHub HTTPS download URL, enforces a 64 MiB size cap, downloads to a temporary file in app-private internal storage, verifies exact size and SHA-256, then atomically publishes the ZIP and metadata. The launcher lists and can delete downloaded packages. The persistent driver-selection preference now explicitly defaults to `system`, and the Drivers screen exposes **Predeterminado del sistema** as the safe selectable profile. Selecting it records `system` in app-private preferences; it does not copy, replace, or override Android libraries. External ZIPs are still not extracted or activated. A failed download or checksum mismatch leaves no accepted package.

MaliSX2 0.8.1 is the current release checked during this implementation. Its upstream notes say it supports the listed Mali G31/G51/G52/G76, G57/G68/G77/G78, G310/G510/G610/G710, G615/G715, G720, G725/G925 and selected G620/G625 variants. It requires Arm's kbase kernel driver; Panthor/Panfrost are not supported. See https://github.com/bmdhacks/malisx2/releases.

The stable Turnip source currently publishes Mesa release packages for Adreno 6xx/7xx. The AIO source is an experimental, automatically built package that claims broader Adreno coverage; each release must be treated as untested until DragonLR's own devices validate it. See https://github.com/TomerGamerTV/adreno-vulkan-drivers and https://github.com/The412Banner/Banners-Turnip/releases.

## First implementation target: per-game Vulkan drivers

Do not replace the Android system driver. Load an optional user-selected Vulkan driver only inside the BT3 process, and preserve the system driver as the default and recovery path.

The Adreno loader candidate is [libadrenotools](https://github.com/bylaws/libadrenotools), whose `adrenotools_open_libvulkan` API loads a custom Vulkan driver from an app-private directory. Its source is explicitly Qualcomm/Adreno-oriented: it creates a linker namespace and uses KGSL (`/dev/kgsl-3d0`) hooks. Its documented target is Android 9+ ARM64, and its hook libraries must be packaged in the APK's native library directory; its API specifically requires legacy JNI library packaging. **Do not route MaliSX2 through this loader or claim it works on Mali.** MaliSX2 requires a separately verified loader path compatible with Arm's kbase interface. The driver directory must never be on shared storage.

Both current sources publish the AdrenoTools driver-pack layout: a root-level `meta.json` (schemaVersion 1), a root-level main Vulkan shared library named by `libraryName`, and optional license/dependency files. The Turnip source explicitly documents this layout; MaliSX2's Android README explicitly says its Android HAL is distributed as a library plus `meta.json` in an AdrenoTools ZIP and loaded by ARMSX2 as such. This establishes package-format compatibility, not proof that DragonLR's native loader works on every Mali device. The actual Mali kbase compatibility and runtime initialization still require device tests.

The shared AdrenoTools ZIP metadata format does not imply a shared loader implementation. Turnip can be investigated through libadrenotools on supported Adreno devices. MaliSX2's ZIP may pass the same structural validation, but its activation path must be researched and implemented independently; until then it remains download-only. Never use a successful ZIP validation or a successful Adreno load as evidence of Mali compatibility.

The downloader now checks the ZIP structure before accepting it: bounded entry count and uncompressed size, root-only paths, no duplicate/traversal entries, schema and Android minimum API, a declared library present in the archive, and an ELF64 little-endian AArch64 header. This is validation only; it does not extract or activate the driver.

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
