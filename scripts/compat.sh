#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Compatibility pass over every built AUv2, for the Compatibility workflow: auval, both slices of the
# universal binary present, and the lowest macOS they ask for no newer than the deployment target.
# Only Apple Silicon is supported, so auval runs in this Mac's own architecture; the Intel slice is
# built and checked for its minimum macOS, never run. Prints one Markdown table row; logs go to
# $BUILD_DIR. Exits non-zero if anything failed.
# Like scripts/validate.sh, this installs into ~/Library/Audio/Plug-Ins/Components: meant for CI runners.
#   BUILD_DIR=build-check scripts/compat.sh "<runner label>" [success|failure]   # the build's outcome
set -euo pipefail
source "$(dirname "$0")/lib.sh"

label="${1:?runner label}"
build="${2:-success}"
BUILD_DIR="${BUILD_DIR:-build}"
CONFIG="${CONFIG:-Release}"

macos="$(sw_vers -productVersion)"
xcode="$( (xcodebuild -version 2>/dev/null || true) | awk 'NR == 1 { print $2 }')"
[[ -n "$xcode" ]] || xcode="Command Line Tools"
target="$(sed -n 's/.*CMAKE_OSX_DEPLOYMENT_TARGET "\([^"]*\)".*/\1/p' CMakeLists.txt)"
host="$(uname -m)"

auval="—"
needs="—"
failed=""
fail () { failed="${failed:+$failed, }$1"; }

# a <= b, as versions.
not_newer () { [[ "$(printf '%s\n%s\n' "$1" "$2" | sort -V | tail -n 1)" == "$2" ]]; }

if [[ "$build" != "success" ]]; then
    build="fail"
    fail "the build"
else
    build="pass"
    auval="pass"

    highest=""
    for plugin in $(all_plugins); do
        product="$(plugin_product "$plugin")"
        component="$BUILD_DIR/plugins/$plugin/$(plugin_target "$plugin")_artefacts/$CONFIG/AU/$product.component"
        binary="$component/Contents/MacOS/$product"

        # Installs the component, then validates it.
        log="$BUILD_DIR/auval-$plugin.log"
        if ! BUILD_DIR="$BUILD_DIR" CONFIG="$CONFIG" scripts/validate.sh "$plugin" > "$log" 2>&1 \
            || ! grep -q "AU VALIDATION SUCCEEDED" "$log"; then
            auval="fail"
            fail "$plugin (auval on $host)"
        fi

        for slice in arm64 x86_64; do
            if ! lipo -archs "$binary" 2>/dev/null | tr ' ' '\n' | grep -qx "$slice"; then
                fail "$plugin (no $slice slice)"
                continue
            fi
            minos="$(vtool -arch "$slice" -show-build "$binary" 2>/dev/null | awk '$1 == "minos" { print $2; exit }')"
            [[ -n "$minos" ]] || { fail "$plugin ($slice: no minimum macOS)"; continue; }
            if [[ -z "$highest" ]] || ! not_newer "$minos" "$highest"; then
                highest="$minos"
            fi
        done
    done
    if [[ -n "$highest" ]]; then
        needs="$highest"
        not_newer "$highest" "$target" || fail "needs macOS $highest, newer than $target"
    fi
fi

echo "| $label | $macos | $xcode | $build | $auval | $needs | ${failed:-none} |"
[[ -z "$failed" ]]
