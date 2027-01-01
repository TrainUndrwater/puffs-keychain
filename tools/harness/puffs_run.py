"""The silent run on Puffs itself. It uses the pass that is already built into Puffs (firmware/main/screen_pass.c):
home, app drawer, Settings, Haptics, Alerts, Messages and Gallery, opened and closed by made-up swipes, with no sound,
no saves and nothing sent. A real touch stops it. It never runs from 9:30 PM to 7 AM.

This file decides whether now is a good time, keeps an install from starting in the middle (the lock file), and reads
Puffs' log afterwards for PROOF that each screen really opened. A step with no proof is "no proof", never "passed".
"""
import bisect
import datetime as dt
import json
import os
import re
import subprocess
import sys
import time
from pathlib import Path
from zoneinfo import ZoneInfo

import logwatch

LOG = Path("~/Documents/Puffs/Logs/puffs-battery.log").expanduser()
PLACES = (LOG, Path("~/Library/Logs/puffs-battery.log").expanduser(), Path("~/mnt/Logs/puffs-battery.log").expanduser())      # the last: the folder VM
LA = ZoneInfo("America/Los_Angeles")
LOCK = Path("~/Documents/Puffs/Dev/puffs-in-use.lock").expanduser()
ROOT = Path(__file__).resolve().parents[2]
ROUND_S = 142
# what only the real screen writes to the log. "gallery open" by itself is not proof: on 25 Dec it opened nothing.
PROOF = {
    "drawer": ("The app drawer opened", r"^sheet drawer"),
    "settings": ("Settings opened", r"^(?:panel: Settings open|panel settings|sheet settings)"),
    "alerts": ("Alerts opened", r"^alerts pull:"),
    "messages": ("Messages opened", r"^(?:sheet messages|messages sheet)"),
    "gallery": ("An animated Gallery picture moved", ""),      # counted by logwatch.clips: frames really shown
}


def log_lines(one=None, days=7, now=None, places=PLACES):
    """Puffs' log in order, each line once: the daily files (battery-days/) of the last days, today included, and the
    current log, which alone only reaches back about a day. A start still going at the oldest day comes whole. one: only
    that file. None: no log here."""
    if one:
        return in_order([Path(one).read_text(errors="replace").splitlines()])
    now = now or dt.datetime.now(LA)
    for log in places:
        kept = [log.parent / f"battery-days/puffs-battery-{now.date() - dt.timedelta(days=d):%Y-%m-%d}.log" for d in range(days, -1, -1)]
        files = [f for f in (*kept, log) if f.is_file()]
        if files:
            return in_order([text for f in files if (text := _read(f)) is not None], (now.date() - dt.timedelta(days=days - 1)).isoformat())
    return None


def _read(f):
    """A day iCloud has moved off the Mac can't be read from the folder VM: go on without it, and say so."""
    try:
        return f.read_text(errors="replace").splitlines()
    except OSError as e:
        print(f"left out, can't be read now: {f.name} ({e.strerror})")
        return None


def in_order(texts, first=""):
    """Lines that reach the Mac late are filed behind the starts that came after them (29 Dec: a drawing was counted in the
    wrong start, and "opened twice"). Clock less uptime says which start a line belongs to. first: starts over before that day are left out.
    A start's first lines have UTC or no clock ("- +0s", after a power loss): they stay on top of the start they open, so
    the same words from two starts are both kept."""
    heads, rest = [], []                                 # heads: [start, or None: its clock never came; newest start before it; lines]
    for lines in texts:
        got = [(m, ln) for ln in (x.rstrip("\n") for x in lines) if (m := logwatch.LINE.match(ln))]
        i, newest = 0, dt.datetime.min
        while i < len(got):
            m, ln = got[i]
            if m[1] != "-" and not logwatch.BOOT.match(m[3]):
                rest.append((begun(m), int(m[2]), ln))
                newest = max(newest, rest[-1][0])
                i += 1
                continue
            head, own, up = [], None, 0
            while i < len(got) and int(got[i][0][2]) >= up and not (head and logwatch.BOOT.match(got[i][0][3])):
                x = got[i][0]
                if x[1] != "-":
                    if head and (own is None or int(x[2]) > 60 or abs(begun(x) - own).total_seconds() > 60):
                        break
                    own = own or begun(x)
                up = int(x[2])
                head.append((up, got[i][1]))
                i += 1
            after = begun(got[i][0]) if i < len(got) and got[i][0][1] != "-" and not logwatch.BOOT.match(got[i][0][3]) else None
            if own and not (after and (abs(own - after).total_seconds() < 60 or logwatch.utc(own - after))):
                here = own.replace(tzinfo=dt.timezone.utc).astimezone(LA).replace(tzinfo=None)
                after = here if head[0][0] == 0 and here >= newest else own
            heads.append([after, newest, head])
            newest = max(newest, after or newest)
    begins = sorted({s for s, up, _ in rest if up})          # +0s: its clock may still be UTC

    def close(t):
        i = bisect.bisect_left(begins, t)
        return next((b for b in begins[max(0, i - 1):i + 1] if abs(b - t).total_seconds() < 60), None)

    for h in heads:                                      # first lines filed late, away from the rest of their start: still UTC (30 Dec)
        if h[0] and not close(h[0]):
            h[0] = close(h[0] - dt.timedelta(hours=8)) or close(h[0] - dt.timedelta(hours=7)) or h[0]
    starts = {}                                          # start -> {line: uptime}
    for s in sorted(h[0] for h in heads if h[0]):
        if not starts or (s - max(starts)).total_seconds() > 4:
            starts[s] = {}
    known = sorted(starts)

    def of(s):
        """The start a line belongs to: its own clock may be some seconds off, or still UTC."""
        for t in (s, s - dt.timedelta(hours=7), s - dt.timedelta(hours=8)):
            near = min(known, key=lambda k: abs(k - t), default=None)
            if near and abs(near - t).total_seconds() < 60:
                return near
        return None

    lost = {}                                            # (newest start before it, its lines): each once
    for s, newest, head in heads:
        if s:
            starts[of(s)].update({ln: up for up, ln in head})
        else:
            lost[(of(newest) or newest, tuple(ln for _, ln in head))] = None
    alone = None
    for s, up, ln in sorted(rest, key=lambda x: x[0]):   # a start whose first lines never came keeps its own place too
        k = of(s)
        if not k:
            k = alone = alone if alone and (s - alone).total_seconds() < 60 else s
        starts.setdefault(k, {}).setdefault(ln, up)
    where = {ln: n for n, ln in enumerate(ln for lines in texts for ln in (x.rstrip("\n") for x in lines))}
    blocks = [(k, 0, [ln for ln, up in sorted(lines.items(), key=lambda x: (x[1], not x[0].startswith("-") and not logwatch.BOOT.match(logwatch.LINE.match(x[0])[3]), where[x[0]]))])
              for k, lines in starts.items()] + [(k, 1, list(lines)) for k, lines in lost]
    blocks.sort(key=lambda b: b[:2])
    return [ln for _, _, lines in blocks if not first or any(ln[:10] >= first for ln in lines if ln[0] != "-") or all(ln[0] == "-" for ln in lines) for ln in lines]


def begun(m):
    return dt.datetime.strptime(m[1], "%Y-%m-%d %H:%M:%S") - dt.timedelta(seconds=int(m[2]))


def alive(pid):
    try:
        os.kill(int(pid), 0)
        return True
    except ProcessLookupError:
        return False
    except (PermissionError, ValueError, TypeError):
        return True


def lock_held(now=None, path=LOCK):
    """-> who holds Puffs, or None. A dead owner, or one 30 minutes past its end, no longer counts."""
    now = now or dt.datetime.now()
    try:
        text = Path(path).read_text()
    except FileNotFoundError:
        return None
    try:
        d = json.loads(text)
        end = dt.datetime.fromisoformat(d["ends"])
        if end.tzinfo:
            end = end.astimezone().replace(tzinfo=None)
    except (ValueError, KeyError, TypeError):
        pid = re.search(r"\bpid:?\s*(\d+)", text)        # General Firmware writes a plain line: who, start, end, pid
        return None if pid and not alive(pid[1]) else text.split(",")[0].strip()[:60] or "someone (the lock file is empty)"
    if not alive(d.get("pid")) or now > end + dt.timedelta(minutes=30):
        return None
    return d.get("who", "someone")


def why_not(evs, now):
    """-> why Puffs shouldn't be used now, or "" when it may."""
    if (now.hour, now.minute) >= (21, 10) or now.hour < 7:
        return "it's quiet hours"
    ticks = [e for e in evs if e.tick]
    if not ticks or (now - ticks[-1].at).total_seconds() > 300:
        return "Puffs hasn't been heard from in 5 minutes"
    t = ticks[-1].tick
    if not t["usb"]:
        return "Puffs isn't on its charger"
    if ticks[-1].up < 600:
        return "Puffs started less than 10 minutes ago, and has to settle first"
    if t["stage"] in ("listening", "thinking", "speaking", "live", "call"):
        return "Puffs is in use"
    recent = [e for e in evs if (now - e.at).total_seconds() <= 180 and e.boot == ticks[-1].boot]
    why = used(recent, now, 300) if recent else ""
    if why:
        return why + " in the last 3 minutes"
    if any("face upload" in e.text and (now - e.at).total_seconds() <= 600 for e in evs):
        return "faces are being uploaded"
    music = [e for e in evs if e.boot == ticks[-1].boot and re.match(r"panel: Music (?:open|hidden)|pal: .*\(Music closed|pal: \S+ idle loop", e.text)]
    # (28 Dec: "idle loop": home's own face played a whole loop, which it can't under Music. Closed another way, Music
    # logged no close, and stayed "open" for the rest of the day)
    if music and music[-1].text.startswith("panel: Music open"):
        return "Music is open on Puffs"
    return ""


def proof(evs, since):
    """-> {step: {"title", "times"}}, how it ended. evs: logwatch events."""
    evs = [e for e in evs if e.at >= since]
    begin = next((i for i, e in enumerate(evs) if e.text.startswith("st begin")), None)
    if begin is None:
        return {}, "it never started"
    evs, end = evs[begin:], "it hasn't finished"
    for i, e in enumerate(evs):
        if e.text.startswith("st aborted"):
            evs, end = evs[:i + 1], "someone used Puffs, so it stopped"
            break
        if e.text.startswith("boot ("):
            evs, end = evs[:i + 1], "Puffs restarted during the run"
            break
        if e.text.startswith("st end"):
            evs, end = evs[:i + 1], "finished"
            break
    moved = sum(drawing and frames > 0 for drawing, frames, _, _ in logwatch.clips(evs))
    return {k: {"title": t, "times": sum(bool(re.match(p, e.text)) for e in evs) if p else moved} for k, (t, p) in PROOF.items()}, end


SHOTS = Path("~/Documents/Puffs/Dev/harness/shots").expanduser()
SCREEN = {"drawer": "apps", "settings": "settings", "alerts": "alerts", "messages": "chat", "gallery": "gallery"}


def used(evs, now, fresh_s=60):
    """-> why nothing more may be sent to Puffs, or "". Checked before EVERY step that sends it something: on 26 Dec a
    test's replay was on screen when the person picked Puffs up and talked to it. evs: since the silent run ended. The
    log arrives in batches, so an old one can't say that nobody has it."""
    for e in evs:
        if e.tick and not e.tick["usb"]:
            return "Puffs left its charger"
        if (e.tick and int(re.search(r"\btaps (\d+)", e.text)[1])) or re.match(r"buzz: [1-9]", e.text):
            return "someone touched Puffs"
        if re.match(r"vchat: record|live (?:call|kit: calling|offer|stop)|camera player: Add context|st aborted|remote: refused|boot \(", e.text):
            return "someone is using Puffs"
    if not evs or (now - evs[-1].at).total_seconds() > fresh_s:
        return "the log is too old to know whether someone has Puffs"
    return ""


def since_end():
    """What Puffs has logged since the silent run ended."""
    evs, _ = logwatch.parse(log_lines(days=2) or [])
    last = max((i for i, e in enumerate(evs) if e.text.startswith("st end")), default=len(evs) - 1)
    return evs[last:]


def photos(steps, now, folder=SHOTS, call=subprocess.run, look=since_end, clock=dt.datetime.now):
    """A screenshot of each screen that left no proof: opened again by itself, so it shows whether it opens at all.
    The first sign of use ends it: nothing more is sent, not even for the next screen. They can show alerts, messages and drawings, so they stay in this folder on the Mac: only "kept" or "none came" is told."""
    for k, s in steps.items():
        if s["times"]:
            continue
        why = used(look(), clock())
        if why:
            s["shot"] = "not taken: " + why
            return
        folder.mkdir(parents=True, exist_ok=True)
        f = folder / f"{now:%Y-%m-%d-%H%M}-{k}.png"
        try:
            call([sys.executable, str(ROOT / "tools/puffs_screen.py"), str(f), "--via-bridge", "--screen", SCREEN[k]], timeout=150, check=False)
        except subprocess.TimeoutExpired:
            pass
        s["shot"] = "kept" if f.exists() else "none came"


def run(rounds=2):
    now = dt.datetime.now()
    evs, _ = logwatch.parse(log_lines(days=2) or [])
    no = why_not(evs, now) or (lambda w: f"{w} is using Puffs" if w else "")(lock_held())
    if no:
        return {"ran": False, "why": no}
    wait = 300 + rounds * ROUND_S + 200                  # hears of it (2 min), left alone (2 min), the run, the next log push
    lock_s = wait + 150 * len(PROOF)                     # and a screenshot of any screen with no proof
    try:
        if LOCK.exists():                                # only a stale one can be here; kept, not deleted
            LOCK.replace(LOCK.with_suffix(".stale"))
        with open(LOCK, "x") as f:
            json.dump({"who": "bug-finding harness", "started": now.isoformat(timespec="seconds"),
                       "ends": (now + dt.timedelta(seconds=lock_s)).isoformat(timespec="seconds"), "pid": os.getpid()}, f)
    except FileExistsError:
        return {"ran": False, "why": "someone else just started using Puffs"}
    try:
        subprocess.run([sys.executable, str(ROOT / "tools/screen_pass.py"), "arm", "--rounds", str(rounds)], check=True)
        steps, end = {}, ""
        while time.time() < now.timestamp() + wait:
            time.sleep(20)
            evs, _ = logwatch.parse(log_lines(days=2) or [])
            steps, end = proof(evs, now)
            if end not in ("it never started", "it hasn't finished"):
                break
        if end == "finished":
            photos(steps, now)
        return {"ran": bool(steps), "why": "" if end == "finished" else end, "steps": steps, "at": now.strftime("%Y-%m-%d %H:%M")}
    finally:
        LOCK.unlink(missing_ok=True)
