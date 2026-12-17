#!/usr/bin/env python3
"""Compress Gold Shock HUD PNGs to high-quality WebP in the generated APK assets copy."""
from pathlib import Path
import sys

try:
    from PIL import Image
except ModuleNotFoundError as error:
    if error.name != "PIL":
        raise
    Image = None


def main() -> int:
    folder = Path(sys.argv[1])
    if not folder.is_dir():
        print(f"Gold Shock assets directory not found; skipping: {folder}")
        return 0

    if Image is None:
        print("Pillow is unavailable; keeping the original PNG assets without compression.")
        return 0

    total_before = 0
    total_after = 0
    converted = 0
    for source in sorted(folder.glob("*.png")):
        target = source.with_suffix(".webp")
        before = source.stat().st_size
        total_before += before

        # Never replace or delete an independently supplied WebP asset.
        if target.exists():
            total_after += before
            print(f"{source.name}: kept PNG (matching WebP asset already exists)")
            continue

        with Image.open(source) as image:
            image.save(
                target,
                format="WEBP",
                quality=95,
                method=6,
                alpha_quality=100,
                exact=True,
            )

        after = target.stat().st_size
        if after < before:
            source.unlink()
            total_after += after
            converted += 1
            print(f"{source.name}: {before:,} -> {after:,} bytes ({100 - after * 100 / before:.1f}% smaller)")
        else:
            target.unlink()
            total_after += before
            print(f"{source.name}: kept PNG ({before:,} bytes; WebP was {after:,} bytes)")

    saved = total_before - total_after
    percent = (saved * 100 / total_before) if total_before else 0.0
    print(
        f"Gold Shock assets: {total_before:,} -> {total_after:,} bytes; "
        f"saved {saved:,} bytes ({percent:.1f}%); WebP files used: {converted}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
