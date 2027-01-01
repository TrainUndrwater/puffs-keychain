#!/usr/bin/env python3
"""No install and no bridge restart during a talk (31 Dec: a restart cut one).

The bridge knows its open talks (/health "talk"). refusal() is asked right before Puffs is given a build (puffs_ota.py) and
right before the bridge is stopped (puffs_install.py restart), in the same process, never earlier. Not known counts as a talk.
A talk that hangs: --hung-talk, by hand."""
from __future__ import annotations

import json
import sys
import urllib.request

QUIET_S = 30
HEALTH = "http://127.0.0.1:8765/health"


def health(timeout: float = 5) -> dict | None:
    try:
        with urllib.request.urlopen(HEALTH, timeout=timeout) as r:
            return json.loads(r.read())
    except (OSError, ValueError):
        return None


def refusal(h: dict | None, hung: bool = False) -> str | None:
    """Why it has to wait, or None."""
    if hung:
        return None
    if not h:
        return "the bridge doesn't answer, so whether a talk is running isn't known"
    if "talk" not in h:
        return "this bridge can't say whether a talk is running"
    t = h["talk"]
    if t is None:           # live voice is off
        return None
    if t.get("open"):
        return "a talk is running"
    ended = t.get("ended_s")
    if ended is not None and ended < QUIET_S:
        return f"a talk ended {ended:.0f} s ago (wait for {QUIET_S})"
    return None



def in_log(lines) -> tuple[str, str]:
    """(when the newest real talk began, when one last ended) in Puffs' own log of a day, "HH:MM:SS" each, "" none: beside the
    bridge's word. Only "live chime:" is a talk's start: the talk's screen is drawn for made-up ones too, which never end."""
    began = ended = ""
    for line in lines:
        if "live chime:" in line:
            began = line[11:19]
        if "live end:" in line or "live stop:" in line:
            ended = line[11:19]
    return began, ended

if __name__ == "__main__":
    why = refusal(health())
    print(why or "no talk")
    sys.exit(3 if why else 0)
