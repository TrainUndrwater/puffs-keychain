#!/bin/bash
# The gate before every flash (owner, 11 Dec): the host regression tests and the
# Mac bridge's tests. Any failure stops here, and nothing gets flashed.
set -e
cd "$(dirname "$0")/.."
# the image is there and was built from this checkout's commit
python3 tools/check_image_fresh.py "${1:-firmware/build/mem}"
# the build folder about to be flashed keeps the chosen settings (argument; default build/mem)
python3 tools/check_build_config.py "${1:-firmware/build/mem}"
# ...and a fresh build folder gives the same sdkconfig (18 Dec): no setting lives only in the build folder
python3 tools/check_regen.py "${1:-firmware/build/mem}" ${PUFFS_SECRETS:+"$PUFFS_SECRETS"}
# the downloaded firmware components are still the ones pinned in git (audit, 18 Dec)
python3 tools/check_fw_lock.py
# the tests (27 Dec: tools/preflash_tests.sh, the same tests run side by side; a pass for this exact tree,
# clean, from earlier in this build - fullflash starts them alongside the compile - is used, else they run now)
tools/preflash_tests.sh --reuse
python3 tools/fps_report.py --brief 2>/dev/null || true
echo "preflash: all passed"
