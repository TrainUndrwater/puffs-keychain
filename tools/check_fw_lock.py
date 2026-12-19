#!/usr/bin/env python3
"""The firmware's third-party components stay the ones in git (audit, 18 Dec 2026).

firmware/dependencies.lock records the exact version and checksum of every component
ESP-IDF downloads (LVGL, the board package, mDNS, esp-sr...). It is tracked in git, and
this check (preflash) fails when a build has changed any of them, so a new version only
ever arrives on purpose: look at the change, then commit the lock.

    python3 tools/check_fw_lock.py            compare the lock with the one in git (HEAD)
"""
from __future__ import annotations

import re
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
LOCK = "firmware/dependencies.lock"


def components(text: str) -> dict[str, tuple[str, str]]:
    """{name: (version, checksum)} from a dependencies.lock (plain reading, no YAML library)."""
    out, name, inside = {}, "", False
    for line in text.splitlines():
        if not line.startswith(" "):
            inside = line.strip() == "dependencies:"
            continue
        if not inside:
            continue
        m = re.match(r"^  (\S[^:]*):\s*$", line)
        if m:
            name = m.group(1)
            out[name] = ("", "")
            continue
        m = re.match(r"^    (version|component_hash):\s*(\S+)", line)
        if m and name:
            v, h = out[name]
            out[name] = (m.group(2), h) if m.group(1) == "version" else (v, m.group(2))
    return out


def differences(old: str, new: str) -> list[str]:
    a, b = components(old), components(new)
    bad = [f"new component: {n} {b[n][0]}" for n in sorted(b) if n not in a]
    bad += [f"gone: {n}" for n in sorted(a) if n not in b]
    bad += [f"{n}: {a[n][0]} -> {b[n][0]}" + ("" if a[n][0] != b[n][0] else " (same version, different checksum)")
            for n in sorted(a) if n in b and a[n] != b[n]]
    return bad


def main() -> int:
    path = REPO / LOCK
    if not path.is_file():
        print(f"check_fw_lock: no {LOCK} (build once, then commit it)")
        return 1
    r = subprocess.run(["git", "-C", str(REPO), "show", f"HEAD:{LOCK}"], capture_output=True, text=True)
    if r.returncode != 0:
        print(f"check_fw_lock: {LOCK} isn't in git; commit it so the components are pinned")
        return 1
    bad = differences(r.stdout, path.read_text())
    if bad:
        print("check_fw_lock: the firmware's components differ from the ones in git:")
        print("\n".join("  " + b for b in bad))
        print(f"If you meant to update them, commit {LOCK}; otherwise: git checkout {LOCK}")
        return 1
    print(f"check_fw_lock: {len(components(path.read_text()))} components match git")
    return 0


if __name__ == "__main__":
    sys.exit(main())
