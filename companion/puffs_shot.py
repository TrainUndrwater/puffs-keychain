"""A screenshot of the keychain, asked for on this Mac (owner, 23 Dec 10:57 AM: "Do you have the ability to
look at the screen yourself"). The Mac can't open a connection to the keychain, so it works like a staged
build: tools/puffs_screen.py --via-bridge arms a request here (POST /api/shot, signed, this Mac only), the
keychain's next /status check-in carries {"shot": id}, and it sends its screen back as POST /shot/part, a
strip of RGB565 rows at a time (firmware/main/sync.c shot_task). The picture is saved as a PNG under
SCREENS_DIR. Only when asked; an unanswered ask lapses after WANT_S."""
import struct
import time
import zlib
from pathlib import Path

WANT_S = 120
WANT_DRAWTEST_S = 300   # the drawing test: its GIF fetched, its frames made, then the picture
SCREENS_DIR = Path("~/.cache/puffs/screens").expanduser()   # inside the bridge's sandbox (bridge.sb CACHE); the repo is outside it
MAX_SIDE = 480

_want: dict = {}    # {"id", "at"}
_parts: dict = {}   # y -> bytes, for _want's id
_done: dict = {}    # {"id", "path"}


# the screens Puffs may open for a picture (firmware/main/sync.c SHOT_SCREENS); "" = as it is now
SCREENS = ("home", "pals", "gallery", "music", "chat", "settings", "apps", "alerts", "guide", "watching",
           "notes",      # voice notes' list: never a note's own page (it shows someone's words)
           "drawtest")   # drawtest: the sample GIF made into an animated drawing, shot full screen (no paid request)


def quiet_hours(now: float | None = None) -> bool:
    """9:30 PM to 7 AM: Puffs isn't woken for a picture."""
    t = time.localtime(now if now is not None else time.time())
    m = t.tm_hour * 60 + t.tm_min
    return m >= 21 * 60 + 30 or m < 7 * 60


def arm(screen: str = "") -> int:
    """Ask for a picture (of a screen: Puffs wakes and opens it). 0: refused (an unknown screen, or night)."""
    if screen and (screen not in SCREENS or quiet_hours()):
        return 0
    _parts.clear()
    _want.update(id=int(time.time()), at=time.time(), screen=screen,
                 life=WANT_DRAWTEST_S if screen == "drawtest" else WANT_S)
    return _want["id"]


def screen() -> str:
    return _want.get("screen", "") if wanted() else ""


def offer() -> tuple[int | None, str]:
    """What one /status check-in carries: the asked-for id and screen, ONCE. Later check-ins don't carry it again,
    so a keychain that crashes taking it
    Isn't asked again; its strips are still taken while the ask is fresh."""
    sid = wanted()
    if not sid or _want.get("offered"):
        return None, ""
    _want["offered"] = True
    return sid, _want.get("screen", "")


def wanted() -> int | None:
    """What /status carries: the asked-for id while fresh."""
    if _want and time.time() - _want["at"] > _want.get("life", WANT_S):
        _want.clear()
        _parts.clear()
    return _want.get("id")


def status() -> dict:
    return {"want": wanted(), "done": dict(_done) or None}


def png(raw: bytes, w: int, h: int, stride: int) -> bytes:
    rows = bytearray()
    for y in range(h):
        rows.append(0)
        line = raw[y * stride:y * stride + w * 2]
        for x in range(w):
            p = line[2 * x] | (line[2 * x + 1] << 8)
            r5, g6, b5 = p >> 11, (p >> 5) & 63, p & 31
            rows += bytes(((r5 << 3) | (r5 >> 2), (g6 << 2) | (g6 >> 4), (b5 << 3) | (b5 >> 2)))

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(bytes(rows), 6)) + chunk(b"IEND", b""))


def part(query: dict, body: bytes, out_dir: Path | None = None) -> tuple[int, str]:
    """One strip from the keychain. The last one saves the PNG."""
    try:
        sid, y, rows, w, h, stride = (int(query[k][0]) for k in ("id", "y", "rows", "w", "h", "stride"))
    except (KeyError, ValueError, IndexError):
        return 400, "bad strip"
    if not _want or sid != _want.get("id"):
        return 409, "not asked for"
    if not (0 < w <= MAX_SIDE and 0 < h <= MAX_SIDE and w * 2 <= stride <= 4 * w and 0 <= y < h
            and 0 < rows <= h - y and len(body) == stride * rows):
        return 400, "bad strip"
    _parts[y] = body
    if y + rows < h:
        return 200, "ok"
    raw, at = bytearray(), 0
    for py in sorted(_parts):
        if py != at:
            break
        raw += _parts[py]
        at += len(_parts[py]) // stride
    _want.clear()
    _parts.clear()
    if at != h:
        return 409, "strips missing"
    d = out_dir or SCREENS_DIR
    path = d / time.strftime("puffs-%Y%m%d-%H%M%S.png")
    try:
        d.mkdir(parents=True, exist_ok=True)
        path.write_bytes(png(bytes(raw), w, h, stride))
    except OSError as e:
        return 500, f"not saved ({type(e).__name__})"
    _done.update(id=sid, path=str(path))
    return 200, "saved"
