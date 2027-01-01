#!/usr/bin/env python3
"""
Flash the keychain over Wi-Fi (19 Dec; docs/OTA.md). No USB cable.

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
import puffs_talk  # noqa: E402  (never during a talk)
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


def bridge_call(token: str, data: bytes | None = None, timeout: int = 30, now: bool = False) -> dict:
    """GET (or POST the build to) the bridge's /api/ota-relay, signed, without the token. now: "?now=1" (signed too)."""
    url = "http://127.0.0.1:%d/api/ota-relay" % BRIDGE_PORT
    if now and data is not None:
        url += "?now=1"
    req = puffs_sign.request(url, token, data, "POST" if data is not None else "GET",
                             {"Content-Type": "application/octet-stream"})
    req.remove_header("X-puffs-token")   # signed only, even to the bridge on loopback
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return json.loads(r.read() or b"{}")


OLD_BUILD_S = 6 * 3600


def build_refusal(build, old_ok=False, now=None):
    """Why this build must not be installed, or None. Never a default folder; never a stale image unasked."""
    if not build:
        return "name the build to install with --build (there is no default); for pictures only use --shots"
    image = Path(build).expanduser() / "puffs.bin"
    if not image.is_file():
        return f"no puffs.bin in {build}"
    age = (now if now is not None else time.time()) - image.stat().st_mtime
    if age > OLD_BUILD_S and not old_ok:
        return f"{image} is {age / 3600:.0f} h old: refusing a stale build (pass --old-ok if that's really meant)"
    return None


def running_version(status):
    """What Puffs runs, from its newest good report (None if unknown)."""
    good = [r for r in status.get("reports", []) if r.get("state") == "good" and r.get("version")]
    return max(good, key=lambda r: r.get("at") or 0)["version"] if good else None


def is_ancestor(old, new, repo=ROOT):
    import subprocess
    old, new = old.split("-")[0], new.split("-")[0]
    r = subprocess.run(["git", "-C", str(repo), "merge-base", "--is-ancestor", old, new], capture_output=True)
    return r.returncode == 0


def lineage_refusal(running, build, rollback=None, ancestor=is_ancestor):
    """A build must descend from what Puffs runs, unless it's a named rollback to exactly that build."""
    if rollback:
        return None if build.split("-")[0].startswith(rollback[:7]) else f"--rollback {rollback} doesn't match this build ({build})"
    if not running:
        return None   # nothing known yet (first install): the stale-age check still applies
    if not ancestor(running, build):
        return (f"this build ({build}) doesn't come after what Puffs runs ({running}): refusing "
                f"(use --rollback <hash> to go back on purpose)")
    return None


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    # no default (27 Dec: "--screens pals" alone installed the stale 16 Dec firmware/build/mem): always named
    ap.add_argument("--build", default=None, help="build folder holding puffs.bin (required to install)")
    ap.add_argument("--shots", default=None, help="only take pictures of these screens (comma-separated); installs nothing")
    ap.add_argument("--rollback", default=None, help="going back on purpose: the rollback's name (its hash); skips the "
                    "newer-than-what-Puffs-runs check")
    ap.add_argument("--old-ok", action="store_true", help="install a puffs.bin older than %d h anyway" % (OLD_BUILD_S // 3600))
    ap.add_argument("--status", action="store_true", help="only show what's staged and the keychain's reports")
    ap.add_argument("--no-wait", action="store_true", help="stage it and return")
    ap.add_argument("--now", action="store_true", help="the owner said push: Puffs takes it at once though touched a "
                    "moment ago (closing Music or a sheet), never in a call, a recording, a camera clip or on low battery")
    ap.add_argument("--hung-talk", action="store_true", help="a talk is open that hangs: install anyway")
    ap.add_argument("--timeout", type=int, default=600, help="seconds to wait for the keychain (default 600)")
    ap.add_argument("--screens", default="home", help="once it's good, a picture of each of these screens for the owner "
                    "(23 Dec), comma-separated; \"\" for none. Default: home")
    args = ap.parse_args(argv)

    token = json.loads((Path.home() / ".config/puffs/config.json").read_text())["token"]
    try:
        if args.status:
            print(json.dumps(bridge_call(token), indent=2))
            return 0
        if args.shots is not None:
            return screens_after(args.shots)
        why = build_refusal(args.build, args.old_ok)
        if why:
            print(why)
            return 2
        image = Path(args.build).expanduser() / "puffs.bin"
        data = image.read_bytes()
        info = image_info(data)
        if info["project"] != "puffs":
            print(f"{image} is a '{info['project']}' build, not puffs")
            return 1
        why = lineage_refusal(running_version(bridge_call(token)), info["version"], args.rollback)
        if why:
            print(why)
            return 2
        why = puffs_talk.refusal(puffs_talk.health(), args.hung_talk)   # last, right before Puffs gets it
        if why:
            print(f"not now: {why}")
            return 3
        t0 = time.time()
        st = bridge_call(token, data, timeout=60, now=args.now)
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
            elif state == "retrying":   # no memory even for a small piece: it restarts once and takes it (27 Dec)
                print(f"the keychain is restarting to make room ({why}); still waiting")
            elif state in ("failed", "refused"):   # turned down (409: in use, 26 Dec): said, and no retry
                code = r.get("code") or 0
                print(f"the keychain {state} it{f' ({code})' if code else ''}: {why}")
                return 1
    print("timed out waiting; see --status")
    return 1


def screens_after(screens: str) -> int:
    """23 Dec: an update shows a screenshot of the screen it changed:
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
