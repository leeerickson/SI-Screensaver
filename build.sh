#!/bin/sh
# Build SIScreensaver.scr and "SI Screensaver Setup.exe".
#
#   ./build.sh            build both
#   ./build.sh scr        build only the screensaver
#   ./build.sh installer  build only the installer (embeds SIScreensaver.scr,
#                         so sign the .scr first if you're signing)
#
# Linux:   apt-get install gcc-mingw-w64-x86-64
# Windows: MSYS2 MINGW64 shell with mingw-w64-x86_64-gcc, run as
#          CC=gcc RC=windres ./build.sh
#
# Official signed builds are made by GitHub Actions with Azure Artifact
# Signing (see .github/workflows/build.yml and the README). For local
# testing you can still sign with a .pfx file (needs osslsigncode):
#   SIGN_PFX=/path/to/cert.pfx SIGN_PASS=password ./build.sh
set -e
cd "$(dirname "$0")"
CC="${CC:-x86_64-w64-mingw32-gcc}"
RC="${RC:-x86_64-w64-mingw32-windres}"
FLAGS="-O2 -s -municode -mwindows -static -Wall -Wextra -Wno-missing-field-initializers -Wno-cast-function-type"
TIMESTAMP_URL="${SIGN_TIMESTAMP:-http://timestamp.digicert.com}"
STAGE="${1:-all}"

sign() {
  [ -n "$SIGN_PFX" ] || return 0
  osslsigncode sign -pkcs12 "$SIGN_PFX" -pass "$SIGN_PASS" \
    -n "SI Screensaver" -i "https://streamingidiot.com" \
    -h sha256 -t "$TIMESTAMP_URL" -in "$1" -out "$1.signed"
  mv "$1.signed" "$1"
  echo "signed: $1"
}

if [ "$STAGE" = all ] || [ "$STAGE" = scr ]; then
  $RC resource.rc -O coff -o resource.o
  $CC $FLAGS screensaver.c resource.o -o SIScreensaver.scr \
    -ladvapi32 -lshell32 -lcomctl32 -lgdi32 -lmsimg32 -lwinmm -lwinhttp -lcomdlg32 -lgdiplus
  rm -f resource.o
  sign SIScreensaver.scr
  echo "built: SIScreensaver.scr"
fi

if [ "$STAGE" = all ] || [ "$STAGE" = installer ]; then
  $RC installer.rc -O coff -o installer.o
  $CC $FLAGS installer.c installer.o -o "SI Screensaver Setup.exe" \
    -ladvapi32 -lshell32 -lole32 -luuid
  rm -f installer.o
  sign "SI Screensaver Setup.exe"
  echo "built: SI Screensaver Setup.exe"
fi
