#!/usr/bin/env python3
"""Keep the Tag Team engine bundled in the APK, built from the source in ttt/ and linked to the APK's own SDL3."""
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[1]
BUILD = (ROOT / "port/android/build.sh").read_text(encoding="utf-8")
ACTIVITY = (ROOT / "port/engines/ttt/android/java/com/tenkaichiduo/ttt/TttGameActivity.java").read_text(encoding="utf-8")
ENGINE = (ROOT / "port/engines/ttt/android/java/com/tenkaichiduo/ttt/TttEngine.java").read_text(encoding="utf-8")
LAUNCHER = (ROOT / "port/engines/bt3/android/java/com/dragonlr/bt3/LauncherActivity.java").read_text(encoding="utf-8")

errors = []
if not (ROOT / "ttt/android/CMakeLists.txt").is_file() or not (ROOT / "ttt/runtime/cpu/interp.cpp").is_file():
    errors.append("the TTT engine source is missing from ttt/")
if "TTT_SRC=$ROOT/ttt" not in BUILD:
    errors.append("port/android/build.sh must build the engine from the in-tree source (ttt/)")
if (ROOT / "scripts/fetch_ttt_engine.sh").exists() or (ROOT / "port/engines/ttt/engine.lock").exists():
    errors.append("the old fetch-and-pin mechanism for the engine is still present")
if "TTT_SDL3_PREFIX" not in BUILD:
    errors.append("port/android/build.sh must build the engine against the APK's own SDL3 (TTT_SDL3_PREFIX)")
if not re.search(r'\$LIBS/libtttrecomp\.so', BUILD):
    errors.append("port/android/build.sh does not put libtttrecomp.so in the APK's jniLibs")
if "assets/ttt" not in BUILD or "psp_nids.json" not in BUILD or "recomp.txt" not in BUILD:
    errors.append("port/android/build.sh does not package the engine tables (recomp.txt, psp_nids.json) as assets")
if "nativeLibraryDir" not in ENGINE or "libtttrecomp.so" not in ENGINE:
    errors.append("TttEngine must load libtttrecomp.so from the app's native library folder")
if "TttEngine.library" not in ACTIVITY:
    errors.append("TttGameActivity must run the bundled engine library")
if "TttEngineInstaller" in ACTIVITY + ENGINE + LAUNCHER or "tttrecomp-engine/current" in ACTIVITY + LAUNCHER:
    errors.append("the old download-and-install path for the engine is still referenced")

if errors:
    print("\n".join(f"ERROR: {error}" for error in errors), file=sys.stderr)
    sys.exit(1)
print("TTT bundled-engine packaging: OK")
