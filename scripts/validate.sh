#!/usr/bin/env bash
# Install a plug-in's built AUv2 for the current user and run Apple's validator on it.
# Note: this writes to ~/Library/Audio/Plug-Ins/Components and restarts the AU registrar.
#   scripts/validate.sh <plugin>
#   TIDE_LITE=ON scripts/validate.sh <plugin>   # install the lite build instead
set -euo pipefail
source "$(dirname "$0")/lib.sh"

plugin="${1:-}"
require_plugin "$plugin"
BUILD_DIR="${BUILD_DIR:-$(default_build build)}"
CONFIG="${CONFIG:-Release}"
product="$(plugin_product "$plugin")"
COMPONENT="$BUILD_DIR/plugins/$plugin/$(plugin_target "$plugin")_artefacts/$CONFIG/AU/$product.component"
DEST="$HOME/Library/Audio/Plug-Ins/Components"

[[ -d "$COMPONENT" ]] || { echo "Not found: $COMPONENT (run scripts/build.sh $plugin first)"; exit 1; }

mkdir -p "$DEST"
rm -rf "$DEST/$product.component"
cp -R "$COMPONENT" "$DEST/"

# Make the system rescan components.
killall -9 AudioComponentRegistrar 2>/dev/null || true
sleep 1

# Type / subtype / manufacturer must match AU_MAIN_TYPE, PLUGIN_CODE and PLUGIN_MANUFACTURER_CODE.
auval -strict -v "$(plugin_type "$plugin")" "$(plugin_code "$plugin")" Tide
