#!/usr/bin/env bash
# GTAVSWITCH360 (2026-12-16): builds "GTAVSWITCH360 Converter.app" from ConverterApp.swift with the Xcode command line
# tools' swiftc (no Xcode project).
#
#   tools/converter/app/build_launcher.sh            development build: runs this checkout's convert.sh; installed to
#                                                    ~/Applications
#   tools/converter/app/build_launcher.sh --release  release build: carries no source; on its first run it downloads
#                                                    the source from GitHub (bootstrap.sh). Zipped into out/release/
#                                                    for a GitHub release.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
RELEASE=0
[ "${1:-}" = "--release" ] && RELEASE=1
NAME="GTAVSWITCH360 Converter"
VERSION="${VERSION:-1.0.0}"
DIR="$ROOT/out/$([ $RELEASE = 1 ] && echo release || echo dev)"
APP="$DIR/$NAME.app"
rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
swiftc -O -parse-as-library -target arm64-apple-macos14.0 \
  "$ROOT/tools/converter/app/ConverterApp.swift" -o "$APP/Contents/MacOS/Converter"
cp "$ROOT/tools/converter/app/bootstrap.sh" "$APP/Contents/Resources/bootstrap.sh"
[ $RELEASE = 1 ] || printf '%s\n' "$ROOT" > "$APP/Contents/Resources/repo_path.txt"
# The app icon: drawn by tools/converter/app/make_app_icon.py (original artwork, no game art).
ICONSET="$DIR/AppIcon.iconset"
rm -rf "$ICONSET"
mkdir -p "$ICONSET"
PY="$ROOT/out/venv/bin/python"; [ -x "$PY" ] || PY=python3
if "$PY" -I "$ROOT/tools/converter/app/make_app_icon.py" "$ICONSET" > /dev/null 2>&1 &&
   iconutil -c icns "$ICONSET" -o "$APP/Contents/Resources/AppIcon.icns"; then
  :
else
  echo "(no app icon: Pillow missing)"
fi
rm -rf "$ICONSET"
cat > "$APP/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>CFBundleName</key><string>$NAME</string>
  <key>CFBundleDisplayName</key><string>$NAME</string>
  <key>CFBundleIdentifier</key><string>io.github.gtavswitch360.converter</string>
  <key>CFBundleExecutable</key><string>Converter</string>
  <key>CFBundleIconFile</key><string>AppIcon</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>$VERSION</string>
  <key>CFBundleVersion</key><string>$VERSION</string>
  <key>LSMinimumSystemVersion</key><string>14.0</string>
  <key>NSHighResolutionCapable</key><true/>
  <key>NSHumanReadableCopyright</key><string>GTAVSWITCH360 by imnotsharingmyname. GNU GPL 3.0 or later.</string>
</dict>
</plist>
PLIST
xattr -cr "$APP"
codesign --force --deep --sign - "$APP" > /dev/null
if [ $RELEASE = 1 ]; then
  ZIP="$DIR/GTAVSWITCH360-Converter-macOS-$VERSION.zip"
  rm -f "$ZIP"
  ditto -c -k --norsrc --noextattr --noacl --keepParent "$APP" "$ZIP"
  (cd "$DIR" && shasum -a 256 "$(basename "$ZIP")" > "$(basename "$ZIP").sha256")
  cat "$ZIP.sha256"
  echo "release: $ZIP"
else
  mkdir -p "$HOME/Applications"
  rm -rf "$HOME/Applications/$NAME.app"
  cp -R "$APP" "$HOME/Applications/"
  echo "installed: $HOME/Applications/$NAME.app"
fi
