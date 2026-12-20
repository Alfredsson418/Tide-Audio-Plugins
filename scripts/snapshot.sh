#!/usr/bin/env bash
# Build a plug-in's snapshot tool and render its editor to a PNG (default: build-check/<plugin>.png).
#   scripts/snapshot.sh <plugin> [out.png] [scale] [seconds]   # scale 2 = Retina (default); seconds of UI frames to time
#   JUCE_DIR=/path/to/JUCE scripts/snapshot.sh press
#   TIDE_LITE=ON scripts/snapshot.sh press        # the lite build, in build-check-lite/
set -euo pipefail
source "$(dirname "$0")/lib.sh"

plugin="${1:-}"
require_plugin "$plugin"
BUILD_DIR="${BUILD_DIR:-$(default_build build-check)}"
out="${2:-$BUILD_DIR/$plugin.png}"
mkdir -p "$BUILD_DIR" "$(dirname "$out")"
OUT="$(cd "$(dirname "$out")" && pwd)/$(basename "$out")"
target="$(plugin_target "$plugin")Snapshot"

command -v cmake >/dev/null || { echo "cmake not found (brew install cmake, or pip install cmake)"; exit 1; }
generator=()
command -v ninja >/dev/null && generator=(-G Ninja)
args=(-B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=Release -DTIDE_BUILD_SNAPSHOT=ON "-DTIDE_PLUGINS=$plugin" "$(lite_cmake)")
[[ -n "${JUCE_DIR:-}" ]] && args+=(-DTIDE_JUCE_DIR="$JUCE_DIR")
cmake ${generator[@]+"${generator[@]}"} "${args[@]}" > "$BUILD_DIR/configure.log" || { cat "$BUILD_DIR/configure.log"; exit 1; }
cmake --build "$BUILD_DIR" --target "$target" --parallel

APP="$(find "$BUILD_DIR" -path "*${target}_artefacts*" -type f -perm -u+x -name "$target" | head -1)"
"$APP" "$OUT" "${3:-2}" "${4:-1}"
