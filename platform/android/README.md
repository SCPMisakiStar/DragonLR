# Android platform

This is the Android-specific host integration for DragonLR.

- Initial ABI: `arm64-v8a`
- Initial minimum API: 29 (Android 10)
- Graphics: ReXGlue Xenos Vulkan backend
- Window/activity/input/audio: SDL3 Android backend
- Native presentation surface: `ANativeWindow` exposed by SDL3

The ReXGlue v0.10 source is checked out by CI and patched at build time by
`tools/patch_rexglue_android.py`. The SDK itself is not vendored in this
repository.

The Gradle project lives in `android/`. It expects the Android SDK package
to have been installed into `rexglue-android/` and the SDL3 Android Java
sources to be present under the checked-out SDK.

This is an in-progress port. The Android launcher now imports an Xbox 360 ISO
through SAF into SDL3's private preference directory, keeps a backup when an
existing imported image is replaced, and starts the native SDL3 activity with
the private ISO path. The Android platform hook applies that path to
`dbz3_iso_path`; the existing native boot resolver then extracts/caches the
Budokai 3 executable and mounts the ISO.

The native input backend is SDL3. Supported wired USB OTG gamepads and compatible USB wireless receivers use
SDL3's controller mapping. The game activity includes a transparent multi-touch overlay with a virtual SDL3
gamepad (D-pad, A/B/X/Y, shoulders, triggers, Start and Back). The launcher controls section stores overlay
visibility, size and opacity preferences. Button repositioning and per-button remapping are not yet exposed.
A successful SDK build is not proof that the APK, game boot, controller mappings, Android lifecycle, or device
Vulkan capabilities have been validated; those still need a full build and on-device test.

## Building

Branch `android-build` of this public repository:

| Workflow | Builds | Output |
|---|---|---|
| `android-sdk.yml` | ReXGlue SDK only | public artifact (no game code) |
| `android-apk.yml` | SDK and debug APK | release of a private repository |

`android-apk.yml` needs a private repository (`SCPMisakiStar/DragonLR-private`)
holding `dbz3-generated-us.zip` at its root, and the secret `PRIVATE_REPO_TOKEN`
(fine-grained, that repository only, Contents: read and write). Compiler output
is saved to `logs/` in that repository.

The zip comes from running ReXGlue codegen on your own `yae3_xenon.xex`, then
`python3 tools/gen_escenarios_sel.py`. It and the APK contain code derived from
the game: do not commit or publish them here.
