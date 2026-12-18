#!/usr/bin/env bash
# Pre-commit check: DSP tests, then a full build of the JUCE layer (AUv2 + Standalone).
# Works with Command Line Tools only (no Xcode needed); AUv3 needs scripts/build.sh.
#   scripts/check.sh
#   JUCE_DIR=/path/to/JUCE scripts/check.sh
set -euo pipefail

cd "$(dirname "$0")/.."
BUILD_DIR="${BUILD_DIR:-build-check}"

echo "==> DSP tests"
mkdir -p "$BUILD_DIR"
c++ -std=c++20 -O2 -Wall -Wextra -Wshadow -Wconversion -Wno-sign-conversion -Werror \
    -I Source tests/DspTests.cpp -o "$BUILD_DIR/dsp_tests"
"$BUILD_DIR/dsp_tests"

echo "==> JUCE build"
command -v cmake >/dev/null || { echo "cmake not found (brew install cmake, or pip install cmake)"; exit 1; }
generator=()
command -v ninja >/dev/null && generator=(-G Ninja)
args=(-B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=Release -DTIDE_BUILD_TESTS=OFF)
[[ -n "${JUCE_DIR:-}" ]] && args+=(-DTIDE_JUCE_DIR="$JUCE_DIR")
cmake ${generator[@]+"${generator[@]}"} "${args[@]}" > "$BUILD_DIR/configure.log" || { cat "$BUILD_DIR/configure.log"; exit 1; }
cmake --build "$BUILD_DIR" --parallel

echo "==> OK"
