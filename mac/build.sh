#!/bin/sh
# Builds the Mac version of SI Screensaver (needs a Mac with the Xcode
# command line tools: xcode-select --install).
#
#   mac/build.sh          -> mac/build/SI Screensaver.app (with the .saver inside),
#                            mac/build/SI Screensaver.saver and
#                            mac/build/SI-Screensaver-<version>-mac.dmg
#
# Universal (Apple silicon + Intel), macOS 11 or later. Signed ad hoc unless
# MAC_SIGN_IDENTITY names a "Developer ID Application" certificate in the
# keychain (GitHub Actions does that and notarizes when Apple secrets are set).
set -e
cd "$(dirname "$0")"
VERSION=$(sed -n 's/^#define SI_VERSION *@"\(.*\)"/\1/p' src/SIConfig.h)
OUT=build
rm -rf "$OUT"
mkdir -p "$OUT"
CFLAGS="-fobjc-arc -fmodules -O2 -Wall -Wextra -Wno-unused-parameter -mmacosx-version-min=11.0 -arch arm64 -arch x86_64"
COMMON="src/SIConfig.m src/SIClockView.m src/SIDisplayView.m src/SISettings.m"
FW="-framework Cocoa -framework WebKit -framework QuartzCore"

# App icon (.icns) from the 1024 px PNG.
SET="$OUT/AppIcon.iconset"
mkdir -p "$SET"
for s in 16 32 128 256 512; do
  sips -z $s $s Resources/AppIcon.png --out "$SET/icon_${s}x${s}.png" >/dev/null
  sips -z $((s * 2)) $((s * 2)) Resources/AppIcon.png --out "$SET/icon_${s}x${s}@2x.png" >/dev/null
done
iconutil -c icns "$SET" -o "$OUT/AppIcon.icns"

# The screensaver bundle.
SAVER="$OUT/SI Screensaver.saver"
mkdir -p "$SAVER/Contents/MacOS" "$SAVER/Contents/Resources"
clang $CFLAGS -bundle $COMMON src/SISaverView.m $FW -framework ScreenSaver \
  -o "$SAVER/Contents/MacOS/SI Screensaver"
sed "s/@VERSION@/$VERSION/g" Saver-Info.plist > "$SAVER/Contents/Info.plist"
cp Resources/logo.png Resources/thumbnail.png Resources/thumbnail@2x.png "$SAVER/Contents/Resources/"
cp "$OUT/AppIcon.icns" "$SAVER/Contents/Resources/"

# The app (settings, full-screen signage, start at login), carrying the saver.
APP="$OUT/SI Screensaver.app"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
clang $CFLAGS $COMMON src/SIApp.m $FW -framework IOKit -o "$APP/Contents/MacOS/SI Screensaver"
sed "s/@VERSION@/$VERSION/g" App-Info.plist > "$APP/Contents/Info.plist"
printf 'APPL????' > "$APP/Contents/PkgInfo"
cp Resources/logo.png "$OUT/AppIcon.icns" "$APP/Contents/Resources/"

# Signing: the saver first, then the app around it.
IDENTITY="${MAC_SIGN_IDENTITY:--}"
sign() {
  if [ "$IDENTITY" = "-" ]; then
    codesign --force --sign - "$1"
  else
    codesign --force --options runtime --timestamp --sign "$IDENTITY" "$1"
  fi
}
sign "$SAVER"
cp -R "$SAVER" "$APP/Contents/Resources/"
sign "$APP"
codesign --verify --deep --strict "$APP"
codesign --verify --strict "$SAVER"
echo "built: $APP"
echo "built: $SAVER"

# Disk image: the app, the screensaver and a short read-me.
STAGE="$OUT/dmg"
mkdir -p "$STAGE"
cp -R "$APP" "$SAVER" "$STAGE/"
ln -s /Applications "$STAGE/Applications"
cp README-mac.txt "$STAGE/Read me.txt"
DMG="$OUT/SI-Screensaver-$VERSION-mac.dmg"
hdiutil create -volname "SI Screensaver $VERSION" -srcfolder "$STAGE" -ov -format UDZO "$DMG" >/dev/null
[ "$IDENTITY" = "-" ] || codesign --force --timestamp --sign "$IDENTITY" "$DMG"
rm -rf "$STAGE" "$SET"
echo "built: $DMG"
