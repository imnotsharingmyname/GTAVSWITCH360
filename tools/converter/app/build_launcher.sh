#!/usr/bin/env bash
# GTAVSWITCH360 (2026-12-16): builds "GTAVSWITCH360 Converter.app" from ConverterApp.swift (the Xcode command line tools'
# swiftc, no Xcode project) into out/, and copies it to ~/Applications. The app runs tools/converter/convert.sh from
# this repository, so keep the repository where it is (or build the app again after moving it).
#   tools/converter/app/build_launcher.sh
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
NAME="GTAVSWITCH360 Converter"
APP="$ROOT/out/$NAME.app"
rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
swiftc -O -parse-as-library -target arm64-apple-macos14.0 \
  "$ROOT/tools/converter/app/ConverterApp.swift" -o "$APP/Contents/MacOS/Converter"
printf '%s\n' "$ROOT" > "$APP/Contents/Resources/repo_path.txt"
cat > "$APP/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>CFBundleName</key><string>$NAME</string>
  <key>CFBundleDisplayName</key><string>$NAME</string>
  <key>CFBundleIdentifier</key><string>io.github.gtavswitch360.converter</string>
  <key>CFBundleExecutable</key><string>Converter</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>1.0</string>
  <key>CFBundleVersion</key><string>1</string>
  <key>LSMinimumSystemVersion</key><string>14.0</string>
  <key>NSHighResolutionCapable</key><true/>
</dict>
</plist>
PLIST
codesign --force --sign - "$APP" > /dev/null 2>&1 || true
mkdir -p "$HOME/Applications"
rm -rf "$HOME/Applications/$NAME.app"
cp -R "$APP" "$HOME/Applications/"
echo "built: $APP"
echo "installed: $HOME/Applications/$NAME.app"
