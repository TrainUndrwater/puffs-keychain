#!/usr/bin/env python3
"""
Flash the keychain over Wi-Fi (owner, 19 Dec; docs/OTA.md). No USB cable.

    python3 tools/puffs_ota.py                      # firmware/build/mem/puffs.bin
    python3 tools/puffs_ota.py --build firmware/build/ota
    python3 tools/puffs_ota.py --status             # what's staged, and what the keychain said

Run tools/preflash.sh first, as for a USB flash. The Mac can't open a connection to the keychain
on this network, so the build goes to the bridge on this Mac, which offers it in the keychain's
next check-in (every 5 s on the charger, 20 s on battery when idle). The keychain fetches it over
its own signed, sealed requests, keeps it only if the sha256 matches, restarts into it
(silently), and a build that doesn't stay up 60 s with Wi-Fi is rolled back on its own. This
waits for "marked good" and prints the seconds. The keychain needs a build that fetches (one USB
flash). Reads the token from ~/.config/puffs/config.json and never prints it.
"""
import argparse
import json
import subprocess
import sys
import time
import urllib.error
import urllib.request
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
BRIDGE_PORT = 8765   # the bridge on this Mac (config.json bridge_port)
import puffs_sign  # noqa: E402  (signed requests: the token itself is never sent)

ROOT = Path(__file__).resolve().parent.parent
APP_DESC_AT = 0x20          # esp_app_desc_t right after the image and first segment headers
APP_DESC_MAGIC = 0xABCD5432


def image_info(data: bytes) -> dict:
    """The ESP-IDF app description inside a build: project, version, ELF sha256."""
    if len(data) < APP_DESC_AT + 256 or data[0] != 0xE9:
        raise ValueError("not an ESP32 app image")
    d = data[APP_DESC_AT:APP_DESC_AT + 256]
    if int.from_bytes(d[0:4], "little") != APP_DESC_MAGIC:
        raise ValueError("no app description in the image")
    text = lambda a, n: d[a:a + n].split(b"\0", 1)[0].decode("utf-8", "replace")  # noqa: E731
    return {"version": text(16, 32), "project": text(48, 32), "elf_sha256": d[144:176].hex()}


def bridge_call(token: str, data: bytes | None = None, timeout: int = 30) -> dict:
    """GET (or POST the build to) the bridge's /api/ota-relay, signed, without the token."""
    url = "http://127.0.0.1:%d/api/ota-relay" % BRIDGE_PORT
    req = puffs_sign.request(url, token, data, "POST" if data is not None else "GET",
                             {"Content-Type": "application/octet-stream"})
    req.remove_header("X-puffs-token")   # signed only, even to the bridge on loopback
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return json.loads(r.read() or b"{}")


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--build", default=str(ROOT / "firmware/build/mem"), help="build folder holding puffs.bin")
    ap.add_argument("--status", action="store_true", help="only show what's staged and the keychain's reports")
    ap.add_argument("--no-wait", action="store_true", help="stage it and return")
    ap.add_argument("--timeout", type=int, default=600, help="seconds to wait for the keychain (default 600)")
    ap.add_argument("--screens", default="home", help="once it's good, a picture of each of these screens for the owner "
                    "(owner, 23 Dec 11:25 AM), comma-separated; \"\" for none. Default: home")
    args = ap.parse_args(argv)

    token = json.loads((Path.home() / ".config/puffs/config.json").read_text())["token"]
    try:
        if args.status:
            print(json.dumps(bridge_call(token), indent=2))
            return 0
        image = Path(args.build).expanduser() / "puffs.bin"
        data = image.read_bytes()
        info = image_info(data)
        if info["project"] != "puffs":
            print(f"{image} is a '{info['project']}' build, not puffs")
            return 1
        t0 = time.time()
        st = bridge_call(token, data, timeout=60)
    except urllib.error.HTTPError as e:
        print(f"the bridge refused it: {e.read().decode(errors='replace').strip() or e.code}")
        return 1
    except OSError as e:
        print(f"can't reach the bridge on this Mac ({e}). Is the Puffs menu app running?")
        return 1
    print(f"{info['version']} ({len(data) / 1e6:.2f} MB) staged on the bridge; the keychain fetches it at its next check-in")
    if args.no_wait:
        return 0
    seen = set()
    while time.time() - t0 < args.timeout:
        time.sleep(2)
        try:
            st = bridge_call(token, timeout=10)
        except (OSError, ValueError):
            continue
        for r in st.get("reports", []):
            key = (r.get("state"), r.get("at"))
            if key in seen:
                continue
            seen.add(key)
            state, why = r.get("state"), r.get("why")
            if state == "got":
                print(f"fetched and written in {r.get('ms', 0) / 1000:.1f} s ({why}); "
                      f"restarting, {time.time() - t0:.0f} s so far")
            elif state == "good":
                if r.get("elf") == info["elf_sha256"]:
                    print(f"done: {r.get('version')} marked good, {time.time() - t0:.0f} s in all")
                if r.get("elf") != info["elf_sha256"]:   # an older build's report, or another build
                    print(f"  (that was {r.get('version')}, not this build: still waiting)")
                    continue
                return screens_after(args.screens)
            elif state in ("failed", "refused"):
                print(f"the keychain {state} it: {why}")
                return 1
    print("timed out waiting; see --status")
    return 1


def screens_after(screens: str) -> int:
    """Owner, 23 Dec 11:25 AM: "if we push out an update, you should give me a screenshot of that specific screen":
    after a good install, Puffs wakes, opens each screen and sends its picture (tools/puffs_screen.py --via-bridge).
    The install already counts as done: a missing picture is said, not a failure."""
    names = [s.strip() for s in screens.split(",") if s.strip()]
    if names:
        time.sleep(20)   # the bridge offers the ask at its next check-in; the restart is over by now
    faces = ROOT / "companion" / ".venv-faces" / "bin" / "python"   # Pillow, for the round mask
    py = str(faces) if faces.exists() else sys.executable
    for name in names:
        r = subprocess.run([py, "-I", str(ROOT / "tools" / "puffs_screen.py"), "--via-bridge", "--screen", name],
                           capture_output=True, text=True, timeout=200)
        last = ((r.stdout or r.stderr).strip().splitlines() or ["no answer"])[-1]
        print(f"screen {name}: " + last)
        if r.returncode != 0 or "saved" not in last:   # no picture: nothing more is asked of it
            left = names[names.index(name) + 1:]
            if left:
                print(f"not asked: {', '.join(left)} (the last one didn't come back)")
            break
    return 0


if __name__ == "__main__":
    sys.exit(main())
