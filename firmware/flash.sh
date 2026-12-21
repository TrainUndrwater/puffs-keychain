#!/usr/bin/env bash
# Build, flash, and open the serial monitor for one milestone.
#
#   ./flash.sh 0            day-one self-test
#   ./flash.sh 5            the keychain as shipped (config/shipped.cfg)
#   ./flash.sh 2            note button
#   ./flash.sh 6            experimental: talk to Claude + wake word on the shelf
#   ./flash.sh 4 /dev/cu.usbmodem1101   (pick the port yourself)
#
# Needs ESP-IDF in this terminal first:  . ~/esp/esp-idf/export.sh
# Quit the monitor with Ctrl+]
set -euo pipefail
cd "$(dirname "$0")"

case "${1:-}" in
  0) cfg=m0-selftest ;;
  1) cfg=m1-avatar ;;
  2) cfg=m2-notes ;;
  3) cfg=m3-always-on ;;
  4) cfg=m4-sync ;;
  5) cfg=shipped ;;   # milestone 5 plus every shipped setting (was m5-talk alone, which lacked them)
  6) cfg=m6-wake ;;
  *) echo "usage: ./flash.sh <0-6> [port]"; exit 1 ;;
esac

if ! command -v idf.py >/dev/null; then
  echo "ESP-IDF isn't active in this terminal. Run:  . ~/esp/esp-idf/export.sh"
  exit 1
fi

defaults="sdkconfig.defaults;config/$cfg.cfg"
if [[ -f config/secrets.cfg ]]; then
  defaults="$defaults;config/secrets.cfg"
  token=$(sed -n 's/^CONFIG_PUFFS_SYNC_TOKEN="\(.*\)"/\1/p' config/secrets.cfg)  # puffs-allow-secret (reads the token, contains none)
  if [[ "$1" -ge 4 && ( ${#token} -lt 16 || "$token" == "change-me" ) ]]; then
    echo "Set CONFIG_PUFFS_SYNC_TOKEN in config/secrets.cfg to a random string of 16+ characters:"
    echo '  python3 -c "import secrets; print(secrets.token_urlsafe(24))"'
    exit 1
  fi
elif [[ "$1" -ge 4 ]]; then
  echo "Milestone $1 needs Wi-Fi settings: cp config/secrets.cfg.example config/secrets.cfg and edit it."
  exit 1
fi

port="${2:-}"
if [[ -z "$port" ]]; then
  port="$(ls /dev/cu.usbmodem* 2>/dev/null | head -n1 || true)"
fi
if [[ -z "$port" ]]; then
  echo "No board found. Plug it in with a data USB-C cable (see docs/FLASHING.md, 'Board not found')."
  exit 1
fi

# Settings come only from the files above, so edits to them always apply.
rm -f "build/$cfg/sdkconfig"
echo "Milestone $1 -> $port"
idf.py -B "build/$cfg" -D SDKCONFIG="build/$cfg/sdkconfig" -D SDKCONFIG_DEFAULTS="$defaults" \
  -p "$port" flash monitor
