#!/bin/sh
# Builds "Thermal Viewer.app" with everything it needs inside it, signs it, and makes an installer
# disk image (.dmg) and installer package (.pkg) in dist/.
#
#   sh package.sh                 ad-hoc signature: runs on this Mac; on other Macs, right-click > Open the first time
#
# With an Apple Developer ID (Apple Developer Program), the app opens normally on any Mac:
#   SIGN_ID="Developer ID Application: Your Name (TEAMID)" \
#   INSTALLER_ID="Developer ID Installer: Your Name (TEAMID)" \
#   NOTARY_PROFILE=thermal-notary  sh package.sh
# (create the notary profile once with: xcrun notarytool store-credentials thermal-notary)
set -e
cd "$(dirname "$0")"
VERSION=$(sed -n 's/^project(ThermalViewer VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
APP="build/Thermal Viewer.app"
DIST=dist
SIGN_ID="${SIGN_ID:--}"

echo "== Building $VERSION"
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build build -j8 | grep -E 'error|warning' || true
rm -rf "$APP"   # always start from a freshly linked app (bundling rewrites it)
cmake --build build -j8 >/dev/null

echo "== Copying Qt, OpenCV and libuvc into the app"
python3 -I packaging/bundle.py "$APP"

# Every library must now come from inside the app.
if find "$APP/Contents" -type f -perm -u+x -print0 | xargs -0 otool -L 2>/dev/null \
     | grep -E '^[[:space:]]+(/usr/local|/opt/homebrew|@rpath|@loader_path)' ; then
  echo "error: the app still uses libraries from Homebrew (listed above)"; exit 1
fi

echo "== Signing with: $([ "$SIGN_ID" = "-" ] && echo 'ad-hoc signature' || echo "$SIGN_ID")"
OPTS="--force --timestamp=none"
[ "$SIGN_ID" != "-" ] && OPTS="--force --timestamp --options runtime"
# Inside out: libraries and plug-ins, then frameworks, then the app itself.
find "$APP/Contents" \( -name '*.dylib' -o -name '*.so' \) -type f -print0 | xargs -0 -n 20 codesign $OPTS -s "$SIGN_ID"
find "$APP/Contents/Frameworks" -maxdepth 1 -name '*.framework' -print0 | xargs -0 -n 1 codesign $OPTS -s "$SIGN_ID"
codesign $OPTS -s "$SIGN_ID" "$APP"
codesign --verify --deep --strict "$APP"
echo "signature ok"

rm -rf "$DIST" && mkdir -p "$DIST"
DMG="$DIST/Thermal-Viewer-$VERSION.dmg"
PKG="$DIST/Thermal-Viewer-$VERSION.pkg"

echo "== Disk image"
STAGE=$(mktemp -d)
cp -R "$APP" "$STAGE/"
ln -s /Applications "$STAGE/Applications"
cp packaging/READ-ME-FIRST.txt "$STAGE/Read Me First.txt"
hdiutil create -volname "Thermal Viewer" -srcfolder "$STAGE" -ov -format UDZO "$DMG" >/dev/null
rm -rf "$STAGE"
[ "$SIGN_ID" != "-" ] && codesign --force --timestamp -s "$SIGN_ID" "$DMG"

echo "== Installer package"
ROOT=$(mktemp -d)
mkdir -p "$ROOT/Applications"
cp -R "$APP" "$ROOT/Applications/"
pkgbuild --root "$ROOT" --identifier org.thermalviewer.ThermalViewer --version "$VERSION" \
  --install-location / "$DIST/unsigned.pkg" >/dev/null
rm -rf "$ROOT"
if [ -n "$INSTALLER_ID" ]; then
  productsign --sign "$INSTALLER_ID" "$DIST/unsigned.pkg" "$PKG" >/dev/null && rm "$DIST/unsigned.pkg"
else
  mv "$DIST/unsigned.pkg" "$PKG"
fi

if [ -n "$NOTARY_PROFILE" ] && [ "$SIGN_ID" != "-" ]; then
  echo "== Notarizing (Apple checks the files; takes a few minutes)"
  for f in "$DMG" "$PKG"; do
    xcrun notarytool submit "$f" --keychain-profile "$NOTARY_PROFILE" --wait
    xcrun stapler staple "$f"
  done
fi

ls -lh "$DIST"
