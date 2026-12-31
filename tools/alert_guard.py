"""A test step never hides a real alert (28 Dec: a camera alert came up during a name check, and the check went on).

show_one.py (so tear_pass.sh and every script on it) and puffs_screen.py ask this before each send: did the Mac pass
an alert to Puffs in the last HOLD_S seconds? Then nothing is sent, "home" and "awake" included, and no picture is
taken. HOLD_S covers a camera card's whole time on screen (35 s from the bridge's line to its close, 28 Dec), so no
memory of "the last step" is needed: a step after it finds the alert gone by itself.

Read from the bridge's own log, times only: a camera alert, a watch that hit, mail that needs you. No log, or an alert
that reached Puffs without the Mac (the Mac was asleep): not seen here; Puffs' own owner guard is all there is then.
"""
import datetime, os, re
from pathlib import Path

LOG = Path("~/Library/Logs/puffs-bridge.log")
HOLD_S = 60
TAIL = 65536
_ALERT = re.compile(r"^\[(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d)\] watch: "
                    r"(?:camera alert: |watch hit: |checked: \d+ new, (?:[1-9]\d* need you|0 need you, [1-9]\d* watch hits))")


def last_alert(text):
    """The newest alert's time in the log's text, or None."""
    for line in reversed(text.splitlines()):
        m = _ALERT.match(line)
        if m:
            return datetime.datetime.strptime(m[1], "%Y-%m-%d %H:%M:%S")
    return None


def hold(now=None, log=None):
    """Why nothing may be sent now, or None."""
    try:
        with open((log or LOG).expanduser(), "rb") as f:
            f.seek(max(0, os.fstat(f.fileno()).st_size - TAIL))
            t = last_alert(f.read().decode("utf-8", "replace"))
    except OSError:
        return None
    ago = ((now or datetime.datetime.now()) - t).total_seconds() if t else None
    if ago is None or not -5 <= ago <= HOLD_S:
        return None
    return f"an alert came up at {t:%H:%M:%S}: nothing sent, it stays on Puffs"
