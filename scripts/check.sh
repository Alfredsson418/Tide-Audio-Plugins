#!/usr/bin/env bash
# Pre-commit check: each plug-in's DSP tests, then a full build of the JUCE layer (AUv2 + Standalone).
# Works with Command Line Tools only (no Xcode needed); AUv3 needs scripts/build.sh.
#   scripts/check.sh                  # every plug-in
#   scripts/check.sh press            # only the ones named
#   JUCE_DIR=/path/to/JUCE scripts/check.sh
#   TIDE_LITE=ON scripts/check.sh     # check the lite build, in build-check-lite/
set -euo pipefail
source "$(dirname "$0")/lib.sh"

BUILD_DIR="${BUILD_DIR:-$(default_build build-check)}"
plugins=("$@")
[[ ${#plugins[@]} -gt 0 ]] || plugins=($(all_plugins))
for plugin in "${plugins[@]}"; do require_plugin "$plugin"; done
mkdir -p "$BUILD_DIR"

cxx=(c++ -std=c++20 -O2 -Wall -Wextra -Wshadow -Wconversion -Wno-sign-conversion -Werror -I shared)

echo "==> DSP tests: shared"
"${cxx[@]}" shared/tide_dsp/tests/DspTests.cpp -o "$BUILD_DIR/shared_dsp_tests"
"$BUILD_DIR/shared_dsp_tests"

for plugin in "${plugins[@]}"; do
    echo "==> DSP tests: $plugin"
    "${cxx[@]}" -I "plugins/$plugin/Source" "plugins/$plugin/tests/DspTests.cpp" -o "$BUILD_DIR/${plugin}_dsp_tests"
    "$BUILD_DIR/${plugin}_dsp_tests"
done

echo "==> JUCE build: ${plugins[*]}"
command -v cmake >/dev/null || { echo "cmake not found (brew install cmake, or pip install cmake)"; exit 1; }
generator=()
command -v ninja >/dev/null && generator=(-G Ninja)
selected="$(IFS=';'; echo "${plugins[*]}")"
args=(-B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=Release -DTIDE_BUILD_TESTS=OFF "-DTIDE_PLUGINS=$selected" "$(lite_cmake)")
[[ -n "${JUCE_DIR:-}" ]] && args+=(-DTIDE_JUCE_DIR="$JUCE_DIR")
cmake ${generator[@]+"${generator[@]}"} "${args[@]}" > "$BUILD_DIR/configure.log" || { cat "$BUILD_DIR/configure.log"; exit 1; }
cmake --build "$BUILD_DIR" --parallel

echo "==> OK"
