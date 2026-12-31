#!/usr/bin/env python3
"""What each app keeps once it's closed (31 Dec): opens and closes every app on Puffs and has it note its memory after each,
twice, so what is kept on purpose (first time only) can be told from what grows. No sound, no speaker, nothing saved.
Stops at once when someone uses Puffs. Read the "mem", "psram map" and "psram who" lines of battery.log after it.
Usage: tools/app_memory.py [--rounds 2] [--host <address>]"""
import argparse, subprocess, sys, time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import puffs_host  # noqa: E402  (the saved address first)
APPS = ["now", "chat", "gallery", "settings", "pals", "picker", "guide", "force", "haptics", "alerts", "music", "apps"]


def main():
    a = argparse.ArgumentParser()
    a.add_argument("--rounds", type=int, default=2)
    a.add_argument("--host")
    a = a.parse_args()
    a.host = a.host or puffs_host.keychain_host()

    def show(cmd, wait):
        r = subprocess.run([sys.executable, str(HERE / "show_one.py"), cmd, "--host", a.host]).returncode
        if r:
            sys.exit(f"stopped at {cmd!r}: {r}")
        time.sleep(wait)

    def rest(n):   # the only fair comparison: home, nothing open, 30 s still
        show("awake", 1)
        show("home", 30)
        show(f"mem rest{n}", 1)

    rest(0)
    for n in range(1, a.rounds + 1):
        for app in APPS:
            show("awake", 1)   # (the screen rests by itself meanwhile, and a dark one draws nothing)
            show(app, 3)
            show("home", 3)
            show(f"mem {app}{n}", 1)
        rest(n)
    print("done")


if __name__ == "__main__":
    main()
