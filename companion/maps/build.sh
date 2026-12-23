#!/bin/sh
# Builds Puffs Maps, the place card's map maker the bridge uses (needs Xcode command line tools; MapKit is part of
# macOS: no key, no package). A tiny background app, opened by the launcher outside the bridge's sandbox, where
# MapKit can load its map tiles (puffs_maps.swift).
set -e
cd "$(dirname "$0")"
A="bin/Puffs Maps.app"
rm -rf "$A" && mkdir -p "$A/Contents/MacOS"
swiftc -O -suppress-warnings -o "$A/Contents/MacOS/puffs-maps" puffs_maps.swift
python3 - <<'PY'
import plistlib
p = plistlib.load(open("Info.plist", "rb"))
p.update(CFBundleExecutable="puffs-maps", CFBundlePackageType="APPL", CFBundleVersion="1",
         LSUIElement=True, LSBackgroundOnly=True)
plistlib.dump(p, open("bin/Puffs Maps.app/Contents/Info.plist", "wb"))
PY
codesign --force --sign - "$A"
echo "built $A"
