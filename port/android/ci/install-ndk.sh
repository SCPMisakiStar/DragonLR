#!/usr/bin/env bash
# Install the pinned Android NDK, retrying transient/corrupt SDK archive downloads.
set -Eeuo pipefail

NDK_VERSION="${ANDROID_NDK_VERSION:-27.2.12479018}"
SDKMANAGER="${ANDROID_HOME:?ANDROID_HOME is not set}/cmdline-tools/latest/bin/sdkmanager"
NDK_DIR="$ANDROID_HOME/ndk/$NDK_VERSION"
MAX_ATTEMPTS=4

if [[ ! -x "$SDKMANAGER" ]]; then
  echo "::error::Android sdkmanager not found at $SDKMANAGER"
  exit 1
fi

for attempt in $(seq 1 "$MAX_ATTEMPTS"); do
  echo "Installing Android NDK $NDK_VERSION (attempt $attempt/$MAX_ATTEMPTS)"

  # sdkmanager can leave a truncated archive or partial extraction after a
  # transient mirror/network failure. Remove only this package's staging data.
  rm -rf "$NDK_DIR" "$ANDROID_HOME/.temp" "$ANDROID_HOME/temp"

  if "$SDKMANAGER" --install "ndk;$NDK_VERSION"; then
    if [[ -d "$NDK_DIR" ]]; then
      echo "ANDROID_NDK_HOME=$NDK_DIR" >> "${GITHUB_ENV:?GITHUB_ENV is not set}"
      echo "Android NDK $NDK_VERSION installed successfully."
      exit 0
    fi
    echo "::warning::sdkmanager succeeded but $NDK_DIR was not created."
  else
    echo "::warning::NDK installation attempt $attempt failed; cleaning partial files before retry."
  fi

  if [[ "$attempt" -lt "$MAX_ATTEMPTS" ]]; then
    delay=$((attempt * 20))
    echo "Retrying NDK installation in ${delay}s."
    sleep "$delay"
  fi
done

echo "::error::Could not install Android NDK $NDK_VERSION after $MAX_ATTEMPTS attempts."
exit 1
