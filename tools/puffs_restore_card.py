#!/usr/bin/env python3
"""
Set up a fresh microSD card for the keychain, over Wi-Fi, from what the Mac keeps.

    1. Format the new card FAT32 on the Mac (Disk Utility: MS-DOS (FAT), Master Boot Record).
    2. Put it in the keychain and turn it on (it makes its own folders on first boot).
    3. python3 tools/puffs_restore_card.py --host 192.168.1.50

What goes back on the card:
  * puffs/sprites/<pal>/  the pals (and Tansy's video clips), from --src
                          (default ~/Puffs/sd-staging-v6-380), via puffs_upload_pals.py
  * puffs/chat.txt        the Messages history, from the vault's Keychain/chat.txt
                          (the Mac's sync backs it up each time it connects)

What the keychain makes again by itself: puffs/inbox/ (new recordings) and
puffs/Conversations/ (new talk logs; the old ones are already in the vault).
Wi-Fi, the token and settings live in the keychain's own memory, not on the card.
Reads the token from ~/.config/puffs/config.json and never prints it.
"""
import argparse
import json
import subprocess
import sys
import urllib.error
import urllib.request
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from puffs_host import keychain_base
import sys as _sys
_sys.path.insert(0, str(__import__('pathlib').Path(__file__).resolve().parent))
import puffs_sign  # noqa: E402  (signed requests to the keychain)

ap = argparse.ArgumentParser()
ap.add_argument("--host", help="the keychain's IP address (default: puffs.local, then its last known address)")
ap.add_argument("--src", default=str(Path.home() / "Puffs/sd-staging-v6-380"), help="folder holding puffs/sprites/<pal>/")
ap.add_argument("--chat", help="chat history to restore (default: <vault>/<folder>/Keychain/chat.txt)")
ap.add_argument("--replace-chat", action="store_true", help="overwrite chat history already on the card")
ap.add_argument("--skip-pals", action="store_true", help="only restore the chat history")
args = ap.parse_args()

cfg = json.loads((Path.home() / ".config/puffs/config.json").read_text())
base = "http://" + args.host if args.host else keychain_base()

if not args.skip_pals:
    cmd = [sys.executable, str(Path(__file__).with_name("puffs_upload_pals.py")), "--src", args.src]
    if args.host:
        cmd += ["--host", args.host]
    if subprocess.run(cmd).returncode:
        sys.exit("Pals didn't all go over; run this again (finished pals are kept).")

chat = Path(args.chat).expanduser() if args.chat else \
    Path(cfg.get("vault", Path.home() / "Documents/Puffs")).expanduser() / cfg.get("folder", "") / "Keychain" / "chat.txt"
if not chat.exists():
    print(f"No chat history backup at {chat}; Messages starts empty.")
    sys.exit(0)


class _NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *a, **k):
        return None


req = puffs_sign.request(base + "/api/chat" + ("?replace=1" if args.replace_chat else ""), cfg["token"],
                         chat.read_bytes(), "PUT", {"Content-Type": "text/plain"})
try:
    with urllib.request.build_opener(_NoRedirect).open(req, timeout=60) as r:
        r.read()
    print(f"Chat history restored ({chat.stat().st_size} bytes). Restart the keychain to see it in Messages.")
except urllib.error.HTTPError as e:
    msg = e.read().decode(errors="replace")
    sys.exit(f"Chat history not restored: {msg or e}" + (" (use --replace-chat to overwrite)" if "already" in msg else ""))
