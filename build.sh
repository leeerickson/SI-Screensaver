#!/bin/sh
# Build SIScreensaver.scr and "SI Screensaver Setup.exe" on Linux.
# Needs: apt-get install gcc-mingw-w64-x86-64   (and osslsigncode to sign)
#
# To code-sign (removes the SmartScreen "unknown publisher" warning once the
# certificate has reputation), set these before running:
#   SIGN_PFX=/path/to/certificate.pfx  SIGN_PASS=password  ./build.sh
set -e
cd "$(dirname "$0")"
CC=x86_64-w64-mingw32-gcc
RC=x86_64-w64-mingw32-windres
FLAGS="-O2 -s -municode -mwindows -static -Wall -Wextra -Wno-missing-field-initializers -Wno-cast-function-type"
TIMESTAMP_URL="${SIGN_TIMESTAMP:-http://timestamp.digicert.com}"

sign() {
  [ -n "$SIGN_PFX" ] || return 0
  osslsigncode sign -pkcs12 "$SIGN_PFX" -pass "$SIGN_PASS" \
    -n "SI Screensaver" -i "https://streamingidiot.com" \
    -h sha256 -t "$TIMESTAMP_URL" -in "$1" -out "$1.signed"
  mv "$1.signed" "$1"
  echo "signed: $1"
}

$RC resource.rc -O coff -o resource.o
$CC $FLAGS screensaver.c resource.o -o SIScreensaver.scr \
  -ladvapi32 -lshell32 -lcomctl32 -lgdi32 -lmsimg32 -lwinmm -lwinhttp -lcomdlg32 -lgdiplus
sign SIScreensaver.scr

# The installer embeds the (signed) .scr built above.
$RC installer.rc -O coff -o installer.o
$CC $FLAGS installer.c installer.o -o "SI Screensaver Setup.exe" \
  -ladvapi32 -lshell32 -lole32 -luuid
sign "SI Screensaver Setup.exe"
rm -f resource.o installer.o
