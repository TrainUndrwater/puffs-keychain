#!/usr/bin/env python3
"""
Send pal animations to the keychain over Wi-Fi (no need to take the card out).

    python3 tools/puffs_upload_pals.py --host 192.168.1.50
    python3 tools/puffs_upload_pals.py --host 192.168.1.50 --src ~/Puffs/sd-staging-v3 tansy

Each pal's files go into puffs/sprites/<pal>.new on the keychain's card; when
all of them arrived it swaps the folder in. The old set is kept beside it as
<pal>.old-1 (nothing is deleted). Reads the token from
~/.config/puffs/config.json and never prints it.

While the owner uses Puffs (a touch in the last 3 min) it answers 409 "in use"; this waits, asking every 30 s for
up to 60 min, and goes on at the file it was on (27 Dec, tools/upload_wait.py). --retire waits the same way.
"""
import argparse
import json
import re
import sys
import time
import urllib.error
import urllib.request
from pathlib import Path

import sys
sys.path.insert(0, str(Path(__file__).resolve().parent))
from puffs_host import keychain_base
import sys as _sys
_sys.path.insert(0, str(__import__('pathlib').Path(__file__).resolve().parent))
import puffs_sign  # noqa: E402  (signed requests to the keychain)
from upload_wait import send, StillInUse  # noqa: E402  (27 Dec: waits while the owner uses Puffs)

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
        try:   # 27 Dec: refused while the owner uses Puffs (409 "in use"): waits, as an upload does
            send(lambda: call("POST", "/api/sprites-retire?name=" + pal, b"", timeout=30), pal)
            print(f"{pal}: hidden from Faces (kept on the card in puffs/sprites-retired/)")
        except urllib.error.HTTPError as e:
            if e.code == 404:
                print(f"{pal}: not on the card (already hidden, or never uploaded)")
            else:
                print(f"{pal}: not hidden ({e.code} {getattr(e, 'body', '')})")
        except StillInUse as e:
            print(f"{e}. Run this again later")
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
        data = f.read_bytes()
        try:   # in use, or the connection dropped: wait, then this file again (the ones before it are on the card)
            send(lambda: call("PUT", f"/api/sprites/{pal}/{f.name}", data), f.name)
        except (urllib.error.HTTPError, StillInUse) as e:
            sys.exit(f"  {f.name}: failed ({e}). The old files are untouched; run this again.")
        dt = time.time() - t
        total_b += f.stat().st_size
        print(f"  {f.name}: {f.stat().st_size / 1e6:.1f} MB in {dt:.0f} s ({f.stat().st_size / dt / 1024:.0f} KB/s)")
    send(lambda: call("POST", f"/api/sprites/{pal}/commit", b""), pal + " commit")
    print(f"{pal}: in place")
dt = time.time() - t_all
print(f"Done: {total_b / 1e6:.0f} MB in {dt / 60:.1f} min ({total_b / dt / 1024:.0f} KB/s)")
