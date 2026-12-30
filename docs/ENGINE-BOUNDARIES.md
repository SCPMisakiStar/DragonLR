# Engine boundaries: BT3 and TTTRecomp

## Goal

Keep one Android application and one APK, with two independently maintained game engines. The launcher is the host and selects which engine to start. A change to one engine must not silently change the other.

## Current layout on this branch

- `port/` is the established BT3 implementation and Android host. It still contains BT3 native build logic, assets, launcher UI, and Android packaging.
- `port/android/app/src/main/java/com/dragonlr/ttt/` now owns the TTT-specific Android integration: game Activity, runtime installer, boot/ISO file store, and diagnostics.
- `port/android/app/src/main/java/com/dragonlr/bt3/` retains BT3's launcher and game-side Android code. The launcher currently calls the TTT integration through an explicit package boundary.
- `ttt/` holds the TTT native engine source (runtime, Android glue, tables, tests; no game data), independent of BT3. `port/android/build.sh` builds it into `libtttrecomp.so` against the APK's own SDL3 and bundles it with its tables; the Java side is `port/engines/ttt/android/java`. Engine work is done in this repository.
- The manifest registers the TTT Activity by its fully qualified class name. It runs in a separate Android process from BT3.
- `scripts/check_ttt_runtime_packaging.py` guards the downloadable-runtime invariant: the base build may package BT3 and shared SDL, but must not package `libtttrecomp.so`; the TTT installer must fetch the ARM64 Release asset, verify its published SHA-256, and install it under `getFilesDir()`.

## Non-negotiable invariants

1. Keep the existing application ID `com.tenkaichi.duo`; changing it would break update compatibility.
2. Keep one Android application and one launcher entry point.
3. Keep BT3's current native build and assets working while TTT is reorganized.
4. TTT-specific Java, native runtime, configuration, storage, and tests must not depend on BT3 implementation classes.
5. Shared code is allowed only after its ownership and compatibility are demonstrated. Do not move BT3 controls, renderer, audio, or runtime into TTT by assumption.
6. User-provided game files remain separate from the APK and from engine source packages.

## Migration sequence

1. **Android integration boundary (started):** move TTT Android classes into their own Java package and keep the BT3 launcher as the host entry point.
2. **Downloadable runtime boundary (guard added):** enforce that the TTT native library stays out of the base APK and is installed only from the Android ARM64 Release package.
3. **Launcher extraction (pending):** move TTT menu, readiness, download, import, and log UI out of the large BT3 `LauncherActivity` into a TTT-facing controller/module. Keep only navigation wiring in the host.
4. **Native target isolation:** make BT3 and TTT build targets explicit and independent. Preserve the existing BT3 build script until an equivalent target is validated.
5. **Repository layout:** introduce top-level engine ownership directories only after include paths, generated files, asset paths, and CI dependencies have been inventoried. Avoid a blind move of `port/`.
6. **CI isolation:** add separate build/test jobs and prove that a TTT-only change does not require BT3 compilation, and vice versa.
7. **Integration validation:** build the single APK, verify both Activities are packaged, and test BT3 and TTT independently on a physical Android device.

## Validation status

This branch has performed the first source-level package extraction. It has **not yet** established a successful Android build or physical-device launch. Do not treat package separation as proof that TTT is playable.
