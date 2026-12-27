#!/usr/bin/env python3
"""Encode the four small multiplayer button icons as lossless WebP for the Android APK."""
from pathlib import Path
from PIL import Image

root = Path(__file__).resolve().parents[2]
source = root / "port" / "tbo" / "ui"
output = root / "port" / "build" / "android" / "tbo_webp"
output.mkdir(parents=True, exist_ok=True)

names = ("btn_triangle", "btn_square", "btn_circle", "btn_cross")
for name in names:
    src = source / f"{name}.png"
    dst = output / f"{name}.webp"
    with Image.open(src) as image:
        image.convert("RGBA").save(dst, "WEBP", lossless=True, quality=100, method=6)
    size = dst.stat().st_size
    print(f"{dst.name}: {size} bytes")
