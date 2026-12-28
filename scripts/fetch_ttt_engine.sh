#!/usr/bin/env bash
# Fetches only the TTT engine source needed for Android-side integration.
# Game images, extracted assets, EBOOTs, generated game code and proprietary data are excluded.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ENGINE_ROOT="$ROOT/port/engines/ttt"
LOCK="$ENGINE_ROOT/engine.lock"
DEST="$ENGINE_ROOT/source"
TMP="$(mktemp -d)"
STAGE="$ENGINE_ROOT/.source-stage-$$"
trap 'rm -rf "$TMP" "$STAGE"' EXIT

read_lock() {
    local key="$1"
    sed -n "s/^${key}=//p" "$LOCK" | head -n 1
}
REPO="$(read_lock repository)"
REF="$(read_lock ref)"
COMMIT="$(read_lock commit)"

if [[ -z "$REPO" || -z "$REF" || ! "$COMMIT" =~ ^[0-9a-f]{40}$ ]]; then
    echo "Invalid TTT engine lock file: $LOCK" >&2
    exit 2
fi

echo "Fetching TTT engine $COMMIT ($REF)"
git init -q "$TMP/upstream"
git -C "$TMP/upstream" remote add origin "$REPO"
git -C "$TMP/upstream" fetch --depth 1 --filter=blob:none origin "$COMMIT"
FETCHED="$(git -C "$TMP/upstream" rev-parse FETCH_HEAD)"
if [[ "$FETCHED" != "$COMMIT" ]]; then
    echo "Pinned revision mismatch: expected $COMMIT, got $FETCHED" >&2
    exit 3
fi

git -C "$TMP/upstream" sparse-checkout init --no-cone
git -C "$TMP/upstream" sparse-checkout set --no-cone \
    /ttt/runtime/ \
    /ttt/android/ \
    /ttt/recompiler/ \
    /ttt/patchers/ \
    /ttt/tests/ \
    /ttt/games/ttt/recomp.txt \
    /ttt/LICENSE \
    /ttt/ANDROID.md
git -C "$TMP/upstream" checkout --detach "$COMMIT"

mkdir -p "$STAGE/ttt" "$ENGINE_ROOT"
cp -a "$TMP/upstream/ttt/runtime" "$STAGE/ttt/"
cp -a "$TMP/upstream/ttt/android" "$STAGE/ttt/"
cp -a "$TMP/upstream/ttt/recompiler" "$STAGE/ttt/"
cp -a "$TMP/upstream/ttt/patchers" "$STAGE/ttt/"
cp -a "$TMP/upstream/ttt/tests" "$STAGE/ttt/"
mkdir -p "$STAGE/ttt/games/ttt"
cp "$TMP/upstream/ttt/games/ttt/recomp.txt" "$STAGE/ttt/games/ttt/"
cp "$TMP/upstream/ttt/LICENSE" "$STAGE/ttt/"
cp "$TMP/upstream/ttt/ANDROID.md" "$STAGE/ttt/"
printf 'repository=%s\nref=%s\ncommit=%s\n' "$REPO" "$REF" "$COMMIT" > "$STAGE/REVISION"

test -s "$STAGE/ttt/android/CMakeLists.txt"
test -s "$STAGE/ttt/runtime/cpu/interp.cpp"
test -s "$STAGE/ttt/runtime/core/interp_glue.cpp"
test -s "$STAGE/ttt/recompiler/psp_nids.json"
test -s "$STAGE/ttt/games/ttt/recomp.txt"

rm -rf "$DEST"
mv "$STAGE" "$DEST"
echo "TTT engine source ready at: $DEST"
echo "Pinned revision: $COMMIT"
echo "Game assets and EBOOT files were not downloaded."
