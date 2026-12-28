#!/usr/bin/env python3
"""Losslessly recompress Android PNG assets without changing a single pixel."""
from pathlib import Path
import sys

try:
    from PIL import Image, ImageChops
except ModuleNotFoundError as error:
    if error.name != "PIL":
        raise
    raise SystemExit("Pillow is required for lossless Android asset optimization")


def optimize_folder(folder: Path) -> tuple[int, int, int]:
    if not folder.is_dir():
        print(f"Asset directory not found; skipping: {folder}")
        return 0, 0, 0

    before_total = after_total = optimized = 0
    for source in sorted(folder.glob("*.png")):
        before = source.stat().st_size
        before_total += before
        temporary = source.with_name(source.name + ".optimized.png")
        try:
            with Image.open(source) as original:
                original.load()
                # Keep the original pixel format, dimensions, alpha and color profile.
                save_options = {"format": "PNG", "optimize": True, "compress_level": 9}
                if original.info.get("icc_profile"):
                    save_options["icc_profile"] = original.info["icc_profile"]
                if "transparency" in original.info:
                    save_options["transparency"] = original.info["transparency"]
                original.save(temporary, **save_options)

            with Image.open(source) as original, Image.open(temporary) as candidate:
                original_rgba = original.convert("RGBA")
                candidate_rgba = candidate.convert("RGBA")
                if original.size != candidate.size or ImageChops.difference(original_rgba, candidate_rgba).getbbox():
                    raise RuntimeError(f"Pixel verification failed for {source}")

            after = temporary.stat().st_size
            if after < before:
                temporary.replace(source)
                after_total += after
                optimized += 1
                print(f"{source.name}: {before:,} -> {after:,} bytes ({100 - after * 100 / before:.1f}% smaller; pixel-identical)")
            else:
                temporary.unlink()
                after_total += before
                print(f"{source.name}: unchanged ({before:,} bytes; no lossless saving)")
        finally:
            if temporary.exists():
                temporary.unlink()

    saved = before_total - after_total
    percent = saved * 100 / before_total if before_total else 0.0
    print(f"{folder}: {before_total:,} -> {after_total:,} bytes; saved {saved:,} bytes ({percent:.1f}%); optimized files: {optimized}")
    return before_total, after_total, optimized


def main() -> int:
    if len(sys.argv) < 2:
        print("Usage: compress_gold_assets.py <asset-directory> [<asset-directory> ...]", file=sys.stderr)
        return 2

    totals = [optimize_folder(Path(argument)) for argument in sys.argv[1:]]
    before = sum(item[0] for item in totals)
    after = sum(item[1] for item in totals)
    saved = before - after
    percent = saved * 100 / before if before else 0.0
    print(f"Android PNG assets: {before:,} -> {after:,} bytes; saved {saved:,} bytes ({percent:.1f}%)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
