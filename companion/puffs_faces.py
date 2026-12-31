"""The face settings file (~/.config/puffs/face-profiles.txt) as Puffs gets it. 28 Dec: the bridge sent its first 2000
bytes, long comments pushed Fishy Otter's line past them, and he was drawn shrunk and slow with nothing said. Comments
now stay on the Mac, and a file still too long is an error: nothing is sent, and Puffs keeps the copy it has.
Shared by the bridge (/face/profiles) and tools/puffs_add_face.py. No imports beyond the standard library."""
from __future__ import annotations

import hashlib
import re
from pathlib import Path

LIMIT = 2000   # voicechat.c reads 2047 bytes of its copy


def lean(text: str) -> bytes:
    """The settings alone: comments (whole lines and line ends) and blank lines dropped."""
    lines = (l.split("#", 1)[0].strip() for l in text.splitlines())
    return "".join(l + "\n" for l in lines if l).encode()


def to_send(path: Path) -> tuple[str, bytes, str]:
    """(stamp, bytes, error). No file, or an error: stamp "" and no bytes, so Puffs isn't offered anything."""
    try:
        data = lean(path.read_text(encoding="utf-8"))
    except FileNotFoundError:
        return "", b"", ""
    except (OSError, UnicodeDecodeError) as e:
        return "", b"", f"face settings: {path.name} can't be read ({type(e).__name__}); Puffs keeps the ones it has"
    if len(data) > LIMIT:
        return "", b"", (f"face settings: {path.name} is {len(data)} bytes without its comments, over the {LIMIT} Puffs "
                         "takes: NOT sent, Puffs keeps the ones it has. Take out faces that are gone")
    return (hashlib.sha256(data).hexdigest()[:12], data, "") if data else ("", b"", "")


def has_line(data: bytes, name: str) -> bool:
    return any(l.split(None, 1)[0] == name for l in data.decode().splitlines() if l.strip())


LOOPS = 2        # whole settled loops a face must play in time (after its first, which starts slowly)
SLOW = 1.03      # a loop may run this much over the art's own (the log's loops are within 1 % when nothing is late)


def drawn(log: str, name: str, since: str = "") -> dict:
    """How Puffs last drew the face, from its log since `since` ("YYYY-MM-DD HH:MM:SS"). "ok": None (not enough in the
    log yet), True, or False with "why"; "scale", "auto", and "loops": [{ms, target, frames, fps, late}], first one
    first. 28 Dec: done means measured at the art's own speed."""
    r: dict = {"ok": None, "why": f"{name}: not shown on home yet", "scale": None, "auto": None, "loops": []}
    mine = False
    for l in log.splitlines():
        if l[:19] < since:
            continue
        if m := re.search(rf" face {re.escape(name)}: art .*shown at (\d+)% (.*)", l):
            r.update(scale=int(m.group(1)), auto="(automatic)" in m.group(2), loops=[])
        elif m := re.search(r" pal: (\S+) idle loop (\d+) ms \(target (\d+)\), (\d+) frames", l):
            mine = m.group(1) == name and r["scale"] is not None
            if mine:
                ms, target, n = (int(m.group(k)) for k in (2, 3, 4))
                r["loops"].append({"ms": ms, "target": target, "frames": n, "fps": round(n * 1000 / ms, 1), "late": None})
        elif mine and (m := re.search(r" pal: ms avg/max .*?; (\d+) late", l)):
            r["loops"][-1]["late"], mine = int(m.group(1)), False
    if r["scale"] is None:
        return r
    if r["auto"]:
        return r | {"ok": False, "why": f"{name}: drawn with NO settings (automatic), at {r['scale']}%: its line didn't reach Puffs"}
    if r["scale"] != 100:
        return r | {"ok": False, "why": f"{name}: scaled to {r['scale']}% in every frame (slow): make the art that size instead"}
    if len(r["loops"]) < 1 + LOOPS:
        return r | {"why": f"{name}: {len(r['loops'])} loops in the log, {1 + LOOPS} needed"}
    last = r["loops"][-LOOPS:]
    own = last[0]["frames"] * 1000 / last[0]["target"]
    fps = ", ".join(f"{x['fps']:.1f}" for x in last)
    if any(x["ms"] > x["target"] * SLOW for x in last):
        return r | {"ok": False, "why": f"{name}: TOO SLOW: {fps} fps, made for {own:.1f}"}
    return r | {"ok": True, "why": f"{name}: {fps} fps (made for {own:.1f}), at its own size, with its settings"}
