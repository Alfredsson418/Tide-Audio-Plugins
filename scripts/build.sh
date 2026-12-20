#!/usr/bin/env bash
# Configure and build Tide plug-ins (AUv2 + AUv3 + Standalone) with Xcode, then run the DSP tests.
#   scripts/build.sh                      # every plug-in, Release
#   scripts/build.sh shape                # only the ones named
#   CONFIG=Debug scripts/build.sh
#   JUCE_DIR=~/src/JUCE scripts/build.sh  # use a local JUCE checkout instead of downloading
#   TIDE_LITE=ON scripts/build.sh         # the lite build, without the eye candy, in build-lite/
set -euo pipefail
source "$(dirname "$0")/lib.sh"

BUILD_DIR="${BUILD_DIR:-$(default_build build)}"
CONFIG="${CONFIG:-Release}"
plugins=("$@")
[[ ${#plugins[@]} -gt 0 ]] || plugins=($(all_plugins))
for plugin in "${plugins[@]}"; do require_plugin "$plugin"; done

selected="$(IFS=';'; echo "${plugins[*]}")"
args=(-G Xcode -B "$BUILD_DIR" "-DTIDE_PLUGINS=$selected" "$(lite_cmake)")
[[ -n "${JUCE_DIR:-}" ]] && args+=(-DTIDE_JUCE_DIR="$JUCE_DIR")

cmake "${args[@]}"
cmake --build "$BUILD_DIR" --config "$CONFIG" --parallel
ctest --test-dir "$BUILD_DIR" -C "$CONFIG" --output-on-failure

echo
echo "Built:"
for plugin in "${plugins[@]}"; do
    art="$BUILD_DIR/plugins/$plugin/$(plugin_target "$plugin")_artefacts/$CONFIG"
    product="$(plugin_product "$plugin")"
    echo "  AUv2:       $art/AU/$product.component"
    echo "  AUv3 + app: $art/Standalone/$product.app (extension in Contents/PlugIns)"
done
