#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BLOOD_VERSION="${BLOOD_VERSION:-0.0.28}"
NDK_TARGET="android-arm64"
TMP="${RUNNER_TEMP:-/tmp}/blood-camera-build"
mkdir -p "$TMP" "$ROOT/android/host" "$ROOT/android/mac" "$ROOT/app/src/main/jniLibs/arm64-v8a"

case "$(uname -s)-$(uname -m)" in
  Linux-x86_64) HOST=linux-x86_64 ;;
  *) echo "Blood bootstrap currently expects a Linux x86_64 build host" >&2; exit 2 ;;
esac

ARCHIVE="blood-${BLOOD_VERSION}-${HOST}.tar.gz"
BASE="https://github.com/anomalyco/blood/releases/download/v${BLOOD_VERSION}"
curl -fsSL "$BASE/$ARCHIVE" -o "$TMP/$ARCHIVE"
curl -fsSL "$BASE/SHA256SUMS.txt" -o "$TMP/SHA256SUMS.txt"
(cd "$TMP" && grep "  ${ARCHIVE}$" SHA256SUMS.txt > archive.sha256 && sha256sum -c archive.sha256)
mkdir -p "$TMP/blood"
tar -xzf "$TMP/$ARCHIVE" -C "$TMP/blood"
export PATH="$TMP/blood:$PATH"
export BLOOD_STD_STORE="$TMP/blood/std-store"

# The official Android host is first-party Blood code. Keep it version-pinned with the compiler.
git clone --depth 1 --branch "v${BLOOD_VERSION}" https://github.com/anomalyco/blood.git "$TMP/blood-src"
cp -R "$TMP/blood-src/pkg/ui/android/host/." "$ROOT/android/host/"
cp "$TMP/blood-src/pkg/ui/android/AndroidApp.h" "$ROOT/android/AndroidApp.h"
for header in ui_host_abi.h ui_host_abi_gen.h ui_clips.h ui_icons.h ui_ime.h; do
  cp "$TMP/blood-src/pkg/ui/$header" "$ROOT/$header"
done
mkdir -p "$ROOT/mac"
cp "$TMP/blood-src/pkg/ui/mac/ui_types.h" "$ROOT/mac/ui_types.h"

# Pass the NativeActivity to the tiny Camera2 NDK adapter for permission and file APIs.
python3 - "$ROOT/android/host/native_activity.c" <<'PY'
from pathlib import Path
import sys
p = Path(sys.argv[1])
s = p.read_text()
include = '#include "../AndroidApp.h"\n'
if '#include "../camera_bridge.h"' not in s:
    if include not in s:
        raise SystemExit('AndroidApp include anchor not found')
    s = s.replace(include, include + '#include "../camera_bridge.h"\n', 1)
anchor = 'BLOOD_ANDROID_EXPORT void ANativeActivity_onCreate(\n    ANativeActivity *activity, void *saved_state, size_t saved_state_size) {'
if anchor not in s:
    raise SystemExit('NativeActivity create anchor not found')
if 'blood_camera_set_activity(activity);' not in s:
    s = s.replace(anchor, anchor + '\n    blood_camera_set_activity(activity);', 1)
p.write_text(s)
PY

blood pkg fetch
blood build camera.main --emit cdylib --target "$NDK_TARGET" -o "$ROOT/app/src/main/jniLibs/arm64-v8a/libapp.so"
