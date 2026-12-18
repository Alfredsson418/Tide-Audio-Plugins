#!/usr/bin/env bash
# Build the snapshot tool and render the editor to a PNG (default: build-check/snapshot.png).
#   scripts/snapshot.sh [out.png] [scale] [seconds]   # scale 2 = Retina (default); seconds of UI frames to time
#   JUCE_DIR=/path/to/JUCE scripts/snapshot.sh
set -euo pipefail

cd "$(dirname "$0")/.."
BUILD_DIR="${BUILD_DIR:-build-check}"
OUT="$(cd "$(dirname "${1:-$BUILD_DIR/snapshot.png}")" 2>/dev/null && pwd || pwd)/$(basename "${1:-$BUILD_DIR/snapshot.png}")"
mkdir -p "$BUILD_DIR"

command -v cmake >/dev/null || { echo "cmake not found (brew install cmake, or pip install cmake)"; exit 1; }
generator=()
command -v ninja >/dev/null && generator=(-G Ninja)
args=(-B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=Release -DTIDE_BUILD_SNAPSHOT=ON)
[[ -n "${JUCE_DIR:-}" ]] && args+=(-DTIDE_JUCE_DIR="$JUCE_DIR")
cmake ${generator[@]+"${generator[@]}"} "${args[@]}" > "$BUILD_DIR/configure.log" || { cat "$BUILD_DIR/configure.log"; exit 1; }
cmake --build "$BUILD_DIR" --target TidePressSnapshot --parallel

APP="$(find "$BUILD_DIR" -path '*TidePressSnapshot_artefacts*' -type f -perm -u+x -name TidePressSnapshot | head -1)"
"$APP" "$OUT" "${2:-2}" "${3:-1}"
