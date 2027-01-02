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

## First implementation target: Mali Vulkan drivers

**Priority decision (2027-01-02): implement and test Mali first**, because the currently available test device uses a Mali GPU. Adreno/Turnip support is postponed until a suitable Adreno test device is available. Do not split effort across both vendors before the Mali path is working.

Do not replace the Android system driver. Load an optional user-selected Vulkan driver only inside the BT3 process, and preserve **Predeterminado del sistema** as the default and recovery path. Never modify Android's vendor libraries, global driver settings, or shared-storage library paths.

The first Mali candidate is [MaliSX2](https://github.com/bmdhacks/malisx2/releases). Its Android package uses the AdrenoTools ZIP metadata/layout, but that is only a packaging convention: **it does not mean MaliSX2 can be loaded with Qualcomm's `libadrenotools`**. MaliSX2 requires a separately verified Android Vulkan loader path compatible with Arm's kbase kernel interface. Before implementation, inspect the exact MaliSX2 Android loader contract and dependencies, then integrate that loader at SDL 3.4.12's Android Vulkan loading boundary. Keep the driver and all dependencies in app-private internal storage. If the custom load fails, continue with the stock system Vulkan loader.

The current downloader's ZIP validation can remain shared where the package format genuinely matches: root-level `meta.json` (schemaVersion 1), declared main library, bounded archive, and ELF64 little-endian AArch64 validation. This proves only that the archive is structurally acceptable; it does not prove that the Mali loader can resolve dependencies or initialize the driver on the device.

After MaliSX2 is integrated and verified on the available Mali device, investigate other Mali options (including PanVK) as separate packages with their own kernel-interface and device compatibility checks. Only after that milestone should Adreno/Turnip and `libadrenotools` become active implementation targets.

The downloader now checks the ZIP structure before accepting it: bounded entry count and uncompressed size, root-only paths, no duplicate/traversal entries, schema and Android minimum API, a declared library present in the archive, and an ELF64 little-endian AArch64 header. This is validation only; it does not extract or activate the driver.

### SDL integration point

SDL 3.4.12's Android Vulkan loader is `src/video/android/SDL_androidvulkan.c`. It currently loads `libvulkan.so`, resolves `vkGetInstanceProcAddr`, and keeps the resulting handle in SDL's Vulkan configuration. The SDL GPU Vulkan backend calls `SDL_Vulkan_LoadLibrary` and `SDL_Vulkan_GetVkGetInstanceProcAddr`.

ARMSX2 provides a verified reference implementation for MaliSX2. Its Android `CustomDriver.kt` lists MaliSX2 as a supported driver source and installs its ZIP as a driver pack; its `pcsx2/GS/Renderers/Vulkan/VKLoader.cpp` opens the pack through `adrenotools_open_libvulkan`. Crucially, that call enables `ADRENOTOOLS_DRIVER_CUSTOM` (and optionally file redirection), but does not enable the KGSL-specific GPU mapping feature. The generic linker-namespace and Vulkan HAL interception path is therefore used to load MaliSX2; the Qualcomm KGSL allocation/import helpers are not requested. The upstream hook also intercepts `android_load_sphal_library`, which is relevant to Android's vendor Vulkan HAL loading path.

DragonLR should follow this proven pattern rather than invent a separate Mali loader: integrate the compatible libadrenotools runtime and its hook libraries, call `adrenotools_open_libvulkan` with only the generic custom-driver feature for MaliSX2, and let the existing SDL Android Vulkan lifecycle own the returned handle and `vkGetInstanceProcAddr`. Keep the driver and redirect/cache directories in `Context.getFilesDir()` (never shared/external storage), and pass `ApplicationInfo.nativeLibraryDir` as the hook directory. If custom loading fails, preserve the existing SDL system-loader fallback and log the exact failure. Do not enable KGSL GPU mapping, KGSL turbo, or other Adreno-only features for Mali.

The BT3 loader already has access to SDL's internal app-storage path and Android activity. The launcher must pass the selected installed pack's private directory and library name into the game process before SDL's first Vulkan load. The JNI/Intent handoff and SDL hook are not implemented in DragonLR yet.

### Driver package handling

- Store extracted packages under the app's private internal files directory, never on shared storage.
- Accept a documented ZIP package format with `meta.json`, a declared main library, and any packaged dependencies/notices.
- Reject path traversal, duplicate/conflicting library names, malformed metadata, unsupported ABI/API levels, and packages whose declared library is missing.
- Verify SHA-256 for catalog downloads before extraction. Keep the system driver selectable even after a failed install or failed custom-driver startup.
- Keep package install, selection, deletion, and activation separate. A selection takes effect only after a full game-process restart.

## Initial compatibility targets

### Arm Mali — MaliSX2 first; PanVK as a later candidate

MaliSX2 is the first implementation and device-test target. Its upstream compatibility notes include Mali G615 and other listed Mali families, but DragonLR must still identify the exact GPU and kernel interface and validate runtime initialization on the actual device. MaliSX2 requires Arm kbase; Panthor/Panfrost are not supported.

PanVK remains a later, independent candidate. Its supported GPU list and kernel interface must be evaluated separately; do not assume that support for a Mali GPU in PanVK implies support in MaliSX2, or vice versa.

References: https://github.com/bmdhacks/malisx2 and https://github.com/JimVulkan/mali-panvk

### Qualcomm Adreno — Mesa Turnip (deferred)

Adreno implementation is deferred until an Adreno test device is available. When resumed, Turnip will be the first candidate; the public package catalogue currently documents Adreno 6xx and 7xx support. Do not advertise compatibility with Mali, PowerVR, or older Adreno generations. Treat vendor/community builds with experimental support for additional GPU generations as separate, explicitly experimental entries.

Reference: https://github.com/TomerGamerTV/adreno-vulkan-drivers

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
