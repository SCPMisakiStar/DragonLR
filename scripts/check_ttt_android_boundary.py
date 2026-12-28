#!/usr/bin/env python3
"""Guard the Java package boundary between BT3 and TTT Android integration."""
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
TTT_DIR = ROOT / "port/engines/ttt/android/java/com/tenkaichiduo/ttt"
BT3_LAUNCHER = ROOT / "port/engines/bt3/android/java/com/dragonlr/bt3/LauncherActivity.java"
MANIFEST = ROOT / "port/android/app/src/main/AndroidManifest.xml"

errors = []
expected = {
    "TttGameActivity.java": "package com.tenkaichiduo.ttt;",
    "TttEngineInstaller.java": "package com.tenkaichiduo.ttt;",
    "TttBootFileStore.java": "package com.tenkaichiduo.ttt;",
    "TttDiagnostics.java": "package com.tenkaichiduo.ttt;",
    "TttSettings.java": "package com.tenkaichiduo.ttt;",
}
for filename, package_line in expected.items():
    path = TTT_DIR / filename
    if not path.is_file():
        errors.append(f"missing TTT-owned Android source: {path.relative_to(ROOT)}")
        continue
    source = path.read_text(encoding="utf-8")
    if package_line not in source:
        errors.append(f"{filename} has an unexpected Java package")
    if "com.dragonlr.bt3." in source:
        errors.append(f"{filename} imports or references BT3 implementation classes")

launcher = BT3_LAUNCHER.read_text(encoding="utf-8")
for name in ("TttGameActivity", "TttEngineInstaller", "TttBootFileStore", "TttDiagnostics"):
    if f"import com.tenkaichiduo.ttt.{name};" not in launcher:
        errors.append(f"LauncherActivity is missing explicit TTT boundary import: {name}")

manifest = MANIFEST.read_text(encoding="utf-8")
if 'android:name="com.tenkaichiduo.ttt.TttGameActivity"' not in manifest:
    errors.append("Android manifest does not register the isolated TTT Activity")

if errors:
    print("\n".join(f"ERROR: {error}" for error in errors), file=sys.stderr)
    sys.exit(1)

print("TTT Android package boundary: OK")
