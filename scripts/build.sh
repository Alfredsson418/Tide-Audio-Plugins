#!/usr/bin/env bash
# Configure and build Tide Press (AUv2 + AUv3 + Standalone) with Xcode, then run the DSP tests.
#   scripts/build.sh                      # Release
#   CONFIG=Debug scripts/build.sh
#   JUCE_DIR=~/src/JUCE scripts/build.sh  # use a local JUCE checkout instead of downloading
set -euo pipefail

cd "$(dirname "$0")/.."
BUILD_DIR="${BUILD_DIR:-build}"
CONFIG="${CONFIG:-Release}"

args=(-G Xcode -B "$BUILD_DIR")
[[ -n "${JUCE_DIR:-}" ]] && args+=(-DTIDE_JUCE_DIR="$JUCE_DIR")
[[ -n "${DEVELOPMENT_TEAM:-}" ]] && args+=(-DCMAKE_XCODE_ATTRIBUTE_DEVELOPMENT_TEAM="$DEVELOPMENT_TEAM")

cmake "${args[@]}"
cmake --build "$BUILD_DIR" --config "$CONFIG" --parallel
ctest --test-dir "$BUILD_DIR" -C "$CONFIG" --output-on-failure

ART="$BUILD_DIR/TidePress_artefacts/$CONFIG"
echo
echo "Built:"
echo "  AUv2:       $ART/AU/Tide Press.component"
echo "  AUv3 + app: $ART/Standalone/Tide Press.app (extension in Contents/PlugIns)"
