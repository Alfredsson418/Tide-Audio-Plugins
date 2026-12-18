#!/usr/bin/env bash
# Install the built AUv2 for the current user and run Apple's validator on it.
# Note: this writes to ~/Library/Audio/Plug-Ins/Components and restarts the AU registrar.
set -euo pipefail

cd "$(dirname "$0")/.."
BUILD_DIR="${BUILD_DIR:-build}"
CONFIG="${CONFIG:-Release}"
COMPONENT="$BUILD_DIR/TideShape_artefacts/$CONFIG/AU/Tide Shape.component"
DEST="$HOME/Library/Audio/Plug-Ins/Components"

[[ -d "$COMPONENT" ]] || { echo "Not found: $COMPONENT (run scripts/build.sh first)"; exit 1; }

mkdir -p "$DEST"
rm -rf "$DEST/Tide Shape.component"
cp -R "$COMPONENT" "$DEST/"

# Make the system rescan components.
killall -9 AudioComponentRegistrar 2>/dev/null || true
sleep 1

# Type / subtype / manufacturer must match AU_MAIN_TYPE, PLUGIN_CODE and PLUGIN_MANUFACTURER_CODE.
auval -strict -v aufx TdSh Tide
