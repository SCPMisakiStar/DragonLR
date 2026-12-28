#!/usr/bin/env python3
"""Keep the TTTRecomp runtime downloadable and out of the base Android APK."""
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "port/android/build.sh"
GRADLE = ROOT / "port/android/app/build.gradle"
INSTALLER = ROOT / "port/android/app/src/main/java/com/tenkaichiduo/ttt/TttEngineInstaller.java"
ACTIVITY = ROOT / "port/android/app/src/main/java/com/tenkaichiduo/ttt/TttGameActivity.java"

errors = []
build = BUILD.read_text(encoding="utf-8")
gradle = GRADLE.read_text(encoding="utf-8")
installer = INSTALLER.read_text(encoding="utf-8")
activity = ACTIVITY.read_text(encoding="utf-8")

# The base packaging script may include BT3 and shared SDL only. TTT's .so is a Release asset.
if re.search(r"libtttrecomp(?:\.so|[-_])", build, re.IGNORECASE):
    errors.append("port/android/build.sh references the TTT runtime; it must not be packaged in the APK")
if "ttt-engine" in gradle.lower() or "libtttrecomp" in gradle.lower():
    errors.append("Gradle declares the TTT runtime as an APK input/dependency")
if "src/main/jniLibs" not in build or "libbt3.so" not in build:
    errors.append("base APK build no longer declares the expected BT3 native library packaging")
if "getFilesDir()" not in installer or "tttrecomp-android-arm64.zip" not in installer:
    errors.append("TTT installer must download the ARM64 Release package into app-private storage")
if "SHA-256" not in installer or "sha256:" not in installer:
    errors.append("TTT installer must require and verify the Release SHA-256 digest")
if "tttrecomp-engine/current" not in activity or "libtttrecomp.so" not in activity:
    errors.append("TTT Activity must load the separately installed runtime from app-private storage")
if re.search(r"System\.loadLibrary\(\s*[\"']tttrecomp", activity):
    errors.append("TTT Activity must not load a TTT runtime bundled in the APK")

if errors:
    print("\n".join(f"ERROR: {error}" for error in errors), file=sys.stderr)
    sys.exit(1)
print("TTT downloadable-runtime boundary: OK")
