"""The Android build's tools and folders; shared by undefined.py, link.py, make_dat.py, make_state.py and macwin.py.

Android is the only target of this branch: arm64-v8a, a shared library (libbt3.so) loaded 0x20000000 into the game's
4 GB window by port/engines/bt3/android/native/loader.cpp (the game's pointers are offsets in that window, port_addr.h).
    BT3_TARGET   compiler triple (default aarch64-linux-android29; aarch64-linux-gnu for a compile check without the NDK)
    BT3_SYSROOT  the NDK's sysroot            BT3_LLVM  LLVM >= 20 bin/ folder (clang, opt, llc, llvm-config)
    BT3_SDL3     a folder with SDL3's include/ and, for linking, lib/libSDL3.so
    BT3_LINKER   the compiler that links (link.py)
port/android/build.sh sets these (it also sets BT3_CC=android64, which is the only value this branch understands)."""
import os, pathlib

ROOT = pathlib.Path(__file__).resolve().parents[2]
VARIANT = "android64"
ANDROID = True
LLVM = pathlib.Path(os.environ.get("BT3_LLVM", "/usr/lib/llvm-20/bin"))
ANDROID_TRIPLE = os.environ.get("BT3_TARGET", "aarch64-linux-android29")
ANDROID_TARGET = [f"--target={ANDROID_TRIPLE}"] + ([f"--sysroot={os.environ['BT3_SYSROOT']}"] if os.environ.get("BT3_SYSROOT") else [])
CLANG_TARGET = ANDROID_TARGET

def llvm(tool):
    """An LLVM tool by name, from BT3_LLVM."""
    return str(LLVM / tool)

OBJ = ROOT / "port/build/obj_android64"
DATA = ROOT / "port/build/obj_data_android64"
EXE = ROOT / "port/build/libbt3.so"
