#!/usr/bin/env python3
"""
Send pal animations to the keychain over Wi-Fi (no need to take the card out).

    python3 tools/puffs_upload_pals.py --host 10.0.4.191
    python3 tools/puffs_upload_pals.py --host 10.0.4.191 --src ~/Puffs/sd-staging-v3 tansy

Each pal's files go into puffs/sprites/<pal>.new on the keychain's card; when
all of them arrived it swaps the folder in. The old set is kept beside it as
<pal>.old-1 (nothing is deleted). Reads the token from
~/.config/puffs/config.json and never prints it.
"""
import argparse
import json
import re
import sys
import time
import urllib.request
from pathlib import Path

import sys
sys.path.insert(0, str(Path(__file__).resolve().parent))
from puffs_host import keychain_base
import sys as _sys
_sys.path.insert(0, str(__import__('pathlib').Path(__file__).resolve().parent))
import puffs_sign  # noqa: E402  (signed requests to the keychain)

ap = argparse.ArgumentParser()
ap.add_argument("--host", help="the keychain's IP address (default: puffs.local, then its last known address)")
ap.add_argument("--src", default=str(Path.home() / "Puffs/sd-staging-v6-380"), help="folder holding puffs/sprites/<pal>/")
ap.add_argument("--retire", action="store_true",
                help="hide the named pals from Faces instead: the keychain moves them to puffs/sprites-retired/ "
                     "(nothing deleted; uploading one again brings it back)")
ap.add_argument("--list", action="store_true", help="list the faces on the card (and the hidden ones)")
ap.add_argument("pals", nargs="*", help="which pals (default: all in --src)")
args = ap.parse_args()

token = json.loads((Path.home() / ".config/puffs/config.json").read_text())["token"]
root = Path(args.src).expanduser() / "puffs" / "sprites"
pals = args.pals or sorted(p.name for p in root.iterdir() if p.is_dir() and re.fullmatch(r"[a-z0-9_-]+", p.name))
base = "http://" + args.host if args.host else keychain_base()


class _NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *a, **k):
        return None


opener = urllib.request.build_opener(_NoRedirect)


def call(method, path, data=None, timeout=300):
    req = puffs_sign.request(base + path, token, data, method, {"Content-Type": "application/octet-stream"})
    with opener.open(req, timeout=timeout) as r:
        return r.read()


if args.list:   # 23 Dec: which faces the card holds (Faces showed the first 16 only)
    try:
        print(call("GET", "/api/sprites", None, timeout=30).decode(errors="replace"), end="")
    except (OSError, TimeoutError) as e:
        sys.exit(f"Puffs didn't answer ({type(e).__name__}): is it awake and on Wi-Fi?")
    sys.exit(0)

if args.retire:   # owner, 23 Dec 9:09 AM: hide reindeer v1/v2 from the switcher, keep them for later
    if not args.pals:
        sys.exit("--retire needs the pal names, e.g. --retire reindeer reindeer2")
    for pal in args.pals:
        if not re.fullmatch(r"[a-z0-9_-]+", pal):
            sys.exit(f"{pal}: not a pal folder name")
        for attempt in (1, 2):   # once more after a pause: a busy keychain (an update arriving) can miss one
            try:
                call("POST", "/api/sprites-retire?name=" + pal, b"", timeout=30)
                print(f"{pal}: hidden from Faces (kept on the card in puffs/sprites-retired/)")
            except urllib.error.HTTPError as e:
                if e.code == 404:
                    print(f"{pal}: not on the card (already hidden, or never uploaded)")
                else:
                    print(f"{pal}: not hidden ({e.code} {e.read().decode(errors='replace')[:60]})")
            except (OSError, TimeoutError) as e:
                if attempt == 1:
                    print(f"{pal}: Puffs didn't answer ({type(e).__name__}); trying again in 20 s")
                    time.sleep(20)
                    continue
                print(f"{pal}: Puffs didn't answer twice. Is it awake, on Wi-Fi, not mid-update? Run this again in a minute")
            break
    sys.exit(0)

total_b, t_all = 0, time.time()
for pal in pals:
    files = sorted((root / pal).glob("*.bin"))
    if not files:
        print(f"{pal}: no .bin files in {root / pal}, skipping")
        continue
    size = sum(f.stat().st_size for f in files)
    print(f"{pal}: {len(files)} files, {size / 1e6:.1f} MB")
    for f in files:
        t = time.time()
        for attempt in range(3):
            try:
                call("PUT", f"/api/sprites/{pal}/{f.name}", f.read_bytes())
                break
            except Exception as e:
                if attempt == 2:
                    sys.exit(f"  {f.name}: failed ({e}). The old files are untouched; run this again.")
                print(f"  {f.name}: retrying ({e})")
                time.sleep(3)
        dt = time.time() - t
        total_b += f.stat().st_size
        print(f"  {f.name}: {f.stat().st_size / 1e6:.1f} MB in {dt:.0f} s ({f.stat().st_size / dt / 1024:.0f} KB/s)")
    call("POST", f"/api/sprites/{pal}/commit", b"")
    print(f"{pal}: in place")
dt = time.time() - t_all
print(f"Done: {total_b / 1e6:.0f} MB in {dt / 60:.1f} min ({total_b / dt / 1024:.0f} KB/s)")
