"""The place card (22 Dec: a card about a location; Apple Maps with the drive time from home;
the Mac makes it, with a plain card as fallback).

When Puffs talks about a specific place someone could go to, the brain calls show_place (the Claude talk path, the
GPT call's CallTools, and Puffs' own tools with the Mac off). Here, with the Mac on:

  1. Puffs Maps (maps/puffs_maps.swift, its own little app: MapKit needs to run outside the bridge's sandbox to load
     its tiles) finds the place with MKLocalSearch (or CLGeocoder for a bare address), draws the map twice with
     MKMapSnapshotter (the card's 366 x 150 strip at 2x, and the full screen's 464 square) with the pin and the
     "Apple Maps" credit drawn in, and asks MKDirections for the drive time from home_address (config.json; geocoded
     once, kept in memory only). No key, no download, no Location Services.
  2. The card goes to the keychain as JSON in the usual card frame ('F', the weather card's), with "map": an id. The
     keychain fetches its pictures from GET /place/map?id=<id>&s=card|full (small JPEGs kept in ~/.cache/puffs/places,
     so the chat history keeps its map after the bridge restarts).

Mac off (or Puffs Maps not built, or MapKit can't find it): no map. The keychain's own show_place makes the same card
without the map strip: name, address and chips, no drive time (firmware place_logic.h).

The home address and its coordinates are never logged, sent to the keychain, or written anywhere.
"""
from __future__ import annotations

import collections
import hashlib
import json
import os
import re
import tempfile
import threading
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
MAPS_APP = HERE / "maps" / "bin" / "Puffs Maps.app"   # built by maps/build.sh
CACHE = Path("~/.cache/puffs/places").expanduser()
KEEP = 24                       # maps kept on disk (the chat keeps about this many answers)
# [width, height, scale, canvas] (puffs_maps.swift): the card's strip, 368 x 151 points at 2x in a 736 square (the
# keychain's JPEG decoder takes squares a multiple of 8, and box-filters it to 366 px as it decodes: sharp, and its
# middle 150 rows are all map); the full screen at the player's 464 px
CARD_W, CARD_H = 366, 150
SIZES = [[CARD_W + 2, CARD_H + 1, 2, 736], [464, 464, 1, 464]]
WAIT_S = 9.0                    # MapKit usually answers in 2-3 s
CHIPS = 2
ID_RE = re.compile(r"^p[0-9a-f]{10}$")

DESCRIPTION = (
    "Show a place card in Messages: a map with a pin, the name, the address, the drive time from home and up to two "
    "short chips. Call it whenever your answer is about one specific place someone could go to (a shop, restaurant, "
    "park, venue, landmark, address), with its name and city, and its street address if you know it. Then answer in "
    "one or two short spoken sentences; don't read the address out, it's on the card.")
PROPS = {
    "name": {"type": "string", "description": "The place's name, e.g. 'Eiffel Tower'"},
    "address": {"type": "string", "description": "Street address and city if known, else just the city"},
    "lat": {"type": "number", "description": "Latitude if you know it, else 0"},
    "lon": {"type": "number", "description": "Longitude if you know it, else 0"},
    "hours": {"type": "string", "description": "Opening hours in a few words ('Open till 5 PM'), else empty"},
    "chips": {"type": "array", "items": {"type": "string"}, "description": "0 to 2 very short tags, e.g. 'Lumber', '4.6 stars'"},
}
REQUIRED = ["name", "address", "lat", "lon", "hours", "chips"]
SHOWN = "The place card is on their screen{drive}. Say one or two short sentences about it; don't read out the address."
NOT_FOUND = "Shown as a card without a map (the Mac couldn't find it on the map). Answer in one or two short sentences."
# the push-to-talk prompt's rule (puffs_bridge VOICE_STYLE)
RULE = "When you name a specific place someone could go to, call show_place with its name and city. "

# A street address in a reply, when no tool was called: "4100 Third Avenue South", "400 Cedar St", "85 Main Street"
STREET_RE = re.compile(
    r"\b(\d{1,6}(?:-\d{1,5})?\s+(?:(?:[NSEW]|North|South|East|West|NE|NW|SE|SW)\.?\s+)?"
    r"(?:[A-Z0-9][\w'.-]*\s+){0,4}?"
    r"(?:Street|St|Avenue|Ave|Road|Rd|Boulevard|Blvd|Way|Drive|Dr|Lane|Ln|Place|Pl|Court|Ct|Parkway|Pkwy|Highway|Hwy|"
    r"Terrace|Square|Sq)\b\.?"
    r"(?:\s+(?:[NSEW]|North|South|East|West|NE|NW|SE|SW)\b\.?)?)")
ORDINALS = ("First", "Second", "Third", "Fourth", "Fifth", "Sixth", "Seventh", "Eighth", "Ninth", "Tenth")


def street_address(text: str) -> str | None:
    """The first street address in a reply ("... at 4100 Third Avenue South."), or None."""
    m = STREET_RE.search(text or "")
    if not m:
        return None
    out = " ".join(m.group(1).split()).rstrip(".")
    return out if len(out) <= 80 else None


def plain(text, n: int = 120) -> str:
    """Only the letters the keychain's fonts have (as the bridge's device_text), cut to n characters."""
    if not isinstance(text, str):
        return ""
    for a, b in (("’", "'"), ("‘", "'"), ("“", '"'), ("”", '"'), ("–", "-"), ("—", "-"), ("…", "..."), ("·", "-"),
                 ("\u00a0", " "), ("\u202f", " ")):
        text = text.replace(a, b)
    text = "".join(c for c in text if c.isascii() and (c.isprintable()))
    return " ".join(text.split())[:n]


def drive_words(minutes) -> str:
    if not isinstance(minutes, int) or minutes <= 0:
        return ""
    if minutes < 60:
        return f"{minutes} min drive"
    h, m = divmod(minutes, 60)
    return f"{h} hr {m} min drive" if m else f"{h} hr drive"


def card(name: str, address: str, drive_min=None, hours: str = "", chips=None, map_id: str = "",
         category: str = "") -> dict:
    """The card's JSON for the keychain (firmware place_logic.h): "place": 1 marks it. Plain text only."""
    out = {"place": 1, "name": plain(name, 60), "addr": plain(address, 90)}
    d = drive_words(drive_min)
    if d:
        out["drive"] = d
    if plain(hours, 40):
        out["hours"] = plain(hours, 40)
    cs = [plain(c, 24) for c in (chips or []) if isinstance(c, str) and plain(c, 24)][:CHIPS]
    if not cs and plain(category, 24):
        cs = [plain(category, 24)]
    if cs:
        out["chips"] = cs
    if map_id:
        out["map"] = map_id
    return out


def coords(v) -> tuple[float, float] | None:
    """config.json's home_coords [lat, lon], or None."""
    try:
        lat, lon = float(v[0]), float(v[1])
        return (lat, lon) if -90 <= lat <= 90 and -180 <= lon <= 180 and (lat or lon) else None
    except (TypeError, ValueError, IndexError):
        return None


def map_id(picture: bytes) -> str:
    """The same picture has the same id, over restarts too: the keychain holds one map, and swaps for good between two ids on
    screen (31 Dec: one place's map flashed)."""
    return "p" + hashlib.sha1(picture).hexdigest()[:10]


class Places:
    """show(args) -> (the card for the keychain, the words for the brain). Maps by id for GET /place/map."""

    def __init__(self, cfg: dict, log=print, run_app=None, cache: Path | None = None):
        self.cfg, self.log = cfg, log
        self.cache = Path(cache) if cache else CACHE
        self._run_app = run_app or self._open_app      # tests pass their own
        self._home = None                              # (lat, lon) of home_address, memory only
        self._home_for = None                          # which address those were for
        self._lock = threading.Lock()
        self._mem = collections.OrderedDict()          # id -> {"card": bytes, "full": bytes}
        self._ready = None                             # (name, Event, [result]): one place's card made beforehand, unseen

    # ---- the map maker
    def _open_app(self, ask: dict) -> dict | None:
        """Puffs Maps, through the launcher when the bridge is in its sandbox. Its answer, or None."""
        if not MAPS_APP.exists():
            self.log("place: Puffs Maps isn't built (companion/maps/build.sh): a card without a map")
            return None
        import puffs_helpers
        fd, out = tempfile.mkstemp(prefix="puffs-map-", suffix=".txt")
        os.close(fd)
        out = os.path.realpath(out)
        ask = {**ask, "out": out[:-4]}
        try:
            puffs_helpers.open_maps(MAPS_APP, json.dumps(ask), out)
            end = time.time() + WAIT_S
            while time.time() < end:
                lines = Path(out).read_text(encoding="utf-8", errors="replace").splitlines()
                if lines and lines[-1] == "#end":
                    got = json.loads(lines[0]) if lines[0].startswith("{") else None
                    if isinstance(got, dict):
                        got["_files"] = [p for p in got.get("maps") or [] if isinstance(p, str)]
                    return got
                time.sleep(0.05)
            self.log("place: Puffs Maps didn't answer in time")
            return None
        except (OSError, ValueError) as e:
            self.log(f"place: Puffs Maps couldn't start ({type(e).__name__})")
            return None
        finally:
            try:
                os.unlink(out)
            except OSError:
                pass

    def _read_maps(self, files: list) -> list[bytes]:
        """The JPEGs Puffs Maps wrote, read and deleted (only puffs-map-*.jpg in the temp folder)."""
        out = []
        tmp = Path(os.path.realpath(tempfile.gettempdir()))
        for f in files[:len(SIZES)]:
            data = b""
            p = Path(f) if f else None
            if p and p.parent == tmp and re.match(r"^puffs-map-[A-Za-z0-9_]{1,40}-\d\.jpg$", p.name):
                try:
                    data = p.read_bytes()[:400_000]
                    p.unlink()
                except OSError:
                    data = b""
            out.append(data if data[:2] == b"\xff\xd8" else b"")
        return out + [b""] * (len(SIZES) - len(out))

    def _known(self, picture: bytes) -> str:
        """The id the newest card with this very picture has, if it is kept."""
        try:
            for p in sorted(self.cache.glob("p*-card.jpg"), key=lambda p: p.stat().st_mtime, reverse=True):
                if p.stat().st_size == len(picture) and ID_RE.match(p.name[:-9]) and p.read_bytes() == picture:
                    return p.name[:-9]
        except OSError:
            pass
        return ""

    def _keep(self, pid: str, maps: list[bytes]) -> None:
        with self._lock:
            self._mem[pid] = {"card": maps[0], "full": maps[1]}
            while len(self._mem) > 4:                  # the newest few in memory; the rest from the disk
                self._mem.popitem(last=False)
        try:
            self.cache.mkdir(parents=True, exist_ok=True)
            for s, data in (("card", maps[0]), ("full", maps[1])):
                if data:
                    (self.cache / f"{pid}-{s}.jpg").write_bytes(data)
            old = sorted(self.cache.glob("p*-card.jpg"), key=lambda p: p.stat().st_mtime)[:-KEEP]
            for p in old:
                for s in ("card", "full"):
                    try:
                        (self.cache / p.name.replace("-card.jpg", f"-{s}.jpg")).unlink()
                    except OSError:
                        pass
        except OSError as e:
            self.log(f"place: couldn't keep the map ({type(e).__name__})")

    def picture(self, pid: str, size: str) -> bytes | None:
        """A map's JPEG for the keychain (GET /place/map), or None."""
        if not ID_RE.match(pid or "") or size not in ("card", "full"):
            return None
        with self._lock:
            got = (self._mem.get(pid) or {}).get(size)
        if got:
            return got
        try:
            data = (self.cache / f"{pid}-{size}.jpg").read_bytes()
            return data if data[:2] == b"\xff\xd8" else None
        except OSError:
            return None

    # ---- the tool
    def prepare(self, args: dict) -> dict | None:
        """The card and map show() will be asked for, made now and shown to nobody (puffs_ahead.py). The card."""
        ready = self._ready = (plain(args.get("name"), 80).lower(), threading.Event(), [])
        try:
            ready[2].append(self._make(args))
        except Exception as e:           # noqa: BLE001 - show() makes it then
            self.log(f"place: not made ahead ({type(e).__name__})")
        finally:
            ready[1].set()
        return ready[2][0][0] if ready[2] else None

    def show(self, args: dict) -> tuple[dict | None, str, bool]:
        ready = self._ready
        if ready and isinstance(args, dict) and plain(args.get("name"), 80).lower() == ready[0]:
            ready[1].wait(WAIT_S + 3)
            if ready[2] and ready[2][0][0]:
                return ready[2][0]
        return self._make(args)

    def _make(self, args: dict) -> tuple[dict | None, str, bool]:
        """(card, words for the brain, is_error). The card has no "map" when the Mac couldn't make one."""
        if not isinstance(args, dict):
            return None, "The place was missing.", True
        name, address = plain(args.get("name"), 80), plain(args.get("address"), 120)
        if not name and not address:
            return None, "The place's name was missing.", True
        num = lambda v: float(v) if isinstance(v, (int, float)) and not isinstance(v, bool) else 0.0  # noqa: E731
        home = plain(self.cfg.get("home_address"), 160)
        ask = {"name": name, "address": address, "lat": num(args.get("lat")), "lon": num(args.get("lon")),
               "sizes": SIZES, "dark": False}
        fixed = coords(self.cfg.get("home_coords"))     # the one home (22 Dec), no geocoding
        if fixed:
            home = home or "home"
            ask["home_lat"], ask["home_lon"] = fixed
        elif home:
            if self._home and self._home_for == home:
                ask["home_lat"], ask["home_lon"] = self._home
            else:
                ask["home"] = home
        t0 = time.time()
        got = self._run_app(ask)
        hours, chips = args.get("hours"), args.get("chips") if isinstance(args.get("chips"), list) else []
        if not got or not got.get("ok"):
            c = card(name, address, hours=hours or "", chips=chips)
            self.log(f"place card: no map ({(got or {}).get('why') or 'no answer'}), {time.time() - t0:.1f}s")
            return c, NOT_FOUND, False
        if home and isinstance(got.get("home_lat"), float) and isinstance(got.get("home_lon"), float):
            self._home, self._home_for = (got["home_lat"], got["home_lon"]), home
        maps = self._read_maps(got.get("_files") or [])
        pid = self._known(maps[0]) or map_id(maps[0]) if maps[0] else ""
        if pid:
            self._keep(pid, maps)
        drive = got.get("drive_min") if home else None
        c = card(got.get("name") or name, got.get("address") or address, drive, hours or "", chips, pid,
                 got.get("category") or "")
        self.log(f"place card: map {len(maps[0]) // 1024} KB + full {len(maps[1]) // 1024} KB"
                 f"{', drive time' if 'drive' in c else ''}, {time.time() - t0:.1f}s")
        return c, SHOWN.format(drive=f", with a {c['drive']} from home" if "drive" in c else ""), False


if __name__ == "__main__":   # a quick look on this Mac: python3 puffs_place.py "Golden Gate Bridge" "San Francisco"
    import sys
    p = Places({}, cache=Path(tempfile.mkdtemp()))
    print(json.dumps(p.show({"name": sys.argv[1] if len(sys.argv) > 1 else "Golden Gate Bridge",
                             "address": sys.argv[2] if len(sys.argv) > 2 else "San Francisco"}), indent=1))
