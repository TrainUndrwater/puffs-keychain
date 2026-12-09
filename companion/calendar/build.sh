#!/bin/sh
# Builds the read-only calendar reader the bridge uses (needs Xcode command line tools).
cd "$(dirname "$0")" && mkdir -p bin && swiftc -O -o bin/puffs-calendar puffs_calendar.swift \
  -Xlinker -sectcreate -Xlinker __TEXT -Xlinker __info_plist -Xlinker Info.plist && echo "built calendar/bin/puffs-calendar"
