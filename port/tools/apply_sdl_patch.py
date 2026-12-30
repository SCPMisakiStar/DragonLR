#!/usr/bin/env python3
"""Apply a small unified diff by exact context, independent of upstream line offsets."""
from __future__ import annotations

import argparse
from pathlib import Path
import sys


def parse_patch(patch_path: Path):
    sections = []
    current = None
    hunk = None
    for line in patch_path.read_text(encoding="utf-8").splitlines():
        if line.startswith("--- a/"):
            if current is not None:
                sections.append(current)
            current = {"path": line[6:], "hunks": []}
            hunk = None
        elif line.startswith("@@ "):
            if current is None:
                raise ValueError("hunk appeared before a file header")
            hunk = []
            current["hunks"].append(hunk)
        elif hunk is not None and line[:1] in (" ", "+", "-"):
            hunk.append(line)
    if current is not None:
        sections.append(current)
    if not sections:
        raise ValueError(f"{patch_path}: no file sections found")
    return sections


def apply_patch(root: Path, patch_path: Path, write: bool):
    staged = {}
    changed = set()
    hunk_count = 0

    for section in parse_patch(patch_path):
        relative = section["path"]
        if relative not in staged:
            target = root / relative
            if not target.is_file():
                raise FileNotFoundError(f"{patch_path}: missing target {target}")
            staged[relative] = target.read_text(encoding="utf-8").splitlines()

        lines = staged[relative]
        for hunk in section["hunks"]:
            old = [entry[1:] for entry in hunk if entry[0] in (" ", "-")]
            new = [entry[1:] for entry in hunk if entry[0] in (" ", "+")]
            if not old:
                raise ValueError(f"{patch_path}: refusing an insertion without context in {relative}")

            matches = []
            limit = len(lines) - len(old) + 1
            for start in range(max(0, limit)):
                if lines[start:start + len(old)] == old:
                    matches.append(start)

            if len(matches) != 1:
                preview = "\n".join(old[:4])
                candidates = [
                    f"{index + 1}: {line!r}"
                    for index, line in enumerate(lines)
                    if any(token in line for token in ("VulkanCommandBuffer", "RenderPass", "extra symbols go here"))
                ][:8]
                raise ValueError(
                    f"{patch_path}: expected one exact context match in {relative}, "
                    f"found {len(matches)}. Context:\n{preview}\nNearby candidates:\n" + "\n".join(candidates)
                )

            start = matches[0]
            lines[start:start + len(old)] = new
            changed.add(relative)
            hunk_count += 1

    if write:
        for relative in changed:
            target = root / relative
            target.write_text("\n".join(staged[relative]) + "\n", encoding="utf-8")

    mode = "Applied" if write else "Validated"
    print(f"{mode} {hunk_count} hunks across {len(changed)} files from {patch_path.name}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--check", action="store_true", help="validate without writing")
    mode.add_argument("--apply", action="store_true", help="validate and write all changes")
    parser.add_argument("root", type=Path, help="SDL source directory")
    parser.add_argument("patch", type=Path, help="unified diff file")
    args = parser.parse_args()
    apply_patch(args.root.resolve(), args.patch.resolve(), write=args.apply)


if __name__ == "__main__":
    try:
        main()
    except Exception as error:
        print(f"SDL patch error: {error}", file=sys.stderr)
        raise SystemExit(1)
