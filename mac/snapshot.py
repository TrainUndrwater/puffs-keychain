#!/usr/bin/env python3
"""Pictures of the Mac app's panel from made-up data, for checking how it looks before it's installed (26 Dec).

    mac/snapshot.py OUTDIR [PuffsBar binary]      all-well.png, needs-you.png, sees.png, restart.png, dark.png, puffs-off.png,
                                                  sending.png

Build first (swift build -c release in mac/PuffsBar). It starts no bridge and leaves the running app alone.
"""
import copy
import json
import subprocess
import sys
import tempfile
import time
from pathlib import Path


def sample(now: float) -> dict:
    sees = {"live_voice": True, "voice_personal": True, "voice_private": True, "voice_cameras": True, "gpt_pictures": True}
    return {
        "health": {"ok": True, "pid": 1, "up_s": 2100, "month_usd": [5.02, 15.0],
                   "provider_month_usd": {"claude": [1.2, 5.0], "openai": [5.02, 15.0]}, "build": "0000000 sample",
                   "keychain_s": 5, "model": {"now": "gpt", "gpt_ready": True}, "live": None, "warnings": [], "openai_sees": sees,
                   "features": {"cameras": {"count": 3, "paused_min": 0}, "watch": True, "sonos": {"rooms": 7},
                                "long_jobs": False, "away": False, "tts": "chatterbox", "brain": "api"},
                   "panel": {"device": {"battery": 78, "charging": False, "usb": False, "at": now - 120, "build": "0000000"},
                             "last_alert": now - 1200, "staged": False, "needs": [],
                             "notes": {"last": now - 300, "waiting": 0, "failed": 0, "folder": "/tmp"}}},
        "switches": {"cameras": True, "watch": True, "sonos": True, "long_jobs": False, "away": True, **sees, "notes_on_puffs": True,
                     "away_set": False, "cameras_set": True, "tts": "chatterbox"},
        "updates": []}


def states(now: float) -> dict:
    well = sample(now)
    bad = copy.deepcopy(well)
    bad["health"]["warnings"] = [
        {"key": "cameras", "title": "The camera sign-in expired", "sub": "No camera alerts until it's renewed.", "since": now - 9000},
        {"key": "vnotes", "title": "1 couldn't be written up", "sub": "", "since": now - 600}]
    bad["health"]["panel"]["notes"]["failed"] = 1
    bad["updates"] = ["The bridge's new version starts with Restart."]
    off, sending = copy.deepcopy(well), copy.deepcopy(well)   # the picker: Puffs away, a pick on its way
    off["health"]["model"].update(off=True, note="Puffs can't be reached right now.")
    sending["health"]["model"].update(sending="claude", note="Sending to Puffs\u2026")
    changed = copy.deepcopy(well)
    changed["switches"]["voice_personal"] = False
    return {"all-well": (well, []), "needs-you": (bad, []), "sees": (well, ["sees"]), "restart": (changed, ["sees"]),
            "dark": (bad, ["dark"]), "puffs-off": (off, []), "sending": (sending, [])}


def main(argv: list) -> int:
    if not argv:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    app = argv[1] if len(argv) > 1 else str(Path(__file__).parent / "PuffsBar/.build/release/PuffsBar")
    out = Path(argv[0])
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as d:
        for name, (data, how) in states(time.time()).items():
            f = Path(d) / "sample.json"
            f.write_text(json.dumps(data))
            subprocess.run([app, "--snapshot", str(f), str(out / f"{name}.png"), *how], check=True, timeout=30)
            print(out / f"{name}.png")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
