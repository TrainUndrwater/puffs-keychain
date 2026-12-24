#!/usr/bin/env python3
"""The animated drawings' test, with no paid request (23 Dec): leaves a sample GIF where the bridge hands it to the
keychain (companion/puffs_bridge.py DRAW_TEST_GIF), then a screenshot ask runs it through the real path:

    python3 tools/puffs_draw_test.py build/gif-test/fox.gif
    companion/.venv-faces/bin/python tools/puffs_screen.py --via-bridge --screen drawtest   # full screen, looping
    companion/.venv-faces/bin/python tools/puffs_screen.py --via-bridge --screen chat       # its bubble
    companion/.venv-faces/bin/python tools/puffs_screen.py --via-bridge --screen gallery    # its tile

--clear takes the sample away again (the bridge then answers 404)."""
import argparse
import shutil
import sys
from pathlib import Path

DEST = Path("~/.cache/puffs/draw-test.gif").expanduser()
MAX_BYTES = 64 * 48 * 1024   # the keychain takes at most 64 pieces of 48 KB

ap = argparse.ArgumentParser()
ap.add_argument("gif", nargs="?")
ap.add_argument("--clear", action="store_true")
a = ap.parse_args()
if a.clear:
    DEST.unlink(missing_ok=True)
    sys.exit(print("the sample GIF is gone"))
if not a.gif:
    ap.error("a GIF, or --clear")
src = Path(a.gif)
head = src.read_bytes()[:6]
if head not in (b"GIF87a", b"GIF89a"):
    sys.exit(f"{src} isn't a GIF")
if src.stat().st_size > MAX_BYTES:
    sys.exit(f"{src} is over {MAX_BYTES // 1024} KB")
DEST.parent.mkdir(parents=True, exist_ok=True)
shutil.copyfile(src, DEST)
print(f"the bridge has it ({src.stat().st_size // 1024} KB); now: tools/puffs_screen.py --via-bridge --screen drawtest")
