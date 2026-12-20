#!/bin/zsh
# Builds the Puffs menu bar app (PuffsBar.app) and puts it in ~/Applications.
# Needs Apple's command line tools (xcode-select --install); no Xcode project.
#
#   mac/build.sh          build, install, and open it
#
# On first open the app takes over from tools/bridge.sh: it boots out and
# disables the is.puffs.bridge LaunchAgent (plist kept), adds itself as a login
# item, and runs the bridge as its own child. Back to the old way:
# quit the app, remove it from Login Items, then tools/bridge.sh install.
set -eu
HERE="${0:A:h}"
REPO="${HERE:h}"
APP="$HOME/Applications/PuffsBar.app"
cd "$HERE/PuffsBar"
swift build -c release
BIN="$(swift build -c release --show-bin-path)/PuffsBar"
pkill -x PuffsBar 2>/dev/null || true   # the bridge keeps running; the new app picks it up
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
cp "$BIN" "$APP/Contents/MacOS/PuffsBar"
# The app icon: the Monster pal (owner, 18 Dec 10:44 AM: fine in the repo, personal project)
ICON_PNG="$HERE/AppIcon.png"
SET="$(mktemp -d)/AppIcon.iconset"; mkdir -p "$SET"
for s in 16 32 128 256 512; do
  sips -z $s $s "$ICON_PNG" --out "$SET/icon_${s}x${s}.png" >/dev/null
  sips -z $((s*2)) $((s*2)) "$ICON_PNG" --out "$SET/icon_${s}x${s}@2x.png" >/dev/null
done
iconutil -c icns "$SET" -o "$APP/Contents/Resources/AppIcon.icns"
cat > "$APP/Contents/Info.plist" <<P
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>CFBundleIdentifier</key><string>is.puffs.bar</string>
  <key>CFBundleName</key><string>PuffsBar</string>
  <key>CFBundleDisplayName</key><string>Puffs</string>
  <key>CFBundleExecutable</key><string>PuffsBar</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>1.0</string>
  <key>CFBundleVersion</key><string>$(git -C "$REPO" rev-parse --short HEAD 2>/dev/null || echo 1)</string>
  <key>LSMinimumSystemVersion</key><string>13.0</string>
  <key>LSUIElement</key><true/>
  <key>NSBluetoothAlwaysUsageDescription</key><string>Puffs nudges your keychain over Bluetooth when something is waiting, so it can keep Wi-Fi off on battery.</string>
  <key>NSLocalNetworkUsageDescription</key><string>The Puffs bridge talks to your keychain and Sonos speakers on your home network.</string>
  <key>PuffsRepo</key><string>$REPO</string>
  <key>CFBundleIconFile</key><string>AppIcon</string>
</dict>
</plist>
P
plutil -lint "$APP/Contents/Info.plist" >/dev/null
codesign --force --sign - "$APP"   # ad hoc: runs on this Mac only
echo "built $APP"
open "$APP"
