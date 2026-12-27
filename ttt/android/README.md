# TTTRecomp Android runtime

This directory builds the ARM64 Android shared runtime `libtttrecomp.so`.
The executable and ISO are supplied by the user and are not bundled.

## Build

Use the Android NDK with `ANDROID_ABI=arm64-v8a` and `ANDROID_PLATFORM=android-29`.
The CMake install step stages the shared runtime, SDL3 archive, public headers, and runtime metadata.

## Native integration contract

`android_runtime.h` exports `ttt_android_run`, `ttt_android_request_stop`,
`ttt_android_is_running`, and `ttt_android_abi_version`.

`game_directory` must contain the user-provided `game.iso`. The EBOOT must be
a compatible ELF32 little-endian MIPS executable. This API does not decrypt
EBOOT files or bypass platform protections.

The Android application must call `ttt_android_run` from its SDL-managed native
entry thread and provide app-private absolute paths. The call is synchronous;
the activity owns its native execution thread and requests cooperative stop
through `ttt_android_request_stop` during shutdown.

CI validates NDK compilation and shared-library linking. Actual game startup,
GLES output, controls, audio, and long-session stability still require testing
on a device with user-provided files.


## Release package

On a successful ARM64 build, CI verifies the ELF machine and exported C entry points, writes the `tttrecomp-android-engine` manifest, and publishes the `tttrecomp-android-arm64.zip` asset to the prerelease named `tttrecomp-android-arm64`. GitHub calculates the release asset digest consumed by the Android installer. The package contains runtime code and metadata only, never the game executable or ISO.
