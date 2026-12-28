"""What the Mac app's panel shows beyond the switches (26 Dec; mockup OK'd 2:45 PM).

warnings() goes with every /health, so the menu bar dot can say that something needs a person. It only looks at what
the bridge already holds: no network, no files. panel() is asked for only while the panel is open (/health?panel=1).
"""
from __future__ import annotations

import datetime as dt
import re
import threading
import time
from pathlib import Path

import puffs_llm
import puffs_ota_relay
import puffs_sync
import puffs_vnotes

SWITCHES = ("live_voice", "voice_personal", "voice_private", "voice_cameras", "gpt_pictures")
MISSES = 2          # mail checks in a row (15 min apart) or tries at a note before a person hears of it
NAMES = {"claude": "Anthropic", "openai": "OpenAI"}

_lock = threading.Lock()
_mail: dict = {}      # account -> {"since": its first failed check, "last": the newest one, "n": how many}
_since: dict = {}     # a warning's key -> when it was first seen
_cache: dict = {}     # what was read from a file -> (the file's stamp, the answer)


def consents(cfg: dict) -> dict:
    """What this running bridge may give OpenAI. config.json can already say something else (a restart is due)."""
    return {k: cfg.get(k) is True for k in SWITCHES}


def _mail_down(watcher) -> list[tuple[str, float]]:
    """(account, since) for each mailbox that couldn't be read MISSES checks in a row: one miss is only the Wi-Fi."""
    state = getattr(watcher, "state", None) or {}
    at = state.get("last_check") or 0
    bad = {n.split(":")[0] for n in state.get("notes") or [] if "couldn't read mail" in n}
    for name in set(_mail) - bad:
        del _mail[name]
    for name in bad:
        m = _mail.setdefault(name, {"since": at, "last": 0, "n": 0})
        if at != m["last"]:
            m["last"], m["n"] = at, m["n"] + 1
    return [(name, m["since"]) for name, m in sorted(_mail.items()) if m["n"] >= MISSES]


def warnings(cfg: dict, watcher=None, cameras=None, month: dict | None = None) -> list[dict]:
    """What needs a person: [{"key", "title", "sub", "since"}]. Never an address, a subject or a note's words."""
    out = []
    with _lock:
        for name, since in _mail_down(watcher):
            out.append({"key": f"mail:{name}", "title": f"Puffs can't read {name[:1].upper() + name[1:]} mail",
                        "sub": "The sign-in may have expired.", "since": since})
        if getattr(cameras, "signin_told", False):
            out.append({"key": "cameras", "title": "The camera sign-in expired",
                        "sub": "No camera alerts until it's renewed.", "since": 0})
        failed = sum(1 for n in puffs_vnotes.FAILED.values() if n >= MISSES)
        if failed:
            out.append({"key": "vnotes", "title": f"{failed} couldn't be written up", "sub": "", "since": 0})
        who = "openai" if cfg.get("provider") == "gpt" or cfg.get("brain") == "openai" else "claude"
        spent, limit = (month or {}).get(who) or (0, 0)
        if limit and spent >= limit:
            out.append({"key": "limit", "title": f"This month's {NAMES[who]} limit is used up",
                        "sub": f"Puffs can't use {NAMES[who]} until next month or a higher limit.", "since": 0})
        keys = {w["key"] for w in out}
        for k in set(_since) - keys:
            del _since[k]
        for w in out:
            w["since"] = round(_since.setdefault(w["key"], w["since"] or time.time()))
    return out


def _cached(key: str, path: Path, read):
    """read() again only when the file, or the folder's list of files, changed."""
    try:
        st = path.stat()
        stamp = (st.st_mtime_ns, st.st_size)
        if _cache.get(key, (None,))[0] != stamp:
            _cache[key] = (stamp, read())
        return _cache[key][1]
    except OSError:
        return None


TICK = re.compile(r"^(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d) \S+ tick (\d+)% \d+mV usb (\d) chg (\d)", re.M)
BOOT = re.compile(r" boot \(.*?\) build (\S+)")


def _device(path: Path) -> dict | None:
    text = path.read_text(encoding="utf-8", errors="replace")
    ticks, boots = TICK.findall(text), BOOT.findall(text)
    if not ticks:
        return None
    at, pct, usb, chg = ticks[-1]
    return {"battery": int(pct), "charging": chg == "1", "usb": usb == "1",
            "at": round(dt.datetime.strptime(at, "%Y-%m-%d %H:%M:%S").timestamp()), "build": boots[-1] if boots else ""}


def device() -> dict | None:
    """Puffs' battery and build, from the log lines it sends by itself (up to about 5 minutes old)."""
    return _cached("device", puffs_sync.BATTERY_LOG, lambda: _device(puffs_sync.BATTERY_LOG))


def voice_notes(cfg: dict) -> dict:
    folder = puffs_vnotes.folder(cfg)
    def last():
        got = puffs_vnotes.newest(cfg, 5)
        return round(got[0]["when"].timestamp() + got[0]["secs"]) if got else 0
    return {"last": _cached("notes", folder, last) or 0, "waiting": puffs_vnotes.on_puffs,
            "failed": sum(1 for n in puffs_vnotes.FAILED.values() if n >= MISSES),
            "folder": str(folder) if folder.is_dir() else None}


def last_alert(cameras) -> int:
    """When a camera alert last went to Puffs. 0: none in the recent list."""
    return round(next((r.get("ts", 0) for r in list(getattr(cameras, "recent", None) or []) if not r.get("skipped")), 0))


def panel(cfg: dict, cameras=None) -> dict:
    return {"device": device(), "last_alert": last_alert(cameras), "notes": voice_notes(cfg),
            "staged": puffs_ota_relay.offer() is not None,
            "needs": [k for k in puffs_llm.CONSENT if cfg.get(k) is not True]}
