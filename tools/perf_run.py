#!/usr/bin/env python3
"""Silent, automated frame-rate and memory run on the keychain (perf work, 13 Dec).

Drives a measurement build (firmware built with config/perf-serial.cfg) over the USB cable:
every command is one the keychain also takes at POST /api/show, sent as a "P> <command>" line,
and every result comes back as a "PERF>{...}" line (firmware/main/perf.c). Nothing is played,
no speaker is touched, and no real alert, watch or setting is changed:

- Music: pages and the Speakers sheet are shown by command, never by a tap; only swipes that the
  Music code treats as a page change or a list scroll are sent.
- Alerts: the tap and the swipe-away run on made-up alerts ("alertseed"), and only after the
  keychain confirms the card under the finger is a made-up one.
- Watching and Settings: up/down only (a sideways swipe there deletes a watch or moves a slider).

  perf_run.py run   [--label baseline] [--runs 3]     the whole suite, results under docs/perf/
  perf_run.py soak  [--minutes 15]                    screens cycling, watching for resets
  perf_run.py cmd   "home"                            one command, prints what comes back
  perf_run.py shot  out.png                           the screen as a picture (slow: over USB)
  perf_run.py log   [--seconds 60]                    just keep the serial log

Needs pyserial (the ESP-IDF Python has it). The serial log of everything is kept (--log).
"""
from __future__ import annotations

import argparse
import base64
import glob
import json
import queue
import statistics
import struct
import subprocess
import sys
import threading
import time
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "docs" / "perf"
BAD = ("Guru Meditation", "Backtrace:", "abort() was called", "Rebooting...", "rst:0x", "task_wdt", "stack overflow",
       "CORRUPT HEAP", "assert failed")


class Keychain:
    """The USB serial port: one reader thread keeps the whole log and picks out PERF> lines."""

    def __init__(self, port: str | None, log: Path):
        import serial
        ports = [port] if port else sorted(glob.glob("/dev/cu.usbmodem*"))
        if not ports:
            sys.exit("no keychain on USB (/dev/cu.usbmodem*)")
        s = serial.Serial()
        s.port, s.baudrate, s.timeout = ports[0], 921600, 0.2
        # Opening must not reset the keychain. macOS raises DTR and RTS as the port opens; RTS up
        # with DTR down is the reset. So RTS comes down first (DTR still up), and only then DTR.
        s.rts = False
        s.open()
        s.dtr = False
        self.s = s
        self.notes: "queue.Queue[dict]" = queue.Queue()
        self.rows: dict[int, bytes] = {}
        self.bad: list[str] = []
        self.passed: list[dict] = []   # notes that went by while waiting for another
        self.touched = 0.0             # when this script last sent a touch
        self.boots = 0
        self.log = open(log, "ab", buffering=0)
        self.log.write(f"\n[perf_run: opened {ports[0]} {time.strftime('%Y-%m-%d %H:%M:%S')}]\n".encode())
        self._stop = False
        threading.Thread(target=self._read, daemon=True).start()

    def _read(self):
        buf = b""
        while not self._stop:
            try:
                d = self.s.read(4096)
            except Exception as e:   # unplugged or reset: note it, try again
                self.log.write(f"\n[perf_run: {type(e).__name__} {time.strftime('%H:%M:%S')}]\n".encode())
                time.sleep(0.5)
                continue
            if not d:
                continue
            self.log.write(d)
            buf += d
            while b"\n" in buf:
                line, buf = buf.split(b"\n", 1)
                t = line.decode(errors="replace").strip()
                i = t.find("PERF>")
                if i >= 0:
                    try:
                        n = json.loads(t[i + 5:])
                    except ValueError:
                        continue
                    if n.get("k") == "ready":
                        self.boots += 1
                    self.notes.put(n)
                    continue
                i = t.find("SHOT>")
                if i >= 0:
                    try:
                        y, b64 = t[i + 5:].split(":", 1)
                        self.rows[int(y)] = base64.b64decode(b64)
                    except Exception:
                        pass
                    continue
                if any(b in t for b in BAD):
                    self.bad.append(t[:200])

    def close(self):
        self._stop = True
        time.sleep(0.3)
        self.s.close()

    def drain(self):
        while not self.notes.empty():
            self.notes.get()

    def wait(self, pred, timeout: float) -> dict | None:
        end = time.time() + timeout
        while time.time() < end:
            try:
                n = self.notes.get(timeout=0.1)
            except queue.Empty:
                continue
            if pred(n):
                return n
            self.passed.append(n)
        return None

    def _send(self, c: str):
        if any(w in c for w in ("fpsswipe", "stroke", "awake", "alertdrag")):
            self.touched = time.time()   # our own "touch": not the owner using it
        self.s.write(f"P> {c}\n".encode())

    def cmd(self, c: str, timeout: float = 12) -> bool:
        """One command; True when the keychain says it ran."""
        self._send(c)
        self.s.flush()
        a = self.wait(lambda n: n.get("k") == "ack" and n.get("cmd") == c, timeout)
        return bool(a and a.get("ok"))

    def ask(self, c: str, kind: str, timeout: float = 12) -> dict | None:
        """A command that answers with a note of that kind (heap, state, swap, shot, alertpos)."""
        self.drain()
        self._send(c)
        self.s.flush()
        return self.wait(lambda n: n.get("k") == kind, timeout)

    def metered(self, c: str, span: int = 1500) -> dict | None:
        """The command with every frame timed for span ms; the meter's result."""
        self.drain()
        self._send(f"m{span}:{c}")
        self.s.flush()
        return self.wait(lambda n: n.get("k") == "meter" and n.get("name") == c, span / 1000 + 8)

    def alive(self) -> bool:
        return self.ask("state", "state", 5) is not None


def wait_idle(k: Keychain, minutes: float = 5, give_up_min: float = 30) -> dict:
    """Nobody has touched it for a while and it isn't listening or recording; else wait."""
    end = time.time() + give_up_min * 60
    while True:
        st = k.ask("state", "state", 8)
        if st is None:
            sys.exit("the keychain doesn't answer on USB: is a perf-serial build flashed?")
        # untouched since it started counts as idle too (the count begins at start-up)
        never = st["touch_idle_ms"] >= (st["uptime_s"] - 12) * 1000
        mine = k.touched and abs(st["touch_idle_ms"] / 1000 - (time.time() - k.touched)) < 4   # the last touch was this script's
        busy = (st["touch_idle_ms"] < minutes * 60000 and not never and not mine) or st["talk_busy"] or st["note_active"]
        if not busy:
            return st
        if time.time() > end:
            sys.exit(f"still in use after {give_up_min:.0f} min (last touch {st['touch_idle_ms'] / 1000:.0f} s ago): not interrupting")
        print(f"in use (last touch {st['touch_idle_ms'] / 1000:.0f} s ago, asking {st['talk_busy']}, recording {st['note_active']}): waiting")
        time.sleep(30)


def suite(k: Keychain, quick: bool = False) -> dict:
    res: dict = {"scenarios": {}, "heap": {}, "chatscroll": {}, "skipped": [], "shots": {}}
    sc = res["scenarios"]

    def show(c, settle=1.2):
        ok = k.cmd(c)
        time.sleep(settle)
        return ok

    def m(name, c, span=1500, settle=0.5):
        r = k.metered(c, span)
        if r is None:
            res["skipped"].append(f"{name}: no result")
        else:
            sc[name] = r
        time.sleep(settle)
        return r

    def heap(label):
        h = k.ask(f"heap {label}", "heap", 10)
        if h:
            res["heap"][label] = h

    def awake():
        k.cmd("awake")   # keeps the screen awake and the open screen open (a minute idle sends it home)

    awake()
    show("home", 2.0)
    res["state_before"] = k.ask("state", "state")
    heap("idle")
    res["swap"] = k.ask("swapbench", "swap", 15)

    awake()
    # ---- home
    for d in ("up", "down", "left", "right"):
        show("home")
        m(f"home/swipe-{d}", f"fpsswipe {d}")

    awake()
    # ---- Messages
    show("home")
    m("chat/open", "chat", 2500)
    show("chatseed 10", 1.5)
    heap("chat")
    for v in (0, 1, 2, 3, 4):
        awake()
        k.drain()
        k.s.write(f"P> m4600:chatscroll {v}\n".encode())
        cs = k.wait(lambda n: n.get("k") == "chatscroll" and n.get("variant") == v, 10)
        mt = k.wait(lambda n: n.get("k") == "meter", 6)
        if cs:
            res["chatscroll"][str(v)] = cs
        if mt:
            sc[f"chat/scroll-v{v}"] = mt
        time.sleep(0.5)
    awake()
    # the fades and bubbles on plain black, twice the same picture: the before/after check
    show("chatplain 1", 1.0)
    for name in ("chat-plain-newest", "chat-plain-back"):
        s = k.ask("shot", "shot", 30)
        if s:
            res["shots"][name] = s["crc"]
        show("chatdown", 0.8)   # scrolled back from the newest: the lower fade shows
    show("chatplain 0", 0.5)
    for d in ("down", "left", "right", "up"):   # up last: from the bottom edge it closes the chat
        m(f"chat/swipe-{d}", f"fpsswipe {d}")
    show("chat")
    show("chatseed 0", 0.5)

    awake()
    # ---- app drawer
    for d in ("up", "down", "left", "right"):
        show("apps")
        m(f"apps/swipe-{d}", f"fpsswipe {d}")

    awake()
    # ---- Settings and Watching: up/down only (sideways moves a slider / deletes a watch)
    show("home")
    m("settings/open", "settings", 2000)
    for d in ("up", "down"):
        m(f"settings/swipe-{d}", f"fpsswipe {d}")
    show("home")
    m("watching/open", "watching", 2000)
    for d in ("up", "down"):
        m(f"watching/swipe-{d}", f"fpsswipe {d}")

    awake()
    # ---- Pals
    show("home")
    m("pals/open", "pals", 3000, settle=2.0)
    heap("pals")
    for d in ("left", "right", "up", "down"):
        if d in ("up", "down"):
            show("pals", 2.0)
        m(f"pals/swipe-{d}", f"fpsswipe {d}")

    awake()
    # ---- Music: pages and the Speakers sheet by command, swipes only where they page or scroll
    show("home")
    m("music/open", "music", 3000, settle=3.0)
    heap("music")
    if k.cmd("musicpage 0"):
        time.sleep(1.0)
        m("music/now-idle", "wait", 2000)
        for p, nm in ((1, "controls"), (2, "recent"), (0, "now")):   # Speakers is the room chip's sheet (27 Dec)
            m(f"music/page-to-{nm}", f"musicpage {p}", 1500, settle=1.0)
        m("music/swipe-left", "fpsswipe left")      # Now playing -> Controls, finger-dragged
        m("music/swipe-right", "fpsswipe right")    # and back
        awake()
        show("musicpage 2", 2.5)
        m("music/recent-up", "fpsswipe up")
        m("music/recent-down", "fpsswipe down")
        show("musicpage 0", 1.5)
        m("music/speakers-open", "musicsheet 1", 1500, settle=1.0)
        m("music/speakers-up", "fpsswipe up")
        m("music/speakers-down", "fpsswipe down")
        show("musicsheet 0", 1.0)
        show("music", 2.0)                          # (a swipe at a list's end may have slid Music away)
        show("musicpage 1", 1.5)
        m("music/vol-open", "musicsheet 1", 1500, settle=1.0)
        m("music/vol-scroll", "stroke 233 380 233 160 220")   # straight up: a scroll, never a volume
        m("music/vol-close", "musicsheet 0", 1500, settle=1.0)
        show("musicpage 0", 1.0)
    else:
        res["skipped"].append("music pages: Music did not open")

    # ---- Alerts, on made-up alerts only
    def seeded():
        show("home", 0.8)
        show("alertseed 4", 1.2)
        show("alerts", 1.8)
        p = k.ask("alertpos", "alertpos", 8)
        return p if p and p.get("card") and p.get("perf") else None

    awake()
    show("home")
    show("alertseed 4", 1.2)
    m("alerts/open", "alerts", 2500)
    heap("alerts")
    m("alerts/drag", "alertdrag", 4600)
    for d in ("up", "down"):
        if seeded():
            m(f"alerts/scroll-{d}", f"fpsswipe {d}")
    p = seeded()
    if p:
        cy = (p["y1"] + p["y2"]) // 2
        m("alerts/swipe-away", f"stroke {p['x1'] + 70} {cy} {min(p['x1'] + 370, 440)} {cy} 180", 2000)
    else:
        res["skipped"].append("alerts/swipe-away: no made-up card under the finger")
    p = seeded()
    if p:
        cx, cy = (p["x1"] + p["x2"]) // 2, (p["y1"] + p["y2"]) // 2
        m("alerts/tap-to-chat", f"stroke {cx} {cy} {cx} {cy} 60", 3000, settle=1.0)
        heap("alert-in-chat")
    else:
        res["skipped"].append("alerts/tap-to-chat: no made-up card under the finger")
    show("home")
    show("alertseed 0", 1.0)

    show("home", 2.0)
    heap("end")
    res["state_after"] = k.ask("state", "state")
    res["bad_lines"] = list(k.bad)
    res["reboots"] = k.boots
    return res


COLS = ("frames", "fps", "ravg", "rmax", "r33", "r50", "g33", "g50", "gmax", "first_ms", "cmd_ms", "flush")


def summarise(runs: list[dict]) -> dict:
    """Per scenario, the median of each number over the runs."""
    out: dict = {"scenarios": {}, "heap": {}, "chatscroll": {}}
    for name in sorted({n for r in runs for n in r["scenarios"]}):
        rows = [r["scenarios"][name] for r in runs if name in r["scenarios"]]
        out["scenarios"][name] = {c: round(statistics.median(x[c] for x in rows), 1) for c in COLS}
        out["scenarios"][name]["int_min"] = min(x["int_min"] for x in rows)
        out["scenarios"][name]["runs"] = len(rows)
    for label in sorted({n for r in runs for n in r["heap"]}):
        rows = [r["heap"][label] for r in runs if label in r["heap"]]
        out["heap"][label] = {c: int(statistics.median(x[c] for x in rows)) for c in
                              ("int_free", "int_largest", "ps_free", "ps_largest")}
        out["heap"][label]["int_low"] = min(x["int_low"] for x in rows)
        out["heap"][label]["ps_low"] = min(x["ps_low"] for x in rows)
    for v in sorted({n for r in runs for n in r["chatscroll"]}):
        rows = [r["chatscroll"][v] for r in runs if v in r["chatscroll"]]
        out["chatscroll"][v] = {c: round(statistics.median(x[c] for x in rows), 1) for c in
                                ("fps", "ravg", "rmax", "flushes", "wait", "flush", "rows", "scroll_px")}
    return out


def markdown(label: str, commit: str, runs: list[dict], s: dict) -> str:
    L = [f"# Perf run: {label} ({commit})", "",
         f"{len(runs)} runs, {time.strftime('%d %b %Y %H:%M')}. Medians over the runs; RAM lows are the lowest seen.", "",
         "fps: frames a second while it moved (first frame to last). render: time LVGL took to draw a frame. "
         "gap: time between two frames. first: from the command to the first frame of it. cmd: how long the command "
         "held the display (building the screen).", "",
         "| Scenario | frames | fps | render avg ms | render max ms | renders >33 / >50 | gaps >33 / >50 | longest gap ms | first ms | cmd ms | flush ms |",
         "|---|---|---|---|---|---|---|---|---|---|---|"]
    for n, r in s["scenarios"].items():
        L.append(f"| {n} | {r['frames']:.0f} | {r['fps']} | {r['ravg']} | {r['rmax']} | {r['r33']:.0f} / {r['r50']:.0f} | "
                 f"{r['g33']:.0f} / {r['g50']:.0f} | {r['gmax']} | {r['first_ms']:.0f} | {r['cmd_ms']:.0f} | {r['flush']} |")
    L += ["", "## Chat scroll, one thing hidden at a time", "",
          "0 as it is, 1 nothing but black, 2 no backdrop picture, 3 no edge fades, 4 no bubbles.", "",
          "| Variant | fps | render avg ms | render max ms | flushes/frame | panel wait ms | flush ms | rows | scroll px |", "|---|---|---|---|---|---|---|---|---|"]
    for v, r in s["chatscroll"].items():
        L.append(f"| {v} | {r['fps']} | {r['ravg']} | {r['rmax']} | {r['flushes']} | {r['wait']} | {r['flush']} | {r['rows']:.0f} | {r['scroll_px']:.0f} |")
    L += ["", "## Memory (KB)", "", "| When | internal free | internal lowest since boot | internal largest | PSRAM free | PSRAM lowest | PSRAM largest |", "|---|---|---|---|---|---|---|"]
    for n, h in s["heap"].items():
        L.append(f"| {n} | {h['int_free'] // 1024} | {h['int_low'] // 1024} | {h['int_largest'] // 1024} | {h['ps_free'] // 1024} | {h['ps_low'] // 1024} | {h['ps_largest'] // 1024} |")
    lows = [r["int_min"] for r in s["scenarios"].values() if r["int_min"]]
    if lows:
        L += ["", f"Least internal RAM free at a frame's end during any scenario: {min(lows) // 1024} KB."]
    sw = next((r.get("swap") for r in runs if r.get("swap")), None)
    if sw and "us_per_strip" in sw:
        L += ["", f"Byte swap per flush (measured, nothing changed): {sw['us_per_strip']:.0f} us for a {sw['lines']}-line strip, "
                  f"{sw['ms_per_full_frame']:.2f} ms for a whole screen."]
    shots = [r.get("shots", {}) for r in runs]
    if any(shots):
        L += ["", "## Screen checksums (chat on plain black)", ""]
        for name in sorted({n for x in shots for n in x}):
            L.append(f"- {name}: {', '.join(x.get(name, '-') for x in shots)}")
    bad = [b for r in runs for b in r.get("bad_lines", [])]
    L += ["", "## Health", "", f"- restarts seen during the runs: {sum(r.get('reboots', 0) for r in runs)}",
          f"- panic / watchdog lines in the serial log: {len(bad)}" + ("".join(f"\n  - `{b}`" for b in bad[:10]) if bad else "")]
    sk = sorted({x for r in runs for x in r.get("skipped", [])})
    if sk:
        L += ["- not measured: " + "; ".join(sk)]
    return "\n".join(L) + "\n"


def git_commit() -> str:
    c = subprocess.run(["git", "-C", str(ROOT), "rev-parse", "--short", "HEAD"], capture_output=True, text=True).stdout.strip()
    dirty = subprocess.run(["git", "-C", str(ROOT), "status", "--porcelain", "--untracked-files=no"], capture_output=True, text=True).stdout.strip()
    return c + ("-dirty" if dirty else "")


def soak(k: Keychain, minutes: float) -> dict:
    """Screens cycling with safe swipes; every minute the heap. Stops at a restart or a panic line."""
    end = time.time() + minutes * 60
    marks, cycles = [], 0
    boots0 = k.boots
    steps = [("home", None), ("chat", "fpsswipe down"), ("apps", "fpsswipe down"), ("settings", "fpsswipe up"),
             ("music", "fpsswipe left"), ("pals", "fpsswipe left"), ("watching", "fpsswipe up"), ("alerts", "fpsswipe up")]
    nxt = 0
    while time.time() < end:
        for scr, sw in steps:
            if not k.cmd(scr):
                if not k.alive():
                    return {"ok": False, "why": f"stopped answering at {scr}", "marks": marks, "cycles": cycles, "bad": k.bad}
            time.sleep(1.5)
            if sw:
                k.cmd(sw)
                time.sleep(1.5)
            if k.boots > boots0 or k.bad:
                return {"ok": False, "why": "restart or panic line", "marks": marks, "cycles": cycles, "bad": k.bad}
        cycles += 1
        if time.time() > nxt:
            nxt = time.time() + 60
            h = k.ask(f"heap soak{len(marks)}", "heap", 10)
            if h:
                marks.append({c: h[c] for c in ("int_free", "int_low", "int_largest", "ps_free", "ps_low")} | {"stack_left": h.get("stack_left", {})})
                print(f"soak {len(marks)}: internal free {h['int_free'] // 1024} KB, lowest {h['int_low'] // 1024} KB, PSRAM {h['ps_free'] // 1024} KB")
    k.cmd("home")
    return {"ok": True, "marks": marks, "cycles": cycles, "bad": k.bad, "minutes": minutes}


def save_png(rows: dict[int, bytes], out: Path, w: int = 466, h: int = 466):
    raw = bytearray()
    for y in range(h):
        raw.append(0)
        line = rows.get(y, bytes(w * 2))
        for x in range(w):
            p = line[2 * x] | (line[2 * x + 1] << 8)
            r5, g6, b5 = p >> 11, (p >> 5) & 63, p & 31
            raw += bytes(((r5 << 3) | (r5 >> 2), (g6 << 2) | (g6 >> 4), (b5 << 3) | (b5 >> 2)))

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    out.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                    + chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b""))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("what", choices=["run", "soak", "cmd", "seq", "shot", "log"])
    ap.add_argument("arg", nargs="?")
    ap.add_argument("--port")
    ap.add_argument("--log", default=str(OUT / "serial.log"), help="the whole serial log is appended here")
    ap.add_argument("--label", default="run")
    ap.add_argument("--runs", type=int, default=3)
    ap.add_argument("--minutes", type=float, default=15)
    ap.add_argument("--seconds", type=float, default=60)
    ap.add_argument("--no-idle-wait", action="store_true", help="don't wait for 5 untouched minutes first")
    a = ap.parse_args()
    OUT.mkdir(parents=True, exist_ok=True)
    k = Keychain(a.port, Path(a.log))
    try:
        if a.what == "log":
            time.sleep(a.seconds)
            print(f"restarts {k.boots}, panic lines {len(k.bad)}")
            for b in k.bad[:20]:
                print("  ", b)
        elif a.what == "cmd":
            k.drain()
            if a.arg == "recording?":   # for the flash script: exit 1 while a note or an always-on segment is being written
                st = k.ask("state", "state", 8)
                if st is None:
                    sys.exit(2)
                print(json.dumps(st))
                sys.exit(1 if st.get("note_active") or st.get("amb_active") or st.get("talk_busy") else 0)
            print("ok" if k.cmd(a.arg or "state") else "refused or no answer")
            time.sleep(a.seconds if a.seconds != 60 else 2.5)
            while not k.notes.empty():
                k.passed.append(k.notes.get())
            for n in k.passed:
                print(json.dumps(n))
        elif a.what == "seq":   # "cmd; m1500:cmd; sleep 2; ..." in one go (for a profile of one scenario)
            for c in [x.strip() for x in (a.arg or "").split(";") if x.strip()]:
                if c.startswith("sleep "):
                    time.sleep(float(c[6:]))
                elif c[0] == "m" and ":" in c and c[1:c.index(":")].isdigit():
                    print(json.dumps(k.metered(c[c.index(":") + 1:], int(c[1:c.index(":")]))))
                else:
                    print(c, "ok" if k.cmd(c) else "refused or no answer")
        elif a.what == "shot":
            # a log line printed in the middle of a row spoils it: ask again (same checksum = same
            # picture) and keep the whole rows of every try
            good, crc, s = {}, None, None
            for _ in range(6):
                k.rows.clear()
                s = k.ask("shotdump", "shot", 180)
                if not s:
                    continue
                if crc != s["crc"]:
                    good, crc = {}, s["crc"]
                good.update({y: r for y, r in k.rows.items() if len(r) == 2 * s["w"]})
                if len(good) >= s["h"]:
                    break
            if not s or len(good) < s["h"]:
                sys.exit(f"screenshot incomplete ({len(good)} rows)")
            out = Path(a.arg or "shot.png")
            save_png(good, out, s["w"], s["h"])
            out.with_suffix(".rgb565").write_bytes(b"".join(good[y] for y in range(s["h"])))   # the exact pixels, to compare
            print(f"saved {out} crc {s['crc']}")
        elif a.what == "soak":
            if not a.no_idle_wait:
                wait_idle(k)
            r = soak(k, a.minutes)
            f = OUT / f"{git_commit()}-{a.label}-soak.json"
            f.write_text(json.dumps(r, indent=1))
            print(("soak passed" if r["ok"] else f"SOAK FAILED: {r.get('why')}") + f" ({r['cycles']} cycles) -> {f}")
            sys.exit(0 if r["ok"] else 1)
        else:
            commit, runs = git_commit(), []
            for i in range(a.runs):
                if not a.no_idle_wait:
                    wait_idle(k)
                print(f"run {i + 1} of {a.runs}")
                r = suite(k)
                runs.append(r)
                (OUT / f"{commit}-{a.label}-run{i + 1}.json").write_text(json.dumps(r, indent=1))
                if r["reboots"] or r["bad_lines"]:
                    print(f"  restarts {r['reboots']}, panic lines {len(r['bad_lines'])}")
            s = summarise(runs)
            (OUT / f"{commit}-{a.label}.json").write_text(json.dumps({"label": a.label, "commit": commit, "summary": s}, indent=1))
            (OUT / f"{commit}-{a.label}.md").write_text(markdown(a.label, commit, runs, s))
            print(f"wrote {OUT / (commit + '-' + a.label + '.md')}")
    finally:
        k.close()


if __name__ == "__main__":
    main()
