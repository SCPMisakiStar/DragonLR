#!/usr/bin/env python3
"""Validate metadata and file layout of a DragonLR character-mod package.

Authoring-time validation only: this does not install a fighter or make one selectable.
"""
import argparse
import json
import os
import re
import sys
from pathlib import Path, PureWindowsPath

MAX_BASE_CHARACTER_ID = 0xA0
FILE_SECTOR_SIZE = 2048
RESOURCE_BUFFER_CAPACITY = {
    "portrait": 0x16800,
    "model": 0xCE000,
    "animation_a": 0x160800,
    "animation_b": 0xCE800,
    "voice": 0x90800,
    "side_data": 0x1000,
}


def _resource_fits(root: Path, value: str, role: str, errors: list[str]) -> None:
    """Match the engine's sector-rounded transfer size to its fixed destination buffer."""
    try:
        resolved_root = root.resolve(strict=True)
        resolved = (root / value).resolve(strict=True)
        if os.path.commonpath((str(resolved_root), str(resolved))) != str(resolved_root):
            errors.append("resources.%s escapes the package: %s" % (role, value))
            return
        size = resolved.stat().st_size
    except (OSError, ValueError) as exc:
        errors.append("cannot check resources.%s size: %s" % (role, exc))
        return
    transfer_size = ((size + FILE_SECTOR_SIZE - 1) // FILE_SECTOR_SIZE) * FILE_SECTOR_SIZE
    capacity = RESOURCE_BUFFER_CAPACITY[role]
    if size <= 0 or transfer_size > capacity:
        errors.append("resources.%s exceeds the engine buffer (%d-byte file, %d-byte sector transfer, %d-byte capacity)" %
                      (role, size, transfer_size, capacity))
MANIFEST_NAME = "character.json"
IDENT_RE = re.compile(r"^[a-z0-9][a-z0-9._-]{1,63}$")


def _safe_asset(root: Path, value: object, errors: list[str]) -> None:
    if not isinstance(value, str) or not value.strip():
        errors.append("each asset path must be a non-empty string")
        return
    rel = Path(value)
    win = PureWindowsPath(value)
    if ("\\" in value or "\x00" in value or rel.is_absolute() or win.is_absolute() or win.drive
            or any(part in ("", ".", "..") for part in rel.parts)
            or any(part in ("", ".", "..") for part in win.parts)):
        errors.append("unsafe asset path (must stay inside the package): %r" % value)
        return
    candidate = root / rel
    try:
        resolved_root = root.resolve(strict=True)
        resolved = candidate.resolve(strict=True)
        if os.path.commonpath((str(resolved_root), str(resolved))) != str(resolved_root):
            errors.append("asset path escapes the package: %s" % value)
        elif not resolved.is_file():
            errors.append("asset is not a regular file: %s" % value)
    except FileNotFoundError:
        errors.append("asset file is missing: %s" % value)
    except (OSError, ValueError) as exc:
        errors.append("cannot validate asset %s: %s" % (value, exc))


def validate(package: Path) -> tuple[list[str], dict]:
    errors: list[str] = []
    try:
        root = package.resolve(strict=True)
        if not root.is_dir():
            return ["package path is not a directory"], {}
        with (root / MANIFEST_NAME).open("r", encoding="utf-8") as stream:
            data = json.load(stream)
    except FileNotFoundError:
        return ["missing %s" % MANIFEST_NAME], {}
    except json.JSONDecodeError as exc:
        return ["invalid JSON at line %d, column %d: %s" %
                (exc.lineno, exc.colno, exc.msg)], {}
    except OSError as exc:
        return ["cannot read package: %s" % exc], {}

    if not isinstance(data, dict):
        return ["manifest root must be a JSON object"], {}

    if isinstance(data.get("schema"), bool) or data.get("schema") != 2:
        errors.append("schema must be 2 for typed fighter resource roles")
    package_id = data.get("id")
    if not isinstance(package_id, str) or not IDENT_RE.fullmatch(package_id):
        errors.append("id must be 2-64 lowercase characters: a-z, 0-9, dot, underscore or hyphen")
    for field in ("name", "version"):
        value = data.get(field)
        if not isinstance(value, str) or not value.strip():
            errors.append("%s must be a non-empty string" % field)

    # Existing roster IDs end at 0xA0. 0xA1..0xA4 are menu markers, not free IDs.
    base_id = data.get("base_character_id")
    if isinstance(base_id, bool) or not isinstance(base_id, int) or not 0 <= base_id <= MAX_BASE_CHARACTER_ID:
        errors.append("base_character_id must reference an existing roster ID (0x00..0xA0); "
                      "it does not allocate a new character ID")

    assets = data.get("assets")
    if not isinstance(assets, list) or not assets:
        errors.append("assets must be a non-empty array of package-relative file paths")
    else:
        seen = set()
        for asset in assets:
            if isinstance(asset, str):
                if asset in seen:
                    errors.append("duplicate asset path: %s" % asset)
                seen.add(asset)
            _safe_asset(root, asset, errors)

    package_type = data.get("package_type", "replacement")
    if package_type not in ("replacement", "fighter"):
        errors.append("package_type must be 'replacement' or 'fighter'")

    if package_type == "fighter":
        required_roles = ("portrait", "model", "animation_a", "animation_b", "voice", "side_data")
        resources = data.get("resources")
        if not isinstance(resources, dict):
            errors.append("fighter packages require a resources object")
        else:
            for role in required_roles:
                value = resources.get(role)
                if not isinstance(value, str) or not value.strip():
                    errors.append("resources.%s must be a package-relative asset path" % role)
                elif not isinstance(assets, list) or value not in assets:
                    errors.append("resources.%s must also be declared in assets" % role)
                else:
                    _resource_fits(root, value, role, errors)

    return errors, data


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", type=Path, help="directory containing character.json and its assets")
    args = parser.parse_args()
    errors, data = validate(args.package)
    if errors:
        print("Character package: INVALID")
        for error in errors:
            print(" - " + error)
        return 1
    print("Character package: VALID (metadata and files only)")
    if data.get("package_type", "replacement") == "fighter":
        print(" Runtime registry: metadata and typed resource roles validated; still not selectable or battle-loadable.")
    print(" Name: %s" % data["name"])
    print(" ID: %s" % data["id"])
    print(" Base roster ID: 0x%02X" % data["base_character_id"])
    print(" Assets: %d" % len(data["assets"]))
    print(" Note: this does not install the package or add a new selectable fighter.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
