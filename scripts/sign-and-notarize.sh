#!/usr/bin/env bash
# Sign, package, notarize and staple a Tide Press release.
#
# Needs (see README, "Code signing and notarization"):
#   DEVELOPER_ID_APP        "Developer ID Application: Your Name (TEAMID)"
#   DEVELOPER_ID_INSTALLER  "Developer ID Installer: Your Name (TEAMID)"
#   NOTARY_PROFILE          keychain profile created with: xcrun notarytool store-credentials
#
# Output: $BUILD_DIR/dist/Tide Press <version>.pkg, signed, notarized and stapled.
set -euo pipefail

: "${DEVELOPER_ID_APP:?set DEVELOPER_ID_APP}"
: "${DEVELOPER_ID_INSTALLER:?set DEVELOPER_ID_INSTALLER}"
: "${NOTARY_PROFILE:?set NOTARY_PROFILE}"

cd "$(dirname "$0")/.."
BUILD_DIR="${BUILD_DIR:-build}"
CONFIG="${CONFIG:-Release}"
ART="$BUILD_DIR/TidePress_artefacts/$CONFIG"
COMPONENT="$ART/AU/Tide Press.component"
APP="$ART/Standalone/Tide Press.app"
APPEX="$APP/Contents/PlugIns/Tide Press.appex"
VERSION="$(sed -nE 's/^project\(TidePress VERSION ([0-9.]+).*/\1/p' CMakeLists.txt)"
BUNDLE_PREFIX="$(sed -nE 's/^set\(TIDE_BUNDLE_ID_PREFIX "([^"]+)".*/\1/p' CMakeLists.txt)"
DIST="$BUILD_DIR/dist"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

for p in "$COMPONENT" "$APP"; do
    [[ -d "$p" ]] || { echo "Not found: $p (run scripts/build.sh first)"; exit 1; }
done

# Re-sign a bundle with the Developer ID, keeping the entitlements the build gave it
# (the AUv3 extension and the app are sandboxed; the AUv2 component has none).
sign() {
    local target="$1" ent="$WORK/entitlements.plist"
    rm -f "$ent"
    codesign -d --entitlements - --xml "$target" > "$ent" 2>/dev/null || true
    local extra=()
    [[ -s "$ent" ]] && extra=(--entitlements "$ent")
    codesign --force --timestamp --options runtime ${extra[@]+"${extra[@]}"} --sign "$DEVELOPER_ID_APP" "$target"
    codesign --verify --strict --verbose=2 "$target"
}

echo "==> Signing"
sign "$COMPONENT"
[[ -d "$APPEX" ]] && sign "$APPEX"   # inside-out: the extension before the app that contains it
sign "$APP"

echo "==> Packaging"
mkdir -p "$DIST" "$WORK/component-root" "$WORK/app-root"
cp -R "$COMPONENT" "$WORK/component-root/"
cp -R "$APP" "$WORK/app-root/"
pkgbuild --root "$WORK/component-root" --install-location "/Library/Audio/Plug-Ins/Components" \
         --identifier "$BUNDLE_PREFIX.press.component" --version "$VERSION" "$WORK/component.pkg"
pkgbuild --root "$WORK/app-root" --install-location "/Applications" \
         --identifier "$BUNDLE_PREFIX.press.app" --version "$VERSION" "$WORK/app.pkg"

PKG="$DIST/Tide Press $VERSION.pkg"
productbuild --package "$WORK/component.pkg" --package "$WORK/app.pkg" \
             --sign "$DEVELOPER_ID_INSTALLER" --timestamp "$PKG"

echo "==> Notarizing (this waits for Apple)"
xcrun notarytool submit "$PKG" --keychain-profile "$NOTARY_PROFILE" --wait
xcrun stapler staple "$PKG"

echo "==> Checking"
spctl --assess --type install --verbose=2 "$PKG"
pkgutil --check-signature "$PKG"
echo "Done: $PKG"
