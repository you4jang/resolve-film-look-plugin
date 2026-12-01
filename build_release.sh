#!/bin/bash
# KeeKee Resolver Film Look (based on Speak) — build the macOS release zip.
#
# The project ships WITHOUT Apple code signing or notarization (docs/DESIGN.md
# §2, "macOS 배포"): the universal .ofx bundle is ad-hoc signed only, and the
# user clears the download quarantine with `xattr -dr com.apple.quarantine`
# before installing (README.md). There is no .pkg: an unsigned installer
# package is rejected by Gatekeeper on double-click, so it would only mislead.
#
# Output: release/KeeKeeResolverFilmLook-<version>-macOS-unsigned.zip holding
# one folder with the bundle, the install script, README.md, USAGE.md,
# CHANGELOG.md, LICENSE, NOTICE and licenses/.
#
# Version bump checklist: VERSION below, plugin/Info.plist (both strings),
# plugin/SpeakPlugin.cpp (kSpeakVersionMajor / kSpeakVersionMinor),
# CHANGELOG.md.
set -euo pipefail
cd "$(dirname "$0")"

VERSION="0.2.0"
NAME="KeeKeeResolverFilmLook-$VERSION-macOS-unsigned"

echo "== building plugin =="
make -C plugin clean >/dev/null
make -C plugin

echo "== staging =="
rm -rf release
STAGE="release/stage/$NAME"
mkdir -p "$STAGE"
cp -R plugin/KeeKeeResolverFilmLook.ofx.bundle "$STAGE/"

echo "== ad-hoc signing (no Developer ID, no notarization) =="
codesign --force --deep --sign - "$STAGE/KeeKeeResolverFilmLook.ofx.bundle"
codesign --verify --deep "$STAGE/KeeKeeResolverFilmLook.ofx.bundle"

echo "== sanity: architectures and minimum macOS of the shipped binary =="
BIN="$STAGE/KeeKeeResolverFilmLook.ofx.bundle/Contents/MacOS/KeeKeeResolverFilmLook.ofx"
lipo -archs "$BIN"
otool -arch arm64 -l "$BIN" | grep -m1 minos

echo "== documents and install script =="
cp "installer/Install KeeKee Resolver Film Look (macOS).command" "$STAGE/"
cp README.md CHANGELOG.md LICENSE NOTICE "$STAGE/"
cp docs/USAGE.md "$STAGE/USAGE.md"
cp -R licenses "$STAGE/"

echo "== zip =="
(cd release/stage && zip -qry "../$NAME.zip" "$NAME")
rm -rf release/stage

echo
echo "Release artifact (unsigned; see README.md for the quarantine step):"
ls -la release/*.zip
