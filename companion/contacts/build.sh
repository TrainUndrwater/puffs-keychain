#!/bin/sh
# Builds the read-only contacts reader the bridge uses (needs Xcode command line tools).
# It's a tiny background app so macOS asks for (and remembers) Contacts access for
# "Puffs Contacts" itself, whichever terminal started the bridge.
set -e
cd "$(dirname "$0")"
A="bin/Puffs Contacts.app"
rm -rf "$A" && mkdir -p "$A/Contents/MacOS"
swiftc -O -o "$A/Contents/MacOS/puffs-contacts" puffs_contacts.swift
python3 - <<'PY'
import plistlib
p = plistlib.load(open("Info.plist", "rb"))
p.update(CFBundleExecutable="puffs-contacts", CFBundlePackageType="APPL", CFBundleVersion="1",
         LSUIElement=True, LSBackgroundOnly=True)
plistlib.dump(p, open("bin/Puffs Contacts.app/Contents/Info.plist", "wb"))
PY
codesign --force --sign - "$A"
echo "built $A"
