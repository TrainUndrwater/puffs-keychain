"""Sonos for Puffs: the Music app's speakers, now playing, recents and album art.

Talks to the speakers on the home network directly (UPnP/SOAP on port 1400, the
same calls the Sonos apps make), with nothing to install: the standard library only.
Short timeouts everywhere, and the room list is cached, so a quick ask stays quick.

What it keeps (~/.config/puffs/music.json, never in git):
  room     the room the keychain controls (the Music app's green check)
  recents  the playlists and albums played lately, newest first, at most 30.
           Sonos keeps its own recents in the cloud only, so the bridge writes its
           own: whenever a speaker starts a new playlist or album (its AVTransport
           event says EnqueuedTransportURI changed), the title, kind, service,
           art and the URI + metadata needed to play it again are noted here.
           Empty at first: seeded from Sonos favorites.

Config (~/.config/puffs/config.json): "sonos": true (default) or false;
"sonos_hosts": ["<speaker ip>", ...] to skip discovery; "sonos_room": the room
picked when nothing has been chosen yet.
"""
from __future__ import annotations

import hashlib
import html
import concurrent.futures
import difflib
import json
import os
import re
import socket
import struct
import subprocess
import tempfile
import threading
import time
import urllib.parse
import urllib.request
import xml.etree.ElementTree as ET
from pathlib import Path

STATE_PATH = Path("~/.config/puffs/music.json").expanduser()
RECENTS_MAX = 30
TRACKS_MAX = 50   # songs kept per Recent entry, for speakers that refuse to queue the album itself
SOAP_TIMEOUT = 2.0
TOPOLOGY_TTL = 30.0
POLL_S = 4.0

SERVICES = {
    "AVTransport": ("/MediaRenderer/AVTransport/Control", "urn:schemas-upnp-org:service:AVTransport:1"),
    "RenderingControl": ("/MediaRenderer/RenderingControl/Control", "urn:schemas-upnp-org:service:RenderingControl:1"),
    "GroupRenderingControl": ("/MediaRenderer/GroupRenderingControl/Control",
                              "urn:schemas-upnp-org:service:GroupRenderingControl:1"),
    "ZoneGroupTopology": ("/ZoneGroupTopology/Control", "urn:schemas-upnp-org:service:ZoneGroupTopology:1"),
    "ContentDirectory": ("/MediaServer/ContentDirectory/Control", "urn:schemas-upnp-org:service:ContentDirectory:1"),
    "AlarmClock": ("/AlarmClock/Control", "urn:schemas-upnp-org:service:AlarmClock:1"),
    "DeviceProperties": ("/DeviceProperties/Control", "urn:schemas-upnp-org:service:DeviceProperties:1"),
}
AVT_EVENTS = "/MediaRenderer/AVTransport/Event"

# play modes: (shuffle, repeat) <-> Sonos's PlayMode
PLAY_MODES = {
    (False, "off"): "NORMAL", (False, "all"): "REPEAT_ALL", (False, "one"): "REPEAT_ONE",
    (True, "off"): "SHUFFLE_NOREPEAT", (True, "all"): "SHUFFLE", (True, "one"): "SHUFFLE_REPEAT_ONE",
}
MODE_FLAGS = {v: k for k, v in PLAY_MODES.items()}

def is_music(*uris: str) -> bool:
    """Music for the keychain's "Now playing is home": not a TV (HDMI/optical), not line-in, not
    nothing (12 Dec: in bed, nothing playing, and Now playing kept coming up)."""
    us = [u for u in uris if u]
    return bool(us) and not any(u.startswith(("x-sonos-htastream:", "x-rincon-stream:")) for u in us)


PLAY_STATES = {"PLAYING": "playing", "TRANSITIONING": "playing", "PAUSED_PLAYBACK": "paused", "STOPPED": "stopped"}


class SonosError(Exception):
    pass


class AskRooms(SonosError):
    """Nothing starts before they say which rooms. The words are for a model; said: the question itself."""
    def __init__(self, text: str, said: str):
        super().__init__(text)
        self.said = said


OFFER_S = 600          # "Include the Den too?" can be answered this long


class NotLevel(SonosError):
    """A room that was to join doesn't: it may be louder than the music."""


class NotGrouped(SonosError):
    """Asked to regroup, and the speakers don't all say they did: something may have changed, nothing was started."""


def local(tag: str) -> str:
    """The element name without its namespace."""
    return tag.rsplit("}", 1)[-1].rsplit(":", 1)[-1]


def child_text(el, name: str) -> str:
    for c in el.iter():
        if local(c.tag) == name and c.text:
            return c.text.strip()
    return ""


def parse_didl(meta: str) -> dict:
    """The first item or container of a DIDL-Lite blob: title, creator, album, art, class, res."""
    if not meta or "<" not in meta:
        return {}
    try:
        root = ET.fromstring(meta)
    except ET.ParseError:
        return {}
    for el in root:
        if local(el.tag) in ("item", "container"):
            return {"title": child_text(el, "title"), "creator": child_text(el, "creator") or child_text(el, "artist"),
                    "album": child_text(el, "album"), "art": child_text(el, "albumArtURI"),
                    "class": child_text(el, "class"), "res": child_text(el, "res"),
                    "resMD": child_text(el, "resMD"), "desc": child_text(el, "desc"),
                    "stream": child_text(el, "streamContent")}
    return {}


def service_of(uri: str, meta: str = "") -> str:
    """apple, spotify or other, from the URI's sid / the metadata's account token."""
    u = urllib.parse.unquote(uri or "").lower()
    m = (meta or "").lower()
    sid = re.search(r"[?&]sid=(\d+)", u)
    sid = sid.group(1) if sid else ""
    if sid == "12" or "spotify" in u or "svc3079" in m or "spotify" in m:
        return "spotify"
    if sid == "204" or "svc52231" in m or "apple" in u:
        return "apple"
    return "other"


def kind_of(uri: str, cls: str = "") -> str:
    c = (cls or "").lower()
    if "album" in c:
        return "album"
    if "playlist" in c:
        return "playlist"
    u = urllib.parse.unquote(uri or "").lower()
    if "radio" in c or u.startswith(("x-sonosapi-stream:", "x-sonosapi-radio:", "x-rincon-mp3radio:", "aac:", "hls-radio:")):
        return "station"
    if re.search(r"cpcontainer:[01]00[04]206c|:album[:%]", u):
        return "album"
    return "playlist"


DIDL_OPEN = ('<DIDL-Lite xmlns:dc="http://purl.org/dc/elements/1.1/" xmlns:upnp="urn:schemas-upnp-org:metadata-1-0/upnp/" '
             'xmlns:r="urn:schemas-rinconnetworks-com:metadata-1-0/" xmlns="urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/">')


def tracks_from_queue(result: str) -> list[list[str]]:
    """[uri, DIDL] per streamed song in a Browse Q:0 Result, each DIDL item as Sonos gave it."""
    out = []
    for m in re.finditer(r"<item\b[^>]*>.*?</item>", result or "", re.S):
        item = m.group(0)
        res = re.search(r"<res\b[^>]*>([^<]*)</res>", item)
        if not res:
            continue
        uri = html.unescape(res.group(1))
        if not re.search(r"[?&]sid=\d+", uri):   # only streamed songs (no local files, no line-in)
            continue
        # as Sonos itself queues a song (11 Dec capture): item id and parent "-1", the rest verbatim
        item = re.sub(r'^<item\b[^>]*>', '<item id="-1" parentID="-1" restricted="true">', item)
        out.append([uri, DIDL_OPEN + item + "</DIDL-Lite>"])
        if len(out) >= TRACKS_MAX:
            break
    return out


def queue_alts(uri: str, meta: str, sn_now: str | None = None) -> list[tuple[str, str]]:
    """The link Sonos reports while an Apple Music album or playlist plays (x-rincon-cpcontainer:
    00040000album%3a123?sid=204&flags=0&sn=1) is one it refuses to queue again (11 Dec:
    AddURIToQueue said 500). The forms Sonos stores in its own favorites, to try in turn:
    1004206calbum%3a123?sid=204&flags=8300&sn=1, then without the ?.... The metadata's item id is
    changed to match. Empty when there's no other form. (Same as sp_queue_alt.)"""
    p = "x-rincon-cpcontainer:"
    if not uri.startswith(p) or not re.search(r"[?&]sid=204(?!\d)", uri):
        return []
    ident = uri[len(p):]
    old = ident.split("?")[0]
    rest = old[8:]
    key = "1004206c" if rest.startswith("album") else "1006206c" if rest.startswith("playlist") else ""
    if not key or old.startswith(key):
        return []
    item = key + rest
    meta2 = (meta or "").replace(old, item, 1)
    sn = re.search(r"[?&]sn=(\d+)", uri)
    sns = [x for x in dict.fromkeys([sn_now, sn.group(1) if sn else None]) if x]   # the account in use now first
    return [(f"{p}{item}?sid=204&flags=8300&sn={n}", meta2) for n in sns] + [(p + item, meta2)]


def queue_alt(uri: str, meta: str) -> tuple[str, str] | None:
    alts = queue_alts(uri, meta)
    return alts[0] if alts else None


def friendly(e: Exception, path: str, action: str = "", room: str = "") -> str:
    """A short line for the glass in place of "AddURIToQueue: speaker said 500" (11 Dec).
    The details go to the log."""
    on = f" on {room}" if room else ""
    msg = str(e)
    if "didn't answer" in msg or "No Sonos" in msg:
        return "The speakers didn't answer"
    if path == "/music/play":
        svc = getattr(e, "service", "")
        if svc:   # a music service's link refused: its sign-in in Sonos, most likely (11 Dec)
            return f"{svc} didn't respond. Sign in again in the Sonos app"
        return f"Couldn't play that{on}"
    if path == "/music/room":
        return f"Couldn't change speakers{on}"
    what = {"toggle": "play", "play": "play", "pause": "pause", "next": "skip", "prev": "go back",
            "vol": "change the volume", "svol": "change the volume", "shuffle": "change shuffle",
            "repeat": "change repeat"}.get(action, "do that")
    return f"Couldn't {what}{on}"


RADIO_SIDS = {"254", "303", "333"}   # TuneIn and friends


def service_name(uri: str, meta: str = "") -> str:
    """"Apple Music", "Spotify", "The music service" for a music-service link; "" for radio or none."""
    s = service_of(uri, meta)
    if s == "apple":
        return "Apple Music"
    if s == "spotify":
        return "Spotify"
    sid = re.search(r"[?&]sid=(\d+)", urllib.parse.unquote(uri or ""))
    return "The music service" if sid and sid.group(1) not in RADIO_SIDS else ""


def didl_for(title: str, item_id: str, cls: str, desc: str) -> str:
    """Minimal DIDL-Lite for replaying a container whose metadata we lost."""
    e = html.escape
    return ('<DIDL-Lite xmlns:dc="http://purl.org/dc/elements/1.1/" xmlns:upnp="urn:schemas-upnp-org:metadata-1-0/upnp/" '
            'xmlns:r="urn:schemas-rincon-com:metadata-1-0/" xmlns="urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/">'
            f'<item id="{e(item_id)}" parentID="-1" restricted="true"><dc:title>{e(title)}</dc:title>'
            f'<upnp:class>{e(cls)}</upnp:class><desc id="cdudn" nameSpace="urn:schemas-rincon-com:metadata-1-0/">'
            f'{e(desc)}</desc></item></DIDL-Lite>')


def http_default(method: str, url: str, body: bytes | None = None, headers: dict | None = None,
                 timeout: float = SOAP_TIMEOUT) -> tuple[int, bytes, dict]:
    req = urllib.request.Request(url, data=body, method=method, headers=headers or {})
    try:
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return r.status, r.read(2_000_000), dict(r.headers)
    except urllib.error.HTTPError as e:
        return e.code, e.read(4096), dict(e.headers or {})


def ssdp_discover(timeout: float = 1.5) -> list[str]:
    """Speaker addresses that answer an SSDP search for Sonos ZonePlayers."""
    msg = ("M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 1\r\n"
           "ST: urn:schemas-upnp-org:device:ZonePlayer:1\r\n\r\n").encode()
    found: list[str] = []
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM, socket.IPPROTO_UDP)
        s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_TTL, 2)
        s.settimeout(0.25)
        for _ in range(2):
            s.sendto(msg, ("239.255.255.250", 1900))
        end = time.time() + timeout
        while time.time() < end:
            try:
                data, addr = s.recvfrom(4096)
            except socket.timeout:
                continue
            if b"sonos" in data.lower() and addr[0] not in found:
                found.append(addr[0])
        s.close()
    except OSError:
        pass
    return found


def arp_discover(timeout: float = 0.8) -> list[str]:
    """When SSDP finds nothing (multicast blocked: 11 Dec, the bridge under launchd and
    in a sandbox both saw 'No route to host'), ask each device the Mac has already
    seen on the home network whether it's a Sonos speaker. Plain HTTP to port 1400."""
    try:
        out = subprocess.run(["/usr/sbin/arp", "-an"], capture_output=True, text=True, timeout=3).stdout
    except (OSError, subprocess.SubprocessError):
        return []
    ips = [ip for ip in re.findall(r"\((\d+\.\d+\.\d+\.\d+)\) at [0-9a-f:]+", out)
           if not ip.endswith(".255") and not ip.startswith(("224.", "239.", "169.254."))]

    def probe(ip):
        try:
            with urllib.request.urlopen(f"http://{ip}:1400/xml/device_description.xml", timeout=timeout) as r:
                return ip if b"Sonos" in r.read(4096) else None
        except (OSError, ValueError):
            return None
    with concurrent.futures.ThreadPoolExecutor(max_workers=16) as ex:
        return [ip for ip in ex.map(probe, ips[:64]) if ip]


def discover_default() -> list[str]:
    return ssdp_discover() or arp_discover()


# ------------------------------------------------------------------ pictures

def read_bmp(data: bytes) -> tuple[int, int, list[tuple[int, int, int]]]:
    """24- or 32-bit BMP (what sips writes) -> width, height, rows top-down of (r, g, b)."""
    if data[:2] != b"BM":
        raise SonosError("not a BMP")
    off = struct.unpack_from("<I", data, 10)[0]
    w, h = struct.unpack_from("<ii", data, 18)
    bpp = struct.unpack_from("<H", data, 28)[0]
    if bpp not in (24, 32):
        raise SonosError(f"BMP with {bpp} bits")
    step = bpp // 8
    row = (w * step + 3) & ~3
    px = []
    rows = range(abs(h) - 1, -1, -1) if h > 0 else range(abs(h))
    for y in rows:
        base = off + y * row
        for x in range(w):
            b, g, r = data[base + x * step: base + x * step + 3]
            px.append((r, g, b))
    return w, abs(h), px


def rgb565(px, dim: float = 1.0) -> bytes:
    out = bytearray()
    for r, g, b in px:
        r, g, b = int(r * dim), int(g * dim), int(b * dim)
        out += struct.pack("<H", ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3))
    return bytes(out)


def box_blur(px: list, n: int, radius: int, passes: int = 3) -> list:
    """Three box blurs in a row ~ a gaussian: the backdrop blurrier and smooth, not blocky
    (11 Dec). px: n*n (r, g, b), edges clamped."""
    ch = [[p[c] for p in px] for c in range(3)]
    for _ in range(passes):
        for c in range(3):
            a = ch[c]
            for horiz in (True, False):
                out = [0] * (n * n)
                for line in range(n):
                    get = (lambda i, l=line: a[l * n + min(max(i, 0), n - 1)]) if horiz else \
                          (lambda i, l=line: a[min(max(i, 0), n - 1) * n + l])
                    acc = sum(get(i) for i in range(-radius, radius + 1))
                    w = 2 * radius + 1
                    for i in range(n):
                        v = acc // w
                        if horiz:
                            out[line * n + i] = v
                        else:
                            out[i * n + line] = v
                        acc += get(i + radius + 1) - get(i - radius)
                a = out
            ch[c] = a
    return list(zip(*ch))


BAYER4 = ((0, 8, 2, 10), (12, 4, 14, 6), (3, 11, 1, 9), (15, 7, 13, 5))


def rgb565_dithered(px: list, n: int, dim: float) -> bytes:
    """RGB565 with a 4x4 ordered dither: the dimmed dark gradient doesn't band into steps."""
    out = bytearray()
    for i, (r, g, b) in enumerate(px):
        d = BAYER4[(i // n) & 3][(i % n) & 3]
        r = min(255, max(0, int(r * dim) + d * 8 // 16 - 4))
        g = min(255, max(0, int(g * dim) + d * 4 // 16 - 2))
        b = min(255, max(0, int(b * dim) + d * 8 // 16 - 4))
        out += struct.pack("<H", ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3))
    return bytes(out)


def sips_bmp(src: bytes, size: int, via: int = 0) -> bytes:
    """macOS's own image tool: any picture -> size x size BMP. via: shrink to this
    first, so the enlargement comes out soft (a cheap blur for the backdrop)."""
    with tempfile.TemporaryDirectory() as d:
        a, b = Path(d) / "in", Path(d) / "out.bmp"
        a.write_bytes(src)
        steps = ([via] if via else []) + [size]
        cur = a
        for s in steps:
            r = subprocess.run(["/usr/bin/sips", "-s", "format", "bmp", "-z", str(s), str(s), str(cur), "--out", str(b)],
                               capture_output=True, timeout=10)
            if r.returncode != 0 or not b.exists():
                raise SonosError("sips couldn't read the picture")
            cur = Path(d) / f"step{s}.bmp"
            b.replace(cur)
        return cur.read_bytes()


def sips_jpeg(px: list, n: int) -> bytes:
    """An n x n picture as a JPEG, by macOS's own tool. The side is rounded up to 8 (the keychain's
    decoder works in blocks of 8): the last row and column repeat, and the keychain leaves them out."""
    side = (n + 7) & ~7
    rows = [px[y * n:y * n + n] for y in range(n)]
    rows = [r + [r[-1]] * (side - n) for r in rows]
    rows += [rows[-1]] * (side - n)
    body = b"".join(bytes(c for r, g, b in row for c in (b, g, r)) for row in reversed(rows))   # side % 4 == 0: no row padding
    head = struct.pack("<2sIHHI", b"BM", 54 + len(body), 0, 0, 54) + \
        struct.pack("<IiiHHIIiiII", 40, side, side, 1, 24, 0, len(body), 2835, 2835, 0, 0)
    with tempfile.TemporaryDirectory() as d:
        a, b = Path(d) / "in.bmp", Path(d) / "out.jpg"
        a.write_bytes(head + body)
        r = subprocess.run(["/usr/bin/sips", "-s", "format", "jpeg", "-s", "formatOptions", str(ART_JPEG_Q), str(a), "--out", str(b)],
                           capture_output=True, timeout=10)
        if r.returncode != 0 or not b.exists():
            raise SonosError("sips couldn't write the JPEG")
        return b.read_bytes()


def vol_plan(cur: list[int], caps: list[int], target: int) -> list[int]:
    """Each speaker's new volume for a group's volume of target (firmware sp_vol_plan). Sonos reports a
    group's volume as about its speakers' average: they move by the same amount, each stopping at its own
    limit, and what one couldn't take goes to the others. Louder never touches one already at or above its
    limit (the Sonos app may have set it there); quieter goes down from wherever it is, to 0 at least."""
    n = len(cur)
    new, want = list(cur), target * n
    up = want > sum(cur)
    for _ in range(n + 1):   # each pass ends it, or fills one speaker up (or down) for good
        diff = want - sum(new)
        movable = [i for i in range(n) if ((cur[i] < caps[i] and new[i] < caps[i]) if up else new[i] > 0)]
        if not diff or (diff > 0) != up or not movable:
            break
        each, extra = divmod(abs(diff), len(movable))
        for j, i in enumerate(movable):
            step = each + (1 if j < extra else 0)
            new[i] = min(caps[i], new[i] + step) if up else max(0, new[i] - step)
    return new


VOL_RISE = 15


def vol_group(base: list, still: list[bool], caps: list[int], target: int, came: int = -1) -> list:
    """Each speaker's new volume for a group's volume of target, in proportion: each keeps its share (firmware sp_vol_group, which
    says the rules). base: the volumes the drag began at, None: not known, left alone. still: muted. came: the group's volume as
    the drag began, -1: their average."""
    known = [b for b in base if b is not None]
    total, n, new = sum(known), len(known), list(base)
    if not known:
        return new
    if came < 0:
        came = (2 * total + n) // (2 * n)
    if target == came:
        return new
    moves = [i for i, b in enumerate(base) if b and not still[i]]
    step, avg = target - came, (2 * total + n) // (2 * n)
    zeros = [i for i, b in enumerate(base) if b == 0 and not still[i]]
    if not moves and zeros:                  # by as much as was asked for, not by what muted ones are at
        if step < 0:
            return new
        target = step
    elif step > 0 and came > avg:            # it was shown louder than it is by now: up from where it is
        target -= came - avg
    if not moves:                            # nothing to be heard: the ones at 0 come back together
        zeros = zeros or [i for i, b in enumerate(base) if b is not None]
        for i, v in zip(zeros, vol_plan([base[i] for i in zeros], [caps[i] for i in zeros], target)):
            new[i] = v
        return new
    rise, up = step if step > VOL_RISE else min(VOL_RISE, 2 * step), target * n > total
    if up and step < 0:                      # turned down, from a number that was too high: never louder for that
        return new
    for i in moves:
        v = 0 if target <= 0 else (2 * base[i] * target * n + total) // (2 * total)
        new[i] = max(base[i], min(v, caps[i], base[i] + rise)) if up else max(1, v) if target > 0 else v
    room = [i for i in moves if base[i] < caps[i]]
    if up and new == list(base) and room:   # never stuck
        new[max(room, key=lambda i: base[i])] += 1
    return new


def vol_from(v: int, cur: int, cap: int) -> int:
    """One room's new volume when v is past its limit: a room already above it (the Sonos app) goes down from
    where it is, never up; otherwise the limit (firmware sp_vol_from)."""
    if v <= cap or cur <= cap:
        return max(0, min(cap, v))
    return min(v, cur)


def art_with_margin(size: int) -> int:
    """Covers with a thin white frame baked in looked odd under the rounded corners (11 Dec):
    every picture is made this much larger and its outer ~2% (at least 4 px) cropped off."""
    return size + 2 * max(4, -(-size * 2 // 100))


def crop_center(px: list, n: int, size: int) -> list:
    """The middle size x size of an n x n picture (rows of pixels, top first)."""
    m = (n - size) // 2
    return [px[(y + m) * n + x + m] for y in range(size) for x in range(size)]


ART_TIMEOUT = 10.0   # the speaker may fetch a streaming service's picture first
ART_ASK_S, ART_ASK_EVERY = 3.0, 5.0   # the keychain waits 6 s for a picture
ART_JPEG_Q = 80      # 176 px: ~14 KB instead of 62; 92 px: ~6 instead of 17 (24 covers, 20 Dec)
ART_RETRY = 60.0     # a picture that failed isn't asked for again for a minute
ART_SIZES = {"220": (220, 0, 1.0), "176": (176, 0, 1.0), "140": (140, 0, 1.0), "128": (128, 0, 1.0), "92": (92, 0, 1.0), "80": (80, 0, 1.0), "64": (64, 0, 1.0), "bg": (156, 8, 0.42)}   # bg: blurred (shrunk to 8, then BG_BLUR), dimmed, made screen-sized on the keychain
# Sonos volume is capped from the keychain and the bridge (15 Dec: a volume limit,
# after a guest turned it all the way up). Every volume sent goes through room_cap right before the
# speaker call. Each room has its own limit: the config's sonos_volume_max for every room (else SONOS_VOL_MAX), and
# sonos_volume_max_rooms {"<room>": n} for a room of its own; none past SONOS_VOL_CEIL. A speaker
# already above its limit (the Sonos app) is left alone.
SONOS_VOL_MAX = 45    # every room's
SONOS_VOL_CEIL = 60   # no room past this, whatever the config says
QUEUE_ADD_TIMEOUT = 10.0   # s: AddURIToQueue, a streaming list (see _avt)
ART_IDS_KEPT = 300   # picture ids remembered across bridge restarts (the chat's saved cards)
BG_BLUR = 7   # box radius, 3 passes, at 156 px (11 Dec)


# ------------------------------------------------------------------ the speakers

def first_room_ok(name) -> bool:
    """A room's name as Puffs can hold it (firmware first_logic.h)."""
    return isinstance(name, str) and 0 < len(name.encode(errors="replace")) <= 46 and not re.search(r"[|\r\n]", name)


class Sonos:
    def __init__(self, cfg: dict, log=print, http=http_default, discover=discover_default,
                 state_path: Path = STATE_PATH, clock=time.time, images=sips_bmp):
        self.cfg, self.log, self.http, self.discover, self.clock = cfg, log, http, discover, clock
        self.images = images
        self.state_path = Path(state_path)
        self.lock = threading.RLock()
        self.sleep = time.sleep   # tests: no wait
        self.later = lambda secs, fn: threading.Timer(secs, fn).start()   # tests run it at once
        self.zones: list[dict] = []          # one per visible speaker: name, uuid, ip, coord (uuid)
        self.zones_at = 0.0
        self.live: dict[str, dict] = {}      # coordinator uuid -> latest transport facts
        self.levels: dict[str, dict] = {}    # rooms set to the volume of what they are to join, till they are in (form_group)
        self.enqueued: dict[str, str] = {}   # coordinator uuid -> last container uri seen
        self.accounts: dict[str, str] = {}   # service id -> the account number (sn) its tracks use now
        self.art_asked = -1e9   # when the speakers were last asked about a link (art_ask_speakers)
        self.art_urls: dict[str, tuple] = {}   # art id -> full URLs, tried in order
        self.art_failed: dict[str, float] = {}   # art id -> when it last failed (no hammering)
        self.art_cache: dict[tuple, bytes] = {}
        self.subs: dict[str, tuple[str, float]] = {}   # coordinator uuid -> (SID, renew at)
        self.event_url = ""
        self.state = {"room": "", "recents": []}
        self.first_said = ""                 # their words with the request that left a room out
        self.offer = None                    # "Include the Den too?", asked and not answered yet (offer_rooms)
        self.last_error = ""
        self.first_path = self.state_path.with_name("music_first_room.json")
        self._load()
        self._first_load()

    # ---- saved state
    def _load(self):
        try:
            s = json.loads(self.state_path.read_text())
            if isinstance(s, dict):
                self.state["room"] = str(s.get("room") or "")
                self.state["recents"] = [r for r in s.get("recents") or [] if isinstance(r, dict) and r.get("uri")]
                self.state["hosts"] = [h for h in s.get("hosts") or [] if isinstance(h, str)][:16]
                if isinstance(s.get("last_group"), str):
                    self.state["last_group"] = s["last_group"]
                gs = s.get("groups") if isinstance(s.get("groups"), dict) else {}   # named by voice (27 Dec)
                self.state["groups"] = {k: g for k, g in gs.items() if isinstance(k, str) and isinstance(g, dict)
                                        and isinstance(g.get("name"), str)
                                        and all(isinstance(n, str) for n in (g.get("rooms") or []) + (g.get("except") or []))}
                art = s.get("art") if isinstance(s.get("art"), dict) else {}
                self.state["art"] = {k: list(v) for k, v in art.items()
                                     if isinstance(k, str) and isinstance(v, list) and all(isinstance(u, str) for u in v)}
                self.art_urls.update({k: tuple(v) for k, v in self.state["art"].items()})
        except (OSError, ValueError):
            pass

    def _save(self):
        try:
            self.state_path.parent.mkdir(parents=True, exist_ok=True)
            tmp = self.state_path.with_suffix(".tmp")
            tmp.write_text(json.dumps(self.state, ensure_ascii=False, indent=1))
            tmp.replace(self.state_path)
        except OSError as e:
            self.log(f"music: couldn't save ({e.__class__.__name__})")

    # ---- SOAP
    def soap(self, ip: str, service: str, action: str, args: list[tuple[str, object]] | None = None,
             timeout: float = SOAP_TIMEOUT) -> dict:
        path, urn = SERVICES[service]
        inner = "".join(f"<{k}>{html.escape(str(v), quote=False)}</{k}>" for k, v in (args or []))
        body = ('<?xml version="1.0" encoding="utf-8"?><s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/" '
                's:encodingStyle="http://schemas.xmlsoap.org/soap/encoding/"><s:Body>'
                f'<u:{action} xmlns:u="{urn}">{inner}</u:{action}></s:Body></s:Envelope>').encode()
        try:
            code, data, _ = self.http("POST", f"http://{ip}:1400{path}", body,
                                      {"Content-Type": 'text/xml; charset="utf-8"', "SOAPACTION": f'"{urn}#{action}"'},
                                      timeout)
        except OSError as e:
            why = re.sub(r"\d+\.\d+\.\d+\.\d+", "<speaker>", str(getattr(e, "reason", "") or e))[:80]   # no addresses in logs
            raise SonosError(f"{action}: speaker didn't answer ({why})") from None
        if code != 200:   # the speaker said no: its UPnP code says why (701 = nothing loaded to play)
            m = re.search(rb"<errorCode>(\d+)</errorCode>", data or b"")
            err = SonosError(f"{action}: speaker said {code}" + (f" (UPnP {m.group(1).decode()})" if m else ""))
            err.upnp = m.group(1).decode() if m else ""
            raise err
        try:
            root = ET.fromstring(data)
        except ET.ParseError:
            raise SonosError(f"{action}: unreadable answer") from None
        out = {}
        for el in root.iter():
            if local(el.tag) == f"{action}Response":
                for c in el:
                    out[local(c.tag)] = c.text or ""
        return out

    # ---- rooms
    def _hosts(self) -> list[str]:
        hosts = [h for h in self.cfg.get("sonos_hosts") or [] if isinstance(h, str)]
        for h in [z["ip"] for z in self.zones] + self.state.get("hosts", []):   # last seen, kept in music.json
            if h not in hosts:
                hosts.append(h)
        return hosts

    def topology(self, fresh: bool = False) -> list[dict]:
        with self.lock:
            if self.zones and not fresh and self.clock() - self.zones_at < TOPOLOGY_TTL:
                return self.zones
            tried = self._hosts()   # set in config, the rooms known now, the ones seen last time
            zones = self._ask(tried)
            if not zones:           # none of those answered: search the home network
                found = [ip for ip in self.discover() if ip not in tried]
                tried += found
                zones = self._ask(found)
            if zones:
                if [z["name"] for z in zones] != [z["name"] for z in self.zones]:
                    self.log(f"music: {len(zones)} Sonos rooms")
                self.zones, self.zones_at = zones, self.clock()
                ips = [z["ip"] for z in zones]
                if ips != self.state.get("hosts"):   # kept in music.json: the next start needs no search
                    self.state["hosts"] = ips
                    self._save()
                return zones
            if not self.zones and not self.zones_at:
                why = f"; last: {self.last_error}" if self.last_error else ""
                self.log(f"music: no Sonos speakers answered ({len(tried)} tried{why})")
                if "No route to host" in self.last_error:
                    self.log("music: macOS is blocking the home network for the bridge: allow Python in "
                             "System Settings > Privacy & Security > Local Network")
            self.zones_at = self.clock()   # nobody answered: don't search again for a while
            return self.zones

    def _ask(self, hosts: list[str]) -> list[dict]:
        for ip in hosts:
            try:
                out = self.soap(ip, "ZoneGroupTopology", "GetZoneGroupState", timeout=1.5)
            except SonosError as e:
                self.last_error = str(e)
                continue
            zones = self.parse_topology(out.get("ZoneGroupState", ""))
            if zones:
                return zones
        return []

    @staticmethod
    def parse_topology(xml: str) -> list[dict]:
        try:
            root = ET.fromstring(xml)
        except ET.ParseError:
            return []
        zones = []
        for g in root.iter():
            if local(g.tag) != "ZoneGroup":
                continue
            coord = g.get("Coordinator", "")
            for m in g:
                if local(m.tag) != "ZoneGroupMember" or m.get("Invisible") == "1":
                    continue
                ip = urllib.parse.urlparse(m.get("Location", "")).hostname or ""
                if ip and m.get("ZoneName"):
                    zones.append({"name": m.get("ZoneName"), "uuid": m.get("UUID", ""), "ip": ip, "coord": coord,
                                  "wired": m.get("EthLink") == "1" and m.get("WirelessMode") == "0"})
        zones.sort(key=lambda z: z["name"].lower())
        return zones

    def zone(self, name: str = "") -> dict | None:
        zones = self.topology()
        if not zones:
            return None
        want = (name or "").strip().lower()
        if want:
            for z in zones:
                if z["name"].lower() == want:
                    return z
            for z in zones:   # "kitchen" for "Kitchen Speaker", "living" for "Living Room"
                if want in z["name"].lower() or z["name"].lower() in want:
                    return z
            return None
        return None

    def coordinator(self, z: dict) -> dict:
        return next((c for c in self.zones if c["uuid"] == z["coord"]), z)

    def room_name(self) -> str:
        """The controlled room's name, or "" (never raises: it's for error lines)."""
        try:
            z = self.room()
        except Exception:
            return ""
        return z["name"] if z else ""

    def room(self) -> dict | None:
        """The room the keychain controls: the one chosen, else one that's playing, else the default."""
        z = self.zone(self.state.get("room", ""))
        if z:
            return z
        for c in self.topology():
            if self.live.get(c["coord"], {}).get("state") == "playing":
                return c
        return self.zone(self.cfg.get("sonos_room", "")) or (self.zones[0] if self.zones else None)

    def select(self, name: str) -> dict:
        z = self.zone(name)
        if not z:
            raise SonosError(f"no room called {name}")
        self.state["room"] = z["name"]
        self._save()
        return z

    def group_of(self, z: dict) -> list[dict]:
        """The rooms playing together with z: its leader first, then the others by name."""
        lead = self.coordinator(z)
        rest = sorted((m for m in self.zones if m["coord"] == lead["uuid"] and m["uuid"] != lead["uuid"]),
                      key=lambda m: m["name"])
        return [{"name": m["name"], "uuid": m["uuid"]} for m in [lead, *rest]]

    def regroup(self, z: dict, group: list[dict]):
        """Bring the rooms a Recent entry played on back together with z's group. Rooms that are
        gone are skipped; rooms already with it are left alone; volume is never touched."""
        zones = {m["uuid"]: m for m in self.topology(fresh=True)}
        names = {m["name"].lower(): m for m in zones.values()}
        lead = self.coordinator(zones.get(z["uuid"], z))
        moved = []
        for g in group:
            m = zones.get(g.get("uuid", "")) or names.get(g.get("name", "").lower())
            if not m or m["coord"] == lead["uuid"] or self.is_ask_first(m["name"]):   # one to ask about first never comes along by itself
                continue
            try:
                self.join(m, lead)
                moved.append(m["name"])
            except SonosError as e:
                self.log(f"music: replay: {m['name']} didn't join: {e}")
        if moved:
            self.log(f"music: replay: {', '.join(moved)} joined {lead['name']}")
            self.zones_at = 0
            self.topology(fresh=True)

    def group_names(self, z: dict) -> list[str]:
        return [m["name"] for m in self.zones if m["coord"] == z["coord"]]

    # ---- what's playing
    def poll(self, c: dict) -> dict:
        """Transport facts for one coordinator, now."""
        ip = c["ip"]
        ti = self.soap(ip, "AVTransport", "GetTransportInfo", [("InstanceID", 0)])
        pi = self.soap(ip, "AVTransport", "GetPositionInfo", [("InstanceID", 0)])
        mi = self.soap(ip, "AVTransport", "GetMediaInfo", [("InstanceID", 0)])
        ts = self.soap(ip, "AVTransport", "GetTransportSettings", [("InstanceID", 0)])
        track = parse_didl(pi.get("TrackMetaData", ""))
        media = parse_didl(mi.get("CurrentURIMetaData", ""))
        with self.lock:
            live = self.live.setdefault(c["coord"], {})
            live.update({"state": PLAY_STATES.get(ti.get("CurrentTransportState", ""), "stopped"),
                         "title": track.get("title") or track.get("stream") or "",
                         "artist": track.get("creator", ""), "album": track.get("album", ""),
                         "art": self.full_art(track.get("art", ""), ip),
                         "uri": mi.get("CurrentURI", ""), "track_uri": pi.get("TrackURI", ""),
                         "svc": service_name(pi.get("TrackURI", ""), pi.get("TrackMetaData", ""))
                                or service_name(mi.get("CurrentURI", ""), mi.get("CurrentURIMetaData", "")),
                         "pos": hms(pi.get("RelTime", "")), "dur": hms(pi.get("TrackDuration", "")),
                         "mode": ts.get("PlayMode", "NORMAL"), "at": self.clock()})
            if live["state"] == "playing" and not self.testing():   # which group played last: a bare "play music" resumes it
                live["played_at"] = self.clock()
                if self.state.get("last_group") != c["coord"]:
                    self.state["last_group"] = c["coord"]
                    self._save()
            self.learn_account(pi.get("TrackURI", ""))
            if media.get("title") and not mi.get("CurrentURI", "").startswith("x-rincon-queue:"):
                live["container"] = media["title"]   # a station or a stream: its own name
            return live

    def full_art(self, art: str, ip: str) -> str:
        if not art:
            return ""
        if art.startswith("/"):
            art = f"http://{ip}:1400{art}"
        return art

    def art_id(self, url: str, *alts: str) -> str:
        """A short id for a picture; alts are tried when the first URL gives nothing
        (a track's own art often fails where its album's or playlist's works)."""
        urls = tuple(dict.fromkeys(u for u in (url, *alts) if u))
        if not urls:
            return ""
        k = hashlib.sha1("\n".join(urls).encode()).hexdigest()[:12]
        with self.lock:
            new = k not in self.art_urls
            self.art_urls[k] = urls
            if new:   # kept across restarts: a chat card saved this morning still gets its cover (16 Dec)
                kept = self.state.setdefault("art", {})
                kept[k] = list(urls)
                while len(kept) > ART_IDS_KEPT:
                    kept.pop(next(iter(kept)))
                self._save()
        return k

    @staticmethod
    def _limit(v, default: int) -> int:
        try:
            return max(1, min(SONOS_VOL_CEIL, int(v)))
        except (TypeError, ValueError):
            return default

    def vol_default(self) -> int:
        """Every room's limit: the config's sonos_volume_max, else SONOS_VOL_MAX."""
        return self._limit(self.cfg.get("sonos_volume_max", SONOS_VOL_MAX), SONOS_VOL_MAX)

    def room_limits(self) -> dict:
        """The rooms with a limit of their own (config sonos_volume_max_rooms), by name as configured."""
        rooms = self.cfg.get("sonos_volume_max_rooms")
        if not isinstance(rooms, dict):
            return {}
        out = {}
        for name, v in rooms.items():
            if isinstance(name, str) and name.strip() and isinstance(v, (int, float, str)) and str(v).strip().isdigit() and int(v) > 0:
                out[name.strip()] = self._limit(v, 0)
        return out

    def room_cap(self, name: str) -> int:
        """One room's limit."""
        want = (name or "").strip().lower()
        for k, v in self.room_limits().items():
            if k.lower() == want:
                return v
        return self.vol_default()

    def vol_max(self, z: dict | None = None) -> int:
        """A room's group's limit: its loudest-allowed speaker's (the group's slider travel). No room:
        the one the keychain controls."""
        z = z or self.room()
        if not z:
            return self.vol_default()
        return max([self.room_cap(n) for n in self.group_names(z)] or [self.room_cap(z["name"])])

    def limits_line(self) -> str:
        """Every room's limit for Puffs, which keeps it for when the Mac is off: "45;Den=60"."""
        return ";".join([str(self.vol_default())] + [f"{k}={v}" for k, v in self.room_limits().items()
                                                       if ";" not in k and "=" not in k])

    def groups_line(self) -> str:
        """The named groups for Puffs, which keeps them for when the Mac is off (firmware sonos_rooms_logic.h), one a
        line: "upstairs!Den" (every room but), "work=Loft|Den". One with a name or room Puffs can't hold is left out."""
        out = []
        for g in list((self.state.get("groups") or {}).values()):
            name, but = str(g.get("name") or "").strip().lower(), not g.get("rooms")
            rooms = [str(r) for r in (g.get("except") if but else g.get("rooms")) or []]
            if not name or not rooms or len(name.encode()) > 47 or re.search(r"[=!|\n]", name) or any(re.search(r"[|\n]", r) or not r for r in rooms):
                continue
            line = name + ("!" if but else "=") + "|".join(rooms)
            if len("\n".join(out + [line]).encode()) < 1024:
                out.append(line)
        return "\n".join(out)

    # ---- rooms to ask about first (29 Dec: a group asks before it includes one). A group or
    # "everywhere" starts without them, and "Include the Den too?" is asked; only a yes brings one in, once the music
    # plays. The same rule as the keychain's (firmware music.c want_rooms, sonos_direct.c sd_leave_out, sd_bring)
    def ask_first(self) -> list[str] | None:
        """The config's sonos_ask_first, a list of room names; [] none. None: not set (or not readable): then a group
        starts nothing, and they are asked which rooms."""
        got = self.cfg.get("sonos_ask_first")
        if not isinstance(got, list) or not all(isinstance(n, str) and n.strip() and not re.search(r"[|\n]", n) for n in got):
            return None
        return [n.strip() for n in got]

    def ask_first_line(self) -> str | None:
        """For Puffs, which keeps it for when the Mac is off: "Den|Loft"; None: not set, so nothing is sent."""
        got = self.ask_first()
        return None if got is None else "|".join(got)

    # ---- the room music starts on by itself (31 Dec: some speakers play only when they start first and the others are added after).
    # Asked for with others, and nothing goes on there: it leads with nobody else in its group, and they join as soon as it plays. The
    # setting is Puffs' own (firmware first_room.h); what it last said (POST /music/first) is kept here over a restart. No log line has the name
    def _first_load(self) -> None:
        self.first_room, self.first_kept, self.first_noted = None, False, None   # the room, "" none, None: not known; noted: what was logged about it
        try:
            got = json.loads(self.first_path.read_text())["room"]
            if got == "" or first_room_ok(got):
                self.first_room, self.first_kept = got, True
        except (OSError, ValueError, KeyError, TypeError):
            pass

    def first_take(self, body: bytes) -> bool:
        """{"room": name or ""}, from Puffs. False: not that, or not kept (it asks again)."""
        try:
            room = json.loads(body)["room"]
        except (ValueError, KeyError, TypeError):
            return False
        if room != "" and not first_room_ok(room):
            return False
        with self.lock:
            if room == self.first_room and self.first_kept:
                return True
            self.first_room, self.first_kept, self.first_noted = room, False, None
            tmp = self.first_path.with_name(self.first_path.name + ".tmp")
            try:
                self.first_path.parent.mkdir(parents=True, exist_ok=True)
                with os.fdopen(os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600), "w") as f:
                    f.write(json.dumps({"room": room}))
                os.replace(tmp, self.first_path)
                self.first_kept = True
            except OSError as e:
                self.log(f"music: first room: from Puffs, not kept ({type(e).__name__})")
                return False
        self.log("music: first room: " + ("set on Puffs, kept" if room else "none any more"))
        return True

    def _first_note(self, what: str) -> None:
        if self.first_noted != what:
            self.first_noted = what
            self.log("music: first room: " + what)

    def is_first(self, name: str) -> bool:
        """Puffs may have the name without what its screen can't draw (an emoji)."""
        on, plain = self.first_room or "", lambda n: re.sub(r"[\W_]+", " ", n.lower()).strip()
        return bool(on) and (name.lower() == on.lower() or (plain(name) == plain(on) != ""))

    def first_of(self, want: list[dict]) -> dict | None:
        if len(want) < 2 or self.testing():
            return None
        if self.first_room is None:
            self._first_note("not known yet, Puffs hasn't said: started as without it")
        elif self.first_room and self.zones and not any(self.is_first(z["name"]) for z in self.zones):
            self._first_note("not among the rooms now: started as without it")
        return next((z for z in want if self.is_first(z["name"])), None)

    def is_ask_first(self, name: str) -> bool:
        """Not known counts as yes: such a room is never brought along by itself."""
        got = self.ask_first()
        return got is None or name.strip().lower() in {n.lower() for n in got}

    def split_first(self, res: dict, heard: str | None = None) -> dict:
        """resolve's answer without the rooms to ask about first, unless they were named; they're in "asks" then.
        heard: their own words in a call. A model may spell a group out room by room: then only a room in those words
        counts as named."""
        want, named = list(res["zones"]), {n.lower() for n in res.get("named") or []}
        many = len(want) > 1
        for z in self.zones if many and heard else []:   # "upstairs, including the Den", "but not the Den": answered already, whatever the model passed on
            said = heard, [m["name"] for m in self.zones], z["name"], list(self.state.get("groups") or {})
            v = where_said(*said) if self.is_ask_first(z["name"]) else 0
            if not v and self.is_ask_first(z["name"]) and only_said(*said) < 0:   # "upstairs, and leave the Den out"
                v = -1
            if v:
                want = [m for m in want if m["uuid"] != z["uuid"]] + ([z] if v > 0 else [])
                named = named | {z["name"].lower()} if v > 0 else named - {z["name"].lower()}
        if not want:
            raise SonosError("that leaves no rooms")
        res = {**res, "zones": want, "out": []}
        if len(want) > 1 and heard is not None:
            named = {n for n in named if room_heard(heard, n)}
        loose = [z for z in want if z["name"].lower() not in named]
        self.offer, self.first_said = None, heard or ""   # another request: the last question is over
        first = self.ask_first()
        if many and first:   # out as surely as one that is asked about: quiet, before anything starts (leave_out)
            res["out"] = [m["name"] for m in self.zones if self.is_ask_first(m["name"]) and m not in want]
        if not loose or first == []:
            return {**res, "asks": []}
        there = {m["name"].lower() for m in self.zones}
        if first is None or any(n.lower() not in there for n in first):
            self.log("music: ask first: nothing started, " + ("the list isn't set (sonos_ask_first)" if first is None else "one of those rooms isn't there now"))
            raise AskRooms(("the list of rooms to ask about first isn't set up on the Mac" if first is None else
                              "one of the rooms to ask about first can't be seen right now")
                             + ", so no group is started by itself. Ask in one short question which rooms they mean, by name", "Which rooms should I play in?")
        asks = [z for z in loose if self.is_ask_first(z["name"])]
        stay = [z for z in want if z not in asks]
        if not stay:
            them = the_rooms([z["name"] for z in asks])
            if len(asks) == 1:
                self.only_asked = (asks[0]["name"], self.clock())
            raise AskRooms(f"that is only {them}. Ask in one short question whether they mean it, and then name it in room", f"Should I play in {them}?")
        return {**res, "zones": stay, "asks": [z["name"] for z in asks]}

    def only_room(self, room="", rooms=None, except_rooms=None, group_name="", heard: str | None = None, playing_ok=False) -> tuple:
        """The same four, checked before anything starts: when they are one room to ask about first and no other, it
        starts there only if they named it themselves (heard), or said yes to just that. A no to it with a group beside
        it is that group without it. Otherwise raises AskRooms. playing_ok: what plays there may go on."""
        same = room, rooms, except_rooms, group_name
        one = [x for x in rooms or [] if isinstance(x, str) and x.strip()] or [room]
        if group_name or len(one) != 1 or not isinstance(one[0], str) or not one[0].strip() or self.ask_first() == []:
            return same
        if self.phrase(room, rooms, except_rooms) or (self.group_named(one[0]) and not any(m["name"].lower() == one[0].strip().lower() for m in self.topology())):
            return same
        z = self.match_room(one[0])
        if not z or not self.is_ask_first(z["name"]) or (playing_ok and self._state(self.coordinator(self.current(z))) == "PLAYING"):
            return same
        name, asked = z["name"], getattr(self, "only_asked", None)
        if asked and asked[0] == name and self.clock() - asked[1] < 120 and said_yes(heard or ""):
            return same
        names, groups = [m["name"] for m in self.zones], list(self.state.get("groups") or {})
        v = only_said(heard or "", names, name, groups)
        if v > 0:
            return same
        g = group_heard(heard or "", names, groups) if v < 0 else ""
        if g:
            self.log("music: ask first: a no to the one room passed on, the group without it")
            return ("everywhere", [], [name], "") if g == "everywhere" else ("", [], [name], g)
        self.log("music: ask first: nothing started, " + ("they said no to that room" if v < 0 else "that room wasn't clearly named"))
        if v < 0:
            raise AskRooms(f"they said no to {the_rooms([name])}. Ask in one short question which rooms they mean", "Which rooms should I play in?")
        self.only_asked = (name, self.clock())
        raise AskRooms(f"that is only {the_rooms([name])}, and they didn't clearly name it. Ask in one short question whether they mean it, and then name it in room",
                       f"Should I play in {the_rooms([name])}?")

    def spare_here(self, z: dict, named=(), heard: str | None = None) -> tuple[dict, list[str]]:
        """No room was said, or one (named) for what is loaded there: z's group as it is. While it plays, whoever is in it is in on purpose; quiet, the rooms to
        ask about first leave it. (a room of what is left, those that left). Raises when nothing may start."""
        self.topology(fresh=True)
        z = self.current(z)
        c = self.coordinator(z)
        if self._state(c) == "PLAYING":
            return z, []
        res = self.split_first({"zones": [m for m in self.zones if m["coord"] == c["uuid"]], "named": list(named)}, heard)
        if {m["uuid"] for m in res["zones"]} == {m["uuid"] for m in self.zones if m["coord"] == c["uuid"]}:
            return z, []
        self.leave_out(res["asks"], res["zones"], res["out"])
        for m in res["zones"]:                   # one they added themselves ("everywhere, even the Den")
            if m["coord"] != c["uuid"]:
                self.join(m, self.coordinator(self.zone(next(x["name"] for x in res["zones"] if x["coord"] == c["uuid"]))))
                self.zones_at = 0
        self.topology(fresh=True)
        stay = [m for m in self.zones if m["uuid"] in {x["uuid"] for x in res["zones"]}]
        return next((m for m in stay if m["uuid"] == z["uuid"]), None) or stay[0], res["asks"]

    def leave_out(self, names: list[str], want: list[dict], out=()) -> None:
        """Each of these rooms that sits in a group with a wanted one leaves it (the lead handed on first), and stands
        still. One apart is left alone. No volume. out: those they said no to themselves. Raises NotGrouped when that isn't sure: nothing may start."""
        try:
            for n in [*names, *out]:
                self._leave_out(n, {z["uuid"] for z in want})
        except SonosError as e:
            self.log("music: ask first: couldn't be taken out, nothing started")
            raise NotGrouped(f"the speakers didn't confirm that {the_rooms([*names, *out])} is out of the group, so nothing was started") from e
        finally:
            self.zones_at = 0
        if names:
            self.topology(fresh=True)
            self.log("music: ask first: left out")

    def keep_apart(self, names: list[str], want: list[dict], out=()) -> list[str]:
        """leave_out for new music, which another room can lead: the rooms that couldn't be confirmed out, for form_group. It never fails."""
        try:
            self.leave_out(names, want, out)
            return []
        except NotGrouped:
            self.log("music: ask first: the others play apart from it")
            return [*names, *out]

    def _leave_out(self, name: str, want: set) -> None:
        zones = {m["uuid"]: m for m in self._ask([m["ip"] for m in self.zones])}   # as they say now, never as remembered
        z = next((m for m in zones.values() if m["name"] == name), None)
        if not z:
            raise SonosError("not there")
        ours = [m for m in zones.values() if m["coord"] == z["coord"]]
        stay = [m for m in ours if m["uuid"] in want and m["uuid"] != z["uuid"]]
        if not stay:
            return
        lead = z["coord"]
        if lead == z["uuid"]:
            lead = self.pick_lead(stay)["uuid"]
            try:
                self.soap(z["ip"], "AVTransport", "DelegateGroupCoordinationTo",
                          [("InstanceID", 0), ("NewCoordinator", lead), ("RejoinGroup", 1)], timeout=6.0)
            except SonosError:
                pass                          # looked at next
            if not self._leads(zones[lead], 5.0):
                raise SonosError("the lead wasn't handed on")
        for act in ("BecomeCoordinatorOfStandaloneGroup", "Pause"):   # paused at once: it may go on with its own old queue
            try:
                self.soap(z["ip"], "AVTransport", act, [("InstanceID", 0)])
            except SonosError:
                pass                          # refused when nothing plays
        for _ in range(20):                   # the leader's own list is without it (the sound goes where that says), and it says so itself
            of = self._ask([zones[lead]["ip"]])
            if any(m["uuid"] == lead == m["coord"] for m in of) and not any(m["uuid"] == z["uuid"] and m["coord"] == lead for m in of) \
                    and [m["uuid"] for m in self._ask([z["ip"]]) if m["coord"] == z["uuid"]] == [z["uuid"]]:
                break
            self.sleep(0.25)
        else:
            raise SonosError("it didn't leave")
        self._hush(z)

    def _leads(self, z: dict, secs: float) -> bool:
        """It says itself that it leads."""
        for _ in range(int(secs / 0.25)):
            if any(m["uuid"] == z["uuid"] == m["coord"] for m in self._ask([z["ip"]])):
                return True
            self.sleep(0.25)
        return False

    def _agree(self, ask: list[dict], members: set, lead: str) -> None:
        """Every speaker of ask says that exactly members follow lead."""
        for _ in range(20):
            if all({m["uuid"] for m in self._ask([z["ip"]]) if m["coord"] == lead} == members for z in ask):
                return
            self.sleep(0.25)
        raise SonosError("they don't agree")

    def _state(self, z: dict) -> str:
        return self.soap(z["ip"], "AVTransport", "GetTransportInfo", [("InstanceID", 0)]).get("CurrentTransportState") or ""

    def _hush(self, z: dict) -> None:
        still = 0
        for _ in range(12):
            st = self._state(z)
            quiet = st in ("STOPPED", "PAUSED_PLAYBACK", "NO_MEDIA_PRESENT")
            still = still + 1 if quiet else 0
            if still == 2:
                return
            if st and not quiet:
                for act in ("Pause", "Stop"):
                    try:
                        self.soap(z["ip"], "AVTransport", act, [("InstanceID", 0)])
                        break
                    except SonosError:
                        continue              # (a stream can't be paused)
            self.sleep(0.5)
        raise SonosError("it still plays")

    def offer_rooms(self, names: list[str], by: str, room: str = "") -> None:
        """The question is asked: by "puffs" (the keychain starts the music and brings them in) or "mac"; room: one that plays."""
        self.offer = {"rooms": list(names), "by": by, "room": room, "at": self.clock(), "said": self.first_said} if names else None

    def ask_include(self, asks: list[str], now: dict) -> str:
        """The question to say after what plays; the offer is open from here."""
        them = the_rooms(asks)
        self.offer_rooms(asks, "mac", ((now.get("formed") or {}).get("lead") or self.room() or {}).get("name", ""))
        self.log("music: ask first: asked")
        return f" I left out {them}. Include {them} too?"

    def offer_open(self) -> dict | None:
        o = getattr(self, "offer", None)
        if o and self.clock() - o["at"] > OFFER_S:
            self.log("music: ask first: no answer, left out")
            o = self.offer = None
        return o

    def clear_answer(self, yes: bool, heard: str) -> str:
        """Their yes or no to that question, by their own words only: "" clear, else what to say. Anything less than a clear yes keeps the
        room out (30 Dec: a yes only the model heard let it in); asked once more, then it is over. A no nobody heard changes nothing."""
        o = self.offer_open()
        if not o:
            return ""                        # said by who answers it
        same = yes and heard.strip() == (o.get("said") or "").strip()   # the request itself, said before the question
        own = not same and lets_in(heard, o["rooms"]) if yes else said_no(heard)
        self.log(f"music: ask first: {'yes' if yes else 'no'}, " + ("in their own words" if own else "only from the model, so it stays out" if heard else
                                                                 "their words weren't heard, so it stays out"))
        if own or (not yes and not heard):
            return ""
        them = the_rooms(o["rooms"])
        if yes and not o.get("again"):
            o["again"] = True
            return f"Not added: that wasn't a clear yes in their own words. The music goes on without {them}. Ask once more, exactly: Include {them} too?"
        if yes:
            self.offer = None
        return f"That wasn't a clear answer, so {them} stays out and the music goes on. Say only: OK."

    def answer_first(self, yes: bool) -> str:
        """Their yes or no to "Include the Den too?", for music the Mac started."""
        o, self.offer = self.offer_open(), None
        if not o:
            return "No room waits for an answer now. Nothing changed."
        self.log(f"music: ask first: {'yes' if yes else 'no'}")
        return " ".join(self.bring(n, o["room"]) for n in o["rooms"]) if yes else "OK, it stays out."

    def _level(self, z: dict) -> int:
        """Its volume; raises when it doesn't tell (never 0 for that)."""
        v = self.soap(z["ip"], "RenderingControl", "GetVolume", [("InstanceID", 0), ("Channel", "Master")]).get("CurrentVolume")
        if v is None or not str(v).strip().isdigit():
            raise SonosError("it doesn't tell its volume")
        return int(v)

    # A room that joins music that plays comes in at the group's volume, the number the ring shows, not at what it was last
    # at (31 Dec; the keychain's own: sonos_direct.c join_level). Set before it joins, within its own limit; the others
    # keep theirs. A start's rooms (form_group) only when what plays goes on, never for new music.
    def ring_level(self, c: dict) -> int | None:
        """What c's group is at while it plays; no answer: its last known, -1 none. None: it doesn't play."""
        if self._state(c) not in ("PLAYING", "TRANSITIONING"):
            return None
        known = self.__dict__.setdefault("rings", {})
        try:
            if sum(m["coord"] == c["uuid"] for m in self.zones) > 1:
                v = int(self.soap(c["ip"], "GroupRenderingControl", "GetGroupVolume", [("InstanceID", 0)])["CurrentVolume"])
            else:
                v = self._level(c)
            known[c["uuid"]] = v
        except (SonosError, KeyError, ValueError):
            pass
        return known.get(c["uuid"], -1)

    def _set_level(self, z: dict, v: int) -> None:
        self.soap(z["ip"], "RenderingControl", "SetVolume", [("InstanceID", 0), ("Channel", "Master"), ("DesiredVolume", v)])

    def come_in(self, z: dict, to: dict, level: int | None = None) -> None:
        """z joins to's group at level (ring_level, read once for several; None: it doesn't play, the volume stays). Raises
        NotLevel when it may be louder than the music, so it doesn't join; what it was at is put back when it didn't."""
        had = None if level is None else self._to_level(z, level)
        try:
            self.join(z, to)
        except SonosError:
            self._level_back(z, had)
            raise

    def _to_level(self, z: dict, level: int) -> int | None:
        """z at level, within its own limit. What it was at, None: that already. Raises NotLevel, and it is as it was."""
        had = None
        try:
            want, own = self.vol_clamp(level, z["name"]), self._level(z)
            if level < 0:
                raise SonosError("the group doesn't tell its volume")
            if own != want:
                had = own
                self._set_level(z, want)
                if self._level(z) > want:
                    raise SonosError("not down")
        except SonosError as e:
            self._level_back(z, had)
            raise NotLevel(str(e)) from None
        return had

    def _level_back(self, z: dict, had: int | None) -> None:
        if had is not None:
            try:
                self._set_level(z, had)
            except SonosError:
                pass

    # form_group's rooms may come in long after they were asked: what they were at goes back only once nobody asks them any more
    def _lead_level(self, lead: dict) -> int | None:
        """ring_level; -1 too when it doesn't say whether it plays."""
        try:
            return self.ring_level(lead)
        except SonosError:
            return -1

    def _late_level(self, z: dict, lead: dict, level: int) -> None:
        had, was = self._to_level(z, level), self.levels.get(z["uuid"])
        if had is None:
            return
        if was and had == was["set"]:         # asked again: its own is the first one; else somebody has turned it since
            had = was["had"]
        self.levels[z["uuid"]] = {"z": z, "had": had, "set": self.vol_clamp(level, z["name"]), "lead": lead, "of": self.forming}

    def _levels_in(self, late: list[dict], lead: dict) -> None:
        out = {m["uuid"] for m in late}
        for u, w in list(self.levels.items()):
            if u not in out and w["lead"]["uuid"] == lead["uuid"]:
                self.levels.pop(u, None)

    def _levels_back(self, of: int | None = None) -> None:
        """Who was set and never came: back to its own, unless somebody has turned it since. of: that request's only."""
        for u, w in list(self.levels.items()):
            if of is not None and w["of"] != of or self.levels.pop(u, None) is None:
                continue
            of_now = self._ask([w["lead"]["ip"], w["z"]["ip"], *(m["ip"] for m in self.zones)])
            if not of_now or any(m["uuid"] == u and m["coord"] == w["lead"]["uuid"] for m in of_now):
                continue                      # in by now; or nobody says, and it could play there, louder than the rest
            try:
                if self._level(w["z"]) != w["set"]:
                    continue
            except SonosError:
                pass
            self._level_back(w["z"], w["had"])

    def bring(self, name: str, room: str) -> str:
        """name joins the music in room, if that still plays: at its volume, set first and read back. Never unmuted."""
        said = lambda log, text: (self.log(f"music: ask first: {log}"), text)[1]  # noqa: E731
        try:
            self.topology(fresh=True)
            z, w = self.zone(name), self.zone(room)
            if not z or not w:
                raise SonosError("not there")
            c = self.coordinator(w)
            if self._state(c) != "PLAYING":
                return said("not added, the music has stopped", f"That music has stopped, so nothing changed in {name}.")
            ours = [m for m in self.zones if m["coord"] == c["uuid"]]
            if z["coord"] != c["uuid"]:
                if self.tv_on(z):
                    return said("not added, its TV is on", f"The TV is on in {name}, so it was left alone.")
                try:
                    self.come_in(z, c, self.ring_level(c))
                except NotLevel:
                    return said("not added, its volume wasn't confirmed", f"Not added: the volume in {name} couldn't be checked.")
                self._agree(ours + [z], {m["uuid"] for m in ours} | {z["uuid"]}, c["uuid"])
            return said("it joined", f"{name} plays along now, at the same volume.")
        except SonosError:
            return said("it didn't join", f"{name} didn't join: the speakers didn't confirm it.")
        finally:
            self.zones_at = 0

    def vol_clamp(self, v, name: str = "") -> int:
        return max(0, min(self.room_cap(name), int(v)))

    def volume(self, z: dict) -> int:
        try:
            c = self.coordinator(z)
            if len(self.group_names(z)) > 1:
                return int(self.soap(c["ip"], "GroupRenderingControl", "GetGroupVolume", [("InstanceID", 0)])
                           .get("CurrentVolume") or 0)
            return int(self.soap(z["ip"], "RenderingControl", "GetVolume",
                                 [("InstanceID", 0), ("Channel", "Master")]).get("CurrentVolume") or 0)
        except (SonosError, ValueError):
            return 0

    def now_playing(self, z: dict | None = None) -> dict:
        z = z or self.room()
        if not z:
            return {"ok": False, "room": "", "state": "stopped", "title": "", "error": "No Sonos speakers found"}
        c = self.coordinator(z)
        try:
            live = self.poll(c)
            self.note_enqueued(c, live)
        except SonosError:
            live = self.live.get(c["coord"], {})
        shuffle, repeat = MODE_FLAGS.get(live.get("mode", "NORMAL"), (False, "off"))
        container = live.get("container", "")
        return {"ok": True, "room": z["name"], "group": self.group_names(z), "state": (live.get("state", "stopped") if live.get("state") != "playing" or self.plays_music(live) else "stopped"),
                "title": live.get("title", ""), "artist": live.get("artist", ""), "album": live.get("album", ""),
                "container": container, "kind": live.get("kind", ""), "service": live.get("service", ""),
                "art": self.art_id(live.get("art", ""), self.recent_art(container, live.get("album", ""))),
                "shuffle": shuffle, "repeat": repeat,
                "volume": self.volume(z), "members": self.members(z),
                "rooms_label": rooms_label(self.group_of(z)), "svc": live.get("svc", ""),
                "pos": live.get("pos", 0), "dur": live.get("dur", 0)}

    def members(self, z: dict) -> list[dict]:
        """Every speaker in z's group with its own volume, for the Volume panel."""
        out = []
        for m in self.zones:
            if m["coord"] != z["coord"]:
                continue
            try:
                v = int(self.soap(m["ip"], "RenderingControl", "GetVolume",
                                  [("InstanceID", 0), ("Channel", "Master")]).get("CurrentVolume") or 0)
            except SonosError:
                v = 0
            out.append({"name": m["name"], "volume": v, "max": self.room_cap(m["name"])})
        return out

    def speaker_volume(self, name: str, v: int) -> int:
        """One speaker's own volume, inside a group or not."""
        m = self.zone(name)
        if not m:
            raise SonosError(f"no room called {name}")
        cap = self.room_cap(m["name"])   # that speaker's own limit, right before the speaker call; set higher: down from there
        if int(v) > cap:
            v = vol_from(int(v), int(self.soap(m["ip"], "RenderingControl", "GetVolume", [("InstanceID", 0), ("Channel", "Master")])
                                     .get("CurrentVolume") or 0), cap)
        else:
            v = self.vol_clamp(v, m["name"])
        self.soap(m["ip"], "RenderingControl", "SetVolume", [("InstanceID", 0), ("Channel", "Master"), ("DesiredVolume", v)])
        return v

    def toggle_room(self, name: str, want: bool | None = None) -> dict:
        """Speakers page (multi-select): a room joins the music, or leaves it. The last room
        never leaves; it pauses instead. want: in (True) or out, exactly; it is so already: nothing is sent.
        Returns now_playing after."""
        z = self.zone(name)
        if not z:
            raise SonosError(f"no room called {name}")
        cur = self.room() or z
        group = [m for m in self.zones if m["coord"] == cur["coord"]]
        joining, music = z["coord"] != cur["coord"], cur["coord"]
        if want is not None and want != joining:
            return self.now_playing(self.room())
        if joining:
            c = self.coordinator(cur)
            self.come_in(z, c, self.ring_level(c))
        elif len(group) == 1:
            self._avt(z, "Pause")
            return self.now_playing(z)
        else:
            # it leaves; if it led the group, Sonos hands the music to one of the others
            self.soap(z["ip"], "AVTransport", "BecomeCoordinatorOfStandaloneGroup", [("InstanceID", 0)])
            if cur["name"] == z["name"]:
                stay = next(m for m in group if m["name"] != z["name"])
                self.state["room"] = stay["name"]
                self._save()
        # Sonos reports the new grouping a moment later: read it again until it shows (250 ms,
        # up to 8 times; this request's own thread waits, the bridge's others don't), so the
        # ticks follow the real groups (11 Dec)
        others = [m["uuid"] for m in group if m["uuid"] != z["uuid"]]
        for _ in range(8):
            self.zones_at = 0
            zones = {m["uuid"]: m for m in self.topology(fresh=True)}
            me = zones.get(z["uuid"])
            if not me:
                break
            if joining and me["coord"] == music:
                break
            # left: it leads itself, and no one who stayed still follows it (it may have led them)
            if not joining and me["coord"] == me["uuid"] and all(
                    zones.get(u, {}).get("coord") != z["uuid"] for u in others):
                break
            self.sleep(0.25)
        return self.now_playing(self.room())

    def rooms(self) -> list[dict]:
        zones = self.topology()
        sel = self.room()
        out = []
        for z in zones:
            live = self.live.get(z["coord"], {})
            playing = self.plays_music(live)
            line = (live.get("container") or live.get("title") or "Playing") if playing else "Idle"
            lead = self.coordinator(z)["name"] if z["coord"] != z["uuid"] else ""
            if lead and playing:
                line = f"Playing with {lead}"
            elif playing:
                line = f"Playing · {line}"
            out.append({"name": z["name"], "playing": playing, "line": line, "with": lead,
                        "selected": bool(sel and z["coord"] == sel["coord"])})   # in the group the keychain controls
        return out

    @staticmethod
    def plays_music(live: dict) -> bool:
        return live.get("state") == "playing" and is_music(live.get("uri", ""), live.get("track_uri", ""))

    silent_test = None   # puffs_sonos_test.Keeper, set by the bridge

    def testing(self) -> bool:
        return self.silent_test is not None and self.silent_test.busy()

    def any_playing(self) -> bool:
        return not self.testing() and any(self.plays_music(v) and self.clock() - v.get("at", 0) < 60 for v in self.live.values())

    def everywhere(self) -> bool:
        return bool(self.zones) and len({z["coord"] for z in self.zones}) == 1 and len(self.zones) > 1

    # ---- recents
    def note_enqueued(self, c: dict, live: dict):
        """A new playlist or album on a speaker: put it first in recents."""
        uri, meta = live.get("enq_uri", ""), live.get("enq_meta", "")
        if self.testing() or parse_didl(meta).get("title", "").startswith("Restored queue "):   # the silent test's: nobody's music
            self.enqueued[c["coord"]] = uri
            return
        if not uri or self.enqueued.get(c["coord"]) == uri:
            return
        self.enqueued[c["coord"]] = uri
        d = parse_didl(meta)
        title = d.get("title") or ""
        if not title:
            return
        live["container"] = title
        live["kind"] = kind_of(uri, d.get("class", ""))
        live["service"] = service_of(uri, meta)
        self.add_recent({"title": title, "kind": live["kind"], "service": live["service"],
                         "art": self.full_art(d.get("art", ""), c["ip"]) or live.get("art", ""),
                         "uri": uri, "meta": meta, "t": self.clock(),
                         "room": c["name"], "room_uuid": c["uuid"],    # where it played (11 Dec)
                         "group": self.group_of(c)})                   # and every room with it (11:16)
        self.later(2.0, lambda: self.keep_tracks(c, uri))   # once Sonos has filled the queue

    def keep_tracks(self, c: dict, uri: str):
        """Save the songs Sonos queued for this album or playlist with its Recent entry: some
        households' speakers refuse to queue an Apple Music album again (UPnP 800, 11 Dec), but
        the songs themselves can be queued one by one."""
        try:
            tracks = self.queue_tracks(c)
        except SonosError:
            return
        if not tracks:
            return
        with self.lock:
            for r in self.state["recents"]:
                if r.get("uri") == uri:
                    r["tracks"] = tracks
                    self._save()
                    self.log(f"music: kept {len(tracks)} songs of \"{r['title']}\" for replay")
                    break

    def queue_tracks(self, c: dict) -> list[list[str]]:
        """[uri, DIDL] for each streamed song in the coordinator's queue (at most TRACKS_MAX)."""
        out = self.soap(self.coordinator(c)["ip"], "ContentDirectory", "Browse",
                        [("ObjectID", "Q:0"), ("BrowseFlag", "BrowseDirectChildren"), ("Filter", "*"),
                         ("StartingIndex", 0), ("RequestedCount", TRACKS_MAX), ("SortCriteria", "")], timeout=3.0)
        return tracks_from_queue(out.get("Result", ""))

    def add_recent(self, entry: dict):
        with self.lock:
            rec = [r for r in self.state["recents"] if r.get("uri") != entry["uri"]
                   and r.get("title", "").lower() != entry["title"].lower()]
            entry["id"] = hashlib.sha1(entry["uri"].encode()).hexdigest()[:10]
            self.state["recents"] = ([entry] + rec)[:RECENTS_MAX]
            self._save()
        self.log(f"music: recent {entry['kind']} \"{entry['title']}\" ({entry['service']})")

    def favorites(self) -> list[dict]:
        z = self.room() or (self.zones[0] if self.zones else None)
        if not z:
            return []
        out = self.soap(z["ip"], "ContentDirectory", "Browse",
                        [("ObjectID", "FV:2"), ("BrowseFlag", "BrowseDirectChildren"),
                         ("Filter", "dc:title,res,dc:creator,upnp:albumArtURI,r:resMD"), ("StartingIndex", 0),
                         ("RequestedCount", 60), ("SortCriteria", "")], timeout=3.0)
        try:
            root = ET.fromstring(out.get("Result", ""))
        except ET.ParseError:
            return []
        favs = []
        for el in root:
            if local(el.tag) != "item":
                continue
            uri, md = child_text(el, "res"), child_text(el, "resMD")
            if not uri:
                continue
            inner = parse_didl(md)
            favs.append({"title": child_text(el, "title"), "uri": uri, "meta": md,
                         "kind": kind_of(uri, inner.get("class", "")), "service": service_of(uri, md),
                         "art": self.full_art(child_text(el, "albumArtURI"), z["ip"]), "t": 0})
        return favs

    def recent_art(self, *titles: str) -> str:
        """The art of a recent playlist or album with one of these names: a fallback picture."""
        want = {t.strip().lower() for t in titles if t and t.strip()}
        for r in self.state["recents"]:
            if r.get("art") and r.get("title", "").strip().lower() in want:
                return r["art"]
        return ""

    def recents(self) -> list[dict]:
        if not self.state["recents"]:
            try:
                favs = self.favorites()
            except SonosError:
                favs = []
            if favs:
                for f in reversed(favs):
                    f["id"] = hashlib.sha1(f["uri"].encode()).hexdigest()[:10]
                self.state["recents"] = favs[:RECENTS_MAX]
                self._save()
                self.log(f"music: recents seeded with {len(favs)} Sonos favorites")
        return self.state["recents"]

    def find(self, query: str) -> dict | None:
        """A recent (or favorite) by its name, loosely: "dance party" finds "Kids Dance Party"."""
        q = re.sub(r"\b(the|my|playlist|album|please|on|apple music|spotify)\b", " ", (query or "").lower())
        words = [w for w in re.findall(r"[a-z0-9']+", q) if w]
        if not words:
            return None
        pool = list(self.recents())
        try:
            pool += [f for f in self.favorites() if f["uri"] not in {p["uri"] for p in pool}]
        except SonosError:
            pass
        best, score = None, 0
        for r in pool:
            name = r.get("title", "").lower()
            s = sum(1 for w in words if w in name)
            if name == " ".join(words):
                s += 10
            if s > score:
                best, score = r, s
        return best if score >= max(1, (len(words) + 1) // 2) else None

    # ---- doing things
    def _avt(self, z: dict, action: str, args=None):
        # AddURIToQueue on a streaming playlist takes the speaker a few seconds (it asks the service):
        # the 2 s default gave up three times running (19 Dec), so it gets QUEUE_ADD_TIMEOUT
        t = QUEUE_ADD_TIMEOUT if action == "AddURIToQueue" else SOAP_TIMEOUT
        return self.soap(self.coordinator(z)["ip"], "AVTransport", action, [("InstanceID", 0)] + (args or []), timeout=t)

    def current(self, z: dict) -> dict:
        """z as the speakers have it right now: groups change from the Sonos app at any time, and
        queue and transport calls only work on the group's coordinator (a member says no)."""
        self.topology(fresh=True)
        return next((x for x in self.zones if x["uuid"] == z["uuid"]), z)

    def play_entry(self, entry: dict, z: dict):
        """Play a recent or favorite the way the Sonos app replays a favorite."""
        try:
            self._play_entry(entry, z)
        except SonosError as e:
            if "didn't answer" not in str(e):   # the speaker said no: name the service, if it's one
                e.service = service_name(entry.get("uri", ""), entry.get("meta", ""))
            raise

    def _play_entry(self, entry: dict, z: dict):
        z = self.current(z)
        c = self.coordinator(z)
        self.log(f"music: replay \"{entry.get('title', '')}\" in {z['name']}"
                 + (f" (its group's leader: {c['name']})" if c is not z else ""))
        uri, meta = entry["uri"], entry.get("meta", "")
        if kind_of(uri) == "station" or not uri.startswith(("x-rincon-cpcontainer:", "file:", "x-file-cifs:")):
            self._avt(z, "SetAVTransportURI", [("CurrentURI", uri), ("CurrentURIMetaData", meta)])
        else:
            # added FIRST, and only then the old songs go: if the speaker refuses it the queue is
            # left as it was (11 Dec: clearing first left it empty, and Play had nothing to play)
            def add(u, m):
                r = self._avt(z, "AddURIToQueue", [("EnqueuedURI", u), ("EnqueuedURIMetaData", m),
                                                   ("DesiredFirstTrackNumberEnqueued", 0), ("EnqueueAsNext", 0)])
                return int(r.get("FirstTrackNumberEnqueued") or 1)
            try:
                first = add(uri, meta)
            except SonosError as e:
                # no answer is no refusal: that list may still go in, and another form on top would be a second order, late
                # (30 Dec: a silent speaker was asked four times, 40 s, long after Puffs had given up)
                if "didn't answer" in str(e):
                    raise
                first, last = 0, e
                for k, alt in enumerate(queue_alts(uri, meta, self.accounts.get("204"))):
                    self.log(f"music: replay: {e}; trying the queueable form {k + 1} of that link")
                    try:
                        first = add(*alt)
                        break
                    except SonosError as e2:
                        if "didn't answer" in str(e2):
                            raise
                        last = e2
                if not first and entry.get("tracks"):   # its songs, one by one
                    self.log(f"music: replay: {last}; queueing its {len(entry['tracks'])} songs instead")
                    try:
                        first = add(*entry["tracks"][0])
                        rest = entry["tracks"][1:]
                        if rest:   # the first plays at once; the rest go in behind it
                            self.later(0.5, lambda: self.add_rest(z, rest))
                    except SonosError as e4:
                        last = e4
                if not first:   # the same album or playlist saved in Sonos Favorites plays as Sonos stored it
                    fav = self.favorite_like(entry)
                    if fav:
                        self.log(f"music: replay: {last}; playing the Sonos Favorite \"{fav['title']}\" instead")
                        try:
                            first = add(fav["uri"], fav.get("meta", ""))
                        except SonosError as e3:
                            last = e3
                if not first:
                    raise last
            if first > 1:   # the songs that were there before
                self._avt(z, "RemoveTrackRangeFromQueue", [("UpdateID", 0), ("StartingIndex", 1), ("NumberOfTracks", first - 1)])
            self._avt(z, "SetAVTransportURI", [("CurrentURI", f"x-rincon-queue:{c['uuid']}#0"),
                                               ("CurrentURIMetaData", "")])
            self._avt(z, "Seek", [("Unit", "TRACK_NR"), ("Target", 1)])
        self._avt(z, "Play", [("Speed", 1)])
        entry = dict(entry, t=self.clock(), room=c["name"], room_uuid=c["uuid"], group=self.group_of(c))
        self.add_recent(entry)
        self.enqueued[c["coord"]] = uri

    def add_rest(self, z: dict, tracks: list):
        n = 0
        for u, m in tracks:
            try:
                self._avt(z, "AddURIToQueue", [("EnqueuedURI", u), ("EnqueuedURIMetaData", m),
                                               ("DesiredFirstTrackNumberEnqueued", 0), ("EnqueueAsNext", 0)])
                n += 1
            except SonosError as e:
                self.log(f"music: replay: song {n + 2} not queued: {e}")
                break
        self.log(f"music: replay: {n + 1} songs queued")

    def learn_account(self, track_uri: str):
        """The account number (sn) Sonos uses for a service now, from a track it reports playing."""
        sid = re.search(r"[?&]sid=(\d+)", track_uri or "")
        sn = re.search(r"[?&]sn=(\d+)", track_uri or "")
        if sid and sn:
            self.accounts[sid.group(1)] = sn.group(1)

    def favorite_like(self, entry: dict) -> dict | None:
        """A Sonos Favorite for the same album or playlist (same catalogue id, else the same title)."""
        try:
            favs = self.favorites()
        except SonosError:
            return None
        ident = re.search(r"(?:album|playlist)%3a([^?&]+)", entry.get("uri", ""))
        for f in favs:
            if ident and ident.group(0) in f["uri"]:
                return f
        t = (entry.get("title") or "").strip().lower()
        return next((f for f in favs if t and f["title"].strip().lower() == t), None)

    def queue_length(self, z: dict) -> int:
        r = self.soap(self.coordinator(z)["ip"], "ContentDirectory", "Browse",
                      [("ObjectID", "Q:0"), ("BrowseFlag", "BrowseDirectChildren"), ("Filter", "dc:title"),
                       ("StartingIndex", 0), ("RequestedCount", 1), ("SortCriteria", "")])
        return int(r.get("TotalMatches") or 0)

    def sure_plays(self, z: dict) -> None:
        """Play was taken: if the speaker still stands there with it loaded, one more. (30 Dec: loaded, and it never started.)"""
        still = 0
        for _ in range(10):
            try:
                st = self._state(self.coordinator(self.current(z)))
            except SonosError:
                st = ""
            if st == "PLAYING":
                return
            still = still + 1 if st in ("STOPPED", "PAUSED_PLAYBACK") else 0
            if still == 3:
                self.log("music: loaded and standing still: Play once more")
                try:
                    self._avt(z, "Play", [("Speed", 1)])
                except SonosError:
                    pass
                return
            self.sleep(0.4)

    def play_group(self, z: dict):
        """Play (on the group's coordinator, as it is now). If the speaker has nothing loaded (UPnP 701; 11 Dec every Play said 500 after
        a replay emptied the queue): back to its queue if that has songs, else the newest Recent."""
        z = self.current(z)
        formed = self.first_quiet(z)
        z = formed["lead"] if formed else z
        try:
            self._avt(z, "Play", [("Speed", 1)])
            if formed:
                self.later(0.0, lambda: self.first_go(formed))
            return
        except SonosError as e:
            first = e
            if formed:
                self.first_back(formed)
        if self.queue_length(z) > 0:
            self.log("music: play: nothing was loaded; back to the queue")
            c = self.coordinator(z)
            self._avt(z, "SetAVTransportURI", [("CurrentURI", f"x-rincon-queue:{c['uuid']}#0"), ("CurrentURIMetaData", "")])
            self._avt(z, "Play", [("Speed", 1)])
            return
        recent = self.recents()
        if not recent:
            raise first
        self.log(f"music: play: nothing loaded and the queue is empty; playing \"{recent[0]['title']}\"")
        self.play_entry(recent[0], z)

    def first_quiet(self, z: dict) -> dict | None:
        """Play on what z's group has loaded: the room that starts by itself takes the lead there, alone (first_go lets the others in)."""
        want = [m for m in self.zones if m["coord"] == z["coord"]]
        formed = self.form_group(want, goes_on=True, by_itself=True) if self.first_of(want) else {}
        return formed if "wait" in formed else None

    def loaded(self, c: dict, live: dict) -> bool:
        """Something a Play would continue: music (not a TV, not line-in), and a queue that has songs."""
        uri = live.get("uri", "")
        if not is_music(uri):
            return False
        if uri.startswith("x-rincon-queue:"):
            try:
                return self.queue_length(c) > 0
            except SonosError:
                return False
        return True

    def resume(self, room: str = "", formed=False, heard: str | None = None) -> dict:
        """A bare "play some music" or "resume" (16 Dec: it started Spotify in the Bedroom when
        they only wanted Play on what the Spotify app had going). Play goes to the coordinator of the
        group that has something loaded, as that group is: the named room's group, else the one
        playing or that played last, else the selected room's. Nothing is queued, replaced or
        regrouped. Only when nothing is loaded anywhere does it fall back to play_group (the queue,
        then the newest Recent). now["resumed"] says which happened.
        formed: that group was just made for this (form_group's own answer: a first room may wait for the others). heard: their own words (split_first)."""
        self.topology(fresh=True)
        if room:
            z = self.zone(room)
            if not z:
                raise SonosError(f"no room called {room}")
            heads = [self.coordinator(z)]
        else:
            heads = [z for z in self.zones if z["uuid"] == z["coord"]]
        lives = {}
        for c in heads:
            try:
                lives[c["coord"]] = self.poll(c)
            except SonosError:
                lives[c["coord"]] = self.live.get(c["coord"], {})
        sel = self.room()
        last = self.state.get("last_group", "")
        heads.sort(key=lambda c: (lives[c["coord"]].get("state") != "playing",
                                  -lives[c["coord"]].get("played_at", 0), c["coord"] != last,
                                  not (sel and sel["coord"] == c["coord"])))
        c = next((h for h in heads if self.loaded(h, lives[h["coord"]])), None)
        if not c:   # nothing loaded anywhere: as before
            z = self.zone(room) if room else sel
            if not z:
                raise SonosError("No Sonos speakers found")
            z, asks = (z, []) if formed else self.spare_here(z, [z["name"]] if room else [], heard)
            self.log("music: resume: nothing loaded anywhere; playing as before")
            self.play_group(z)
            now = self.now_playing(z)
            now["resumed"], now["asks"] = False, asks
            return now
        z = sel if sel and sel["coord"] == c["coord"] else c
        asks = []
        if not formed:
            z, asks = self.spare_here(z, [self.zone(room)["name"]] if room else [], heard)
            c = self.coordinator(z)
        if not sel or z["uuid"] != sel["uuid"]:
            self.select(z["name"])   # the keychain follows it (its chip and controls); no regroup
        alone = formed if isinstance(formed, dict) and "wait" in formed else None if formed else self.first_quiet(c)
        if alone:
            z = c = alone["lead"]
        try:
            self._avt(c, "Play", [("Speed", 1)])
        except SonosError:
            if alone:
                self.first_back(alone)
            raise
        if alone:
            alone = self.first_go(alone)
            z = c = alone["lead"]
        else:
            self.sure_plays(c)
        self.log(f"music: resume: Play on {rooms_label(self.group_of(c))}")
        now = self.now_playing(z)
        if alone:
            now["formed"] = alone
        now["resumed"], now["asks"] = True, asks
        return now

    def set_volume(self, z: dict, v: int, drag: int = 0, came: int = -1):
        """The group's volume (or one room's). drag, came: the keychain's drag it belongs to, and the group's volume as that began."""
        if len(self.group_names(z)) > 1:
            v = max(0, int(v) if came >= 0 else min(self.vol_max(z), int(v)))
            self.vol_rooms([m for m in self.zones if m["coord"] == z["coord"]], v, drag=drag, came=came)
            return v
        if came >= 0:                            # one room, moved: up from where it is, not from an old number
            self.vol_rooms([z], max(0, int(v)), drag=drag, came=came)
            return v
        cap = self.room_cap(z["name"])
        # the room's limit, right before the speaker call; past it, a room set higher in the Sonos app goes down from
        # where it is, never to the limit (firmware sp_vol_from)
        v = vol_from(int(v), self.volume(z), cap) if int(v) > cap else self.vol_clamp(v, z["name"])
        self.soap(z["ip"], "RenderingControl", "SetVolume",
                  [("InstanceID", 0), ("Channel", "Master"), ("DesiredVolume", v)])
        return v

    BALANCE_S = 60

    def vol_rooms(self, ms: list[dict], target: int = 0, by: int = 0, drag: int = 0, came: int = -1) -> list[str]:
        """Several rooms' volume in proportion (vol_group), each by its own SetVolume and within its own limit (SetGroupVolume scales
        every member, so one could pass its limit). by: louder or quieter by so much, else to target.
        came: the group's volume before, for the ring, the buttons, the slider, louder and quieter. -1: a number they said, which goes as
        it always did, by the same amount (vol_plan). drag: its first levels are
        kept, so down and up again is the same balance. Returns who didn't answer; raises when nobody did."""
        said = came < 0 and not by
        ids, bal = [m["uuid"] for m in ms], getattr(self, "balance", None)
        if not (drag and bal and bal["drag"] == drag and bal["ids"] == ids and self.clock() - bal["at"] < self.BALANCE_S):
            bal = {"drag": drag, "ids": ids, "base": [None] * len(ms), "now": [None] * len(ms), "still": [False] * len(ms)}
        for i, m in enumerate(ms):
            if bal["base"][i] is None:
                try:                         # no answer isn't 0: left alone
                    v = self._level(m)
                    if v and not said:
                        bal["still"][i] = str(self.soap(m["ip"], "RenderingControl", "GetMute", [("InstanceID", 0), ("Channel", "Master")])["CurrentMute"]) == "1"
                    bal["base"][i] = bal["now"][i] = v
                except (SonosError, KeyError):
                    pass
        known = [b for b in bal["base"] if b is not None]
        if not known:
            raise SonosError("the speakers don't tell their volume")
        caps = [self.room_cap(m["name"]) for m in ms]
        avg, top = (2 * sum(known) + len(known)) // (2 * len(known)), max(caps)
        if by:
            target = avg + by
        target = max(0, int(target))
        if target > top and (said or target >= avg):   # at or past their limits (the Sonos app): louder never turns them down
            target = top if said else max(top, avg)
        if said:
            plan = iter(vol_plan(known, [c for c, b in zip(caps, bal["base"]) if b is not None], target))
            new = [None if b is None else next(plan) for b in bal["base"]]
        else:
            new = vol_group(bal["base"], bal["still"], caps, target, came)
        bal["at"], self.balance = self.clock(), bal
        for i, m in enumerate(ms):
            if new[i] is not None and new[i] != bal["now"][i]:
                bal["now"][i] = None         # not taken: sent again with the next
                self.soap(m["ip"], "RenderingControl", "SetVolume", [("InstanceID", 0), ("Channel", "Master"), ("DesiredVolume", new[i])])
                bal["now"][i] = new[i]
        return [m["name"] for m, b in zip(ms, bal["base"]) if b is None]

    def set_mode(self, z: dict, shuffle: bool | None = None, repeat: str | None = None):
        cur = self._avt(z, "GetTransportSettings").get("PlayMode", "NORMAL")
        sh, rp = MODE_FLAGS.get(cur, (False, "off"))
        mode = PLAY_MODES[(sh if shuffle is None else bool(shuffle), rp if repeat is None else repeat)]
        self._avt(z, "SetPlayMode", [("NewPlayMode", mode)])
        with self.lock:
            self.live.setdefault(z["coord"], {})["mode"] = mode

    def join(self, z: dict, to: dict):
        """Room z plays along with room to's group."""
        c = self.coordinator(to)
        if z["coord"] == c["uuid"]:
            return
        self.soap(z["ip"], "AVTransport", "SetAVTransportURI",
                  [("InstanceID", 0), ("CurrentURI", f"x-rincon:{c['uuid']}"), ("CurrentURIMetaData", "")])

    def act(self, action: str, value=None, room: str = "", only=None, drag: int = 0, came: int = -1) -> dict:
        """One control from the keychain or Claude. Returns now_playing after it. only: "everywhere" is these rooms."""
        z = self.zone(room) if room else self.room()
        if room and not z:
            raise SonosError(f"no room called {room}")
        if not z:
            raise SonosError("No Sonos speakers found")
        if room:
            self.select(z["name"])
        a = action.lower()
        if a in ("pause", "toggle", "join", "leave"):
            self.forming = getattr(self, "forming", 0) + 1   # nobody is asked in any more
        if a in ("play", "resume"):
            self.play_group(z)
        elif a == "pause":
            self._avt(z, "Pause")
        elif a == "toggle":
            st = PLAY_STATES.get(self._avt(z, "GetTransportInfo").get("CurrentTransportState", ""), "stopped")
            if st == "playing":
                self._avt(z, "Pause")
            else:
                self.play_group(z)
        elif a in ("next", "skip"):
            self._avt(z, "Next")
        elif a in ("prev", "previous"):
            self._avt(z, "Previous")
        elif a in ("vol", "volume", "set_volume"):
            self.set_volume(z, int(value), drag, came)
        elif a in ("volup", "volume_up", "louder"):
            cur = self.volume(z)
            if cur < self.vol_max(z):   # louder stops at the limit; above it (the Sonos app) it's left alone
                self.set_volume(z, cur + int(value or 6), came=cur)
        elif a in ("voldown", "volume_down", "quieter"):
            cur = self.volume(z)
            self.set_volume(z, cur - int(value or 6), came=cur)
        elif a in ("shuffle", "shuffle_on", "shuffle_off"):
            self.set_mode(z, shuffle=(a == "shuffle_on") if a != "shuffle" else str(value) in ("1", "true", "on"))
        elif a in ("repeat", "repeat_off", "repeat_all", "repeat_one"):
            r = a[7:] if a != "repeat" else str(value or "off")
            if r not in ("off", "all", "one"):
                raise SonosError("repeat is off, all or one")
            self.set_mode(z, repeat=r)
        elif a == "everywhere":
            c = self.coordinator(z)
            level = self.ring_level(c)      # once: all get what it was at before the first
            for other in self.topology():
                if other["coord"] != z["coord"] and (not self.is_ask_first(other["name"]) if only is None else other["name"] in only):
                    try:
                        self.come_in(other, c, level)
                    except NotLevel:         # that one stays out; the others join
                        self.log("music: everywhere: one left out, its volume wasn't confirmed")
            self.zones_at = 0
        elif a == "leave":
            self.soap(z["ip"], "AVTransport", "BecomeCoordinatorOfStandaloneGroup", [("InstanceID", 0)])
            self.zones_at = 0
        else:
            raise SonosError(f"unknown action {action}")
        if a in ("everywhere", "leave"):
            self.topology(fresh=True)
            z = self.zone(z["name"]) or z
        return self.now_playing(z)

    def skip(self, action: str, room: str = "", named=(), heard: str | None = None) -> dict:
        """Next or previous, asked by voice. In a quiet group that may start it, so it counts as a start (spare_here)."""
        z = self.zone(room) if room else self.room()
        if not z:
            raise SonosError(f"no room called {room}" if room else "No Sonos speakers found")
        z, asks = self.spare_here(z, named, heard)
        now = self.act(action, room=z["name"] if room or asks else "")
        now["asks"] = asks
        return now

    def move_to(self, room: str) -> dict:
        """Music playing elsewhere goes to this room (it joins, the old room leaves)."""
        z = self.zone(room)
        if not z:
            raise SonosError(f"no room called {room}")
        playing = next((c for c in self.topology() if c["uuid"] == c["coord"]
                        and self.live.get(c["coord"], {}).get("state") == "playing" and c["coord"] != z["coord"]), None)
        if playing:
            self.come_in(z, playing, self.ring_level(playing))
            self.soap(playing["ip"], "AVTransport", "BecomeCoordinatorOfStandaloneGroup", [("InstanceID", 0)])
            self.zones_at = 0
            self.topology(fresh=True)
            z = self.zone(room) or z
        self.select(z["name"])
        return self.now_playing(z)

    def play_recent(self, rid: str = "", query: str = "", room: str = "", want: list | None = None, apart=(), take=()) -> tuple[dict, dict]:
        """want: the rooms it plays on, grouped first (form_group) once it is found; now["formed"] says how."""
        entry = next((r for r in self.recents() if r.get("id") == rid), None) if rid else self.find(query)
        if not entry:
            raise SonosError("couldn't find that in your recent music")
        if want:
            formed = self.play_on(entry, want, apart, take)
            now = self.now_playing(formed["lead"])
            now["container"] = now.get("container") or entry["title"]
            now["formed"] = formed
            return entry, now
        if room:
            z = self.zone(room)
        else:   # where it last played (11 Dec); that room gone: the selected one
            z = next((x for x in self.topology() if entry.get("room_uuid") and x["uuid"] == entry["room_uuid"]), None) \
                or (self.zone(entry["room"]) if entry.get("room") else None) or self.room()
            if z and self.is_ask_first(z["name"]):   # nobody named it: where Music is now
                z = self.room()
        if not z:
            raise SonosError(f"no room called {room}" if room else "No Sonos speakers found")
        if not rid and self.tv_on(self.coordinator(z)):   # by voice; a tap in Music is that room's own choice
            raise SonosError(f"the TV is on in {self.coordinator(z)['name']}, so the music didn't start")
        asks = []
        if not room:
            z, asks = self.spare_here(z)
        self.select(z["name"])   # the keychain follows it: the chip, the controls and any error name this room
        group = {m["uuid"] for m in self.zones if m["coord"] == z["coord"]}
        if not room:
            group |= {g.get("uuid") for g in entry.get("group") or [] if not self.is_ask_first(g.get("name", ""))}
        want = [m for m in self.zones if m["uuid"] in group]
        if self.first_of(want):
            formed = self.play_on(entry, want, take=[z["name"]] if room and rid else (), wait=not rid)   # (a tap doesn't wait for the rest)
            now = self.now_playing(formed["lead"])
            now["container"] = now.get("container") or entry["title"]
            now["asks"], now["formed"] = asks, formed
            return entry, now
        if not room and len(entry.get("group") or []) > 1:   # every room it played on (11 Dec)
            self.regroup(z, entry["group"])
        self.play_entry(entry, z)
        now = self.now_playing(z)
        now["container"] = now.get("container") or entry["title"]
        now["asks"] = asks
        return entry, now

    # ---- several rooms by voice (27 Dec: a request for a named group of rooms, all but one
    # room, got "I can't group", and a speaker named alone then played with its whole big group). The bridge
    # works out the rooms from the live list, never the model; a named group is kept in music.json only.
    def match_room(self, name: str) -> dict | None:
        """A room as said: exactly, inside the name ("kitchen" for "Kitchen Speaker"), else a close spelling."""
        want = re.sub(r"^(the|my)\s+", "", (name or "").strip().lower())
        if not want:
            return None
        z = self.zone(want)
        if z:
            return z
        names = {m["name"].lower(): m for m in self.topology()}
        close = difflib.get_close_matches(want, list(names), n=1, cutoff=0.75)
        return names[close[0]] if close else None

    def group_named(self, name: str) -> dict | None:
        key = re.sub(r"^(the|my)\s+", "", (name or "").strip().lower())
        gs = self.state.get("groups") or {}
        if not key:
            return None
        if key in gs:
            return gs[key]
        close = difflib.get_close_matches(key, list(gs), n=1, cutoff=0.8)
        return gs[close[0]] if close else None

    def phrase(self, room: str = "", rooms=(), except_rooms=(), group_name: str = "") -> dict | None:
        """Several rooms in one field, as a model may pass them on: "upstairs but not the den", "everywhere", or a group
        among rooms. {"every", "groups", "rooms", "except"}, or None: plain names, as they are. (29 Dec: "upstairs but not
        the den" in room was taken for the den alone. The firmware reads the same words in sr_pick.)"""
        key = lambda s: re.sub(r"^(the|my)\s+", "", s.strip().lower())  # noqa: E731
        there, gs = {m["name"].lower() for m in self.topology()}, self.state.get("groups") or {}
        if group_name and (rooms or except_rooms or self.group_named(group_name)):
            return None                          # a group by its name, or a new one described
        said = [group_name] if group_name else [x for x in rooms or [] if isinstance(x, str) and x.strip()]
        if isinstance(room, str) and room.strip() and not group_name and room.strip().lower() not in there and (
                not said or key(room) in gs or key(room) in ALL_ROOMS or PHRASE.search(room)):
            said = [room] + said
        got = {"every": False, "groups": [], "rooms": [], "except": list(except_rooms or [])}
        special = False
        for s in said:
            if s.strip().lower() in there:
                got["rooms"].append(s)
                continue
            s = re.sub(r"\s+but\s+(including|also|with|even)\s+", ", ", " " + s.strip(" .!?").lower() + " ")
            yes, cut, no = (PHRASE_OUT.split(s, maxsplit=1) + ["", ""])[:3]
            special = special or bool(cut) or bool(PHRASE_IN.search(yes))
            if cut and not yes.strip():
                got["every"] = True              # "except the den": of all of them
            for part, to in ((yes, "rooms"), (no, "except")):
                for x in PHRASE_IN.split(part):
                    x = re.sub(r"\s+(too|as well|also)$", "", re.sub(r"^((and|including|with|even|also|in|on|at|my|the)\s+)+", "", x.strip(" ,.")))
                    x = re.sub(r"^(everywhere|all of|all)\s+(the\s+)?(?=\S)", "", x) if x not in ALL_ROOMS else x
                    x = x if x in ALL_ROOMS or x in there else re.sub(r"\s+speakers$", "", x)
                    if not x or x in ("the", "not"):
                        continue
                    if to == "rooms" and x in ALL_ROOMS:
                        got["every"] = special = True
                    elif to == "rooms" and x not in there and x in gs:
                        got["groups"].append(x)
                        special = special or x != key(room if isinstance(room, str) else "")
                    elif to == "except" and not self.match_room(x):   # or it would play where they said not to
                        raise SonosError(f"no room called {x}. The rooms are {', '.join(m['name'] for m in self.zones)}")
                    else:
                        got[to].append(x)
        return got if special or (got["groups"] and (except_rooms or got["rooms"])) else None

    def _names(self, said) -> tuple[list[str], list[str]]:
        """Room names as the speakers have them, and the ones said that match no room."""
        got, miss = [], []
        for n in [x for x in (said or []) if isinstance(x, str) and x.strip()]:
            z = self.match_room(n)
            if z and z["name"] not in got:
                got.append(z["name"])
            elif not z:
                miss.append(n.strip())
        return got, miss

    def define_group(self, name: str, rooms=(), except_rooms=()) -> dict:
        """A name for some rooms, kept for next time. "Everything but X" is kept as the rooms left out, so a new
        speaker joins it by itself."""
        label = re.sub(r"^(the|my)\s+", "", (name or "").strip())
        if not label:
            raise SonosError("a group needs a name")
        if not self.topology():
            raise SonosError("No Sonos speakers found")
        inc, m1 = self._names(rooms)
        exc, m2 = self._names(except_rooms)
        if m1 + m2:
            raise SonosError(f"no room called {', '.join(m1 + m2)}. The rooms are {', '.join(z['name'] for z in self.zones)}")
        if not inc and not exc:
            raise SonosError("say which rooms it has, or which rooms it leaves out")
        g = {"name": label, "rooms": [n for n in inc if n not in exc]} if inc else {"name": label, "except": exc}
        with self.lock:
            self.state.setdefault("groups", {})[label.lower()] = g
            self._save()
        self.log(f"music: group \"{label}\" kept ({len(g.get('rooms') or g.get('except'))} rooms"
                 + (" left out)" if "except" in g else ")"))
        return g

    def resolve(self, room: str = "", rooms=(), except_rooms=(), group_name: str = "") -> dict:
        """The rooms asked for, from the live list: {"zones", "label", "offline", "missing", "group"}. A named group's
        rooms that aren't there now (off, unplugged) are skipped and said; a room said that matches nothing is too,
        unless nothing is left."""
        zones = self.topology(fresh=True)
        if not zones:
            raise SonosError("No Sonos speakers found")
        rooms = [r for r in (rooms or []) if isinstance(r, str) and r.strip()]
        g, many = None, self.phrase(room, rooms, except_rooms, group_name)
        if many:
            rooms, except_rooms, room, group_name = many["rooms"], many["except"], "", ""
        if many and (many["every"] or len(many["groups"]) > 1):
            gs = [self.state["groups"][k] for k in many["groups"]]
            g = {"name": "everywhere" if many["every"] else and_list([x["name"] for x in gs]), "except": []}
            if not many["every"]:
                inside = lambda n, x: n in {r.lower() for r in x["rooms"]} if x.get("rooms") else n not in {r.lower() for r in x.get("except") or []}  # noqa: E731
                g["except"] = [m["name"] for m in zones if not any(inside(m["name"].lower(), x) for x in gs)]
        elif many and many["groups"]:
            g = self.state["groups"][many["groups"][0]]
        elif group_name:
            g = self.group_named(group_name)
            if not g:
                if rooms or except_rooms:   # named and described at once: kept, then used
                    g = self.define_group(group_name, rooms, except_rooms)
                    rooms, except_rooms = [], []
                else:
                    raise SonosError(f"no group called {group_name} yet: ask which rooms it has (or which it leaves out)")
        elif room and not rooms and not except_rooms and self.group_named(room) \
                and not any(m["name"].lower() == room.strip().lower() for m in zones):   # a request for the upstairs rooms
            g = self.group_named(room)
        offline, missing, said = [], [], []   # said: rooms by their own name, not only as part of a group or of all
        if g and g.get("rooms"):
            want = []
            for n in g["rooms"]:
                z = next((m for m in zones if m["name"].lower() == n.lower()), None)
                (want.append(z) if z else offline.append(n))
        elif g:
            out = {n.lower() for n in g.get("except") or []}
            want = [m for m in zones if m["name"].lower() not in out]
        elif rooms or (room and not except_rooms):
            names, missing = self._names(rooms or [room])
            said = names
            want = [m for m in zones if m["name"] in names]
            want.sort(key=lambda m: names.index(m["name"]))
        else:   # "everything but ..."
            want = list(zones)
        if g and rooms:
            more, miss = self._names(rooms)
            missing += miss
            said = more
            want += [m for m in zones if m["name"] in more and m not in want]
        exc, miss = self._names(except_rooms)
        missing += miss
        want = [m for m in want if m["name"] not in exc]
        if not want:
            if missing:
                raise SonosError(f"no room called {', '.join(missing)}. The rooms are {', '.join(m['name'] for m in zones)}")
            raise SonosError("none of those rooms are on right now" if offline else "that leaves no rooms")
        if g:
            label = g["name"]
        elif except_rooms and not rooms and not room:
            label = "everywhere but " + " and ".join(exc)
        else:
            label = and_list([m["name"] for m in want])
        return {"zones": want, "label": label, "offline": offline, "missing": missing, "group": bool(g), "named": said}

    def tv_on(self, z: dict) -> bool:
        """This speaker plays a TV that is on: its source is the TV, and a signal comes in (HTAudioIn: 0 no such input,
        21 nothing coming in). The source alone stays "TV" long after the TV went off."""
        try:
            uri = self.soap(z["ip"], "AVTransport", "GetMediaInfo", [("InstanceID", 0)]).get("CurrentURI") or ""
        except SonosError:
            return False
        if not uri.startswith("x-sonos-htastream:"):
            return False
        try:
            return (self.soap(z["ip"], "DeviceProperties", "GetZoneInfo").get("HTAudioIn") or "") not in ("0", "21")
        except SonosError:
            return True   # not known: the TV is left alone

    def spare_tv(self, res: dict, new: bool = False, heard: str | None = None) -> dict:
        """A TV that is on keeps its speaker, and that is said (group_said), unless other music (new) was asked for in
        that very room (27 Dec): named by itself, and as the place in their own words when those are known (heard). Never for
        "everywhere", a named group, or no room. Those rooms are in "take"."""
        named = {n.lower() for n in res.get("named") or []} if new else set()
        take = [z["name"] for z in res["zones"] if z["name"].lower() in named and (heard is None or only_said(heard, [m["name"] for m in self.zones], z["name"], list(self.state.get("groups") or {})) > 0)]
        res = {**res, "take": take}
        tv = [z["name"] for z in res["zones"] if z["name"] not in take and self.tv_on(z)]
        if len(tv) == len(res["zones"]):
            raise SonosError(f"the TV is on in {and_list(tv)}, so the music didn't start")
        return {**res, "zones": [z for z in res["zones"] if z["name"] not in tv], "tv": tv}

    def pick_lead(self, want: list[dict]) -> dict:
        """Which of these rooms leads: one that plays already, else a wired one, else one that leads a group, else the first
        (firmware sp_pick_lead; 29 Dec: starts hung with one Wi-Fi speaker leading). The keychain, which orders the music,
        also knows which one lately failed, and hands the lead on inside a group that stays as it is."""
        def worth(z):
            head = z["uuid"] == z["coord"]
            return (head and bool(self.plays_music(self.live.get(z["coord"], {}))), bool(z.get("wired")), head)
        return max(want, key=worth)   # (the first of equals)

    def form_group(self, want: list[dict], apart=(), take=(), goes_on: bool = False, by_itself: bool = False) -> dict:
        """One of the wanted rooms (pick_lead) leads, and nobody is with it who wasn't asked for: that is all the music waits for, by that
        speaker's own list. The others are asked to join and get a moment; who isn't in by then is asked again while it plays (join_later).
        (30 Dec: every speaker had to agree first, one missed an answer, and nothing was started.) Music playing apart in other rooms is
        left alone, and no volume is touched. goes_on: no new music was asked for; what plays in one of them goes on, and whoever joins it
        comes in at that group's volume (31 Dec), or gets its own back. apart: rooms to ask about first that couldn't be confirmed out: the leader is one they aren't
        grouped with. take: rooms that play even off a TV (spare_tv); one whose TV is on leads only when no other can. {"lead", "left", "failed", "late"}.
        by_itself: the caller starts it and then lets the others in (first_go): where first_of is one of them, only that room is made ready,
        and "wait" has the others. Not by_itself, it leads all the same."""
        self.forming = getattr(self, "forming", 0) + 1
        self._levels_back()
        goes_on = goes_on and not self.testing()   # the silent test's sound is nobody's music
        zones = {m["uuid"]: m for m in self.topology(fresh=True)}
        want = [zones[z["uuid"]] for z in want if z["uuid"] in zones]
        if not want:
            raise SonosError("none of those rooms are on right now")
        wu, t0 = {z["uuid"] for z in want}, self.clock()
        tvs = {z["uuid"] for z in want if z["name"] in take and z["coord"] == z["uuid"] and self.tv_on(z)}
        first = self.first_of(want)
        if first and (first["uuid"] in tvs or first["coord"] in {m["coord"] for m in zones.values() if m["name"] in apart}
                      or (goes_on and self._any_plays({z["coord"] for z in want}, zones))):   # (what plays already goes on as it is)
            first = None
        if first and by_itself:
            got = self._form_first(first, want, zones, goes_on)
            if got:
                return got
            zones = {m["uuid"]: m for m in self.topology(fresh=True)}
            want, first = [zones[z["uuid"]] for z in want if z["uuid"] in zones], None
        if (not first or first["uuid"] == want[0]["coord"]) and {m["uuid"] for m in zones.values() if m["coord"] == want[0]["coord"]} == wu and (len(want) == 1 or want[0]["coord"] not in tvs):   # exactly them already: nothing to do
            lead = zones.get(want[0]["coord"], want[0])
            self.select(lead["name"])
            return {"lead": lead, "left": [], "failed": [], "late": []}
        beside = {m["coord"] for m in zones.values() if m["name"] in apart}
        for z in want if goes_on else ():     # what plays right now: another room may lead it since one was taken out
            if z["uuid"] == z["coord"]:
                try:
                    self.poll(z)
                except SonosError:
                    self.live.pop(z["coord"], None)
        left, lead, tried, plays = [], None, set(), False
        while lead is None and self.clock() - t0 < 10:
            free = [z for z in want if z["uuid"] not in tried]
            if not free:
                break
            free = [m for m in free if m["uuid"] not in tvs] or free
            z = first if first and not tried else self.pick_lead([m for m in free if m["coord"] not in beside] or free)
            tried.add(z["uuid"])
            plays = goes_on and z["uuid"] == z["coord"] and self.plays_music(self.live.get(z["coord"], {}))
            if self._lead_ready(z, wu, apart, left):
                lead = {**z, "coord": z["uuid"]}
        if lead is None:
            self.zones_at = 0
            self.log("music: group: no leader was ready, nothing started")
            raise NotGrouped("the speakers didn't finish regrouping, so the music wasn't started")
        now = {m["uuid"]: m for m in self._ask([lead["ip"]])}   # as they are grouped since
        self.zones = list(now.values()) or self.zones
        level = self._lead_level(lead) if plays else None   # once: all get what it was at before the first
        for m in self._not_in(want, lead):
            self._join_once(now.get(m["uuid"], m), lead, wu, level)
        for k in range(6):                    # a moment for them, never more
            late = self._not_in(want, lead)
            if not late:
                break
            self.sleep(0.25)
        self._levels_in(late, lead)
        self.zones_at = 0
        self.topology(fresh=True)
        self.log(f"music: group: {len(want) - len(late)} of {len(want)} rooms play together" + (f", {len(left)} left it" if left else ""))
        self.select(lead["name"])
        if late:
            self.join_later(late, lead, wu, apart, take=take, plays=plays)
        return {"lead": self.zone(lead["name"]) or lead, "left": left, "failed": [], "late": [m["name"] for m in late]}

    def _any_plays(self, coords: set, zones: dict) -> bool:
        for c in coords:
            try:
                if c in zones and self._state(zones[c]) in ("PLAYING", "TRANSITIONING") and self.plays_music(self.poll(zones[c])):
                    return True
            except SonosError:
                continue
        return False

    def _form_first(self, first: dict, want: list[dict], zones: dict, goes_on: bool) -> dict | None:
        """first leads, alone. What its quiet group has loaded comes along where that is what goes on. None: it isn't ready."""
        c, wu = zones.get(first["coord"], first), {z["uuid"] for z in want}
        back = c if c["uuid"] != first["uuid"] else None
        if back and goes_on:
            try:
                self.soap(c["ip"], "AVTransport", "DelegateGroupCoordinationTo",
                          [("InstanceID", 0), ("NewCoordinator", first["uuid"]), ("RejoinGroup", 1)], timeout=6.0)
            except SonosError:
                pass                          # looked at next
            if not self._leads(first, 5.0):
                return None
            back = None
        with_it = [m for m in want if m["uuid"] != first["uuid"] and m["coord"] == first["coord"] and not back]
        try:
            played = bool(with_it) and self._state(first) in ("PLAYING", "TRANSITIONING")
        except SonosError:
            played = True
        left: list = []
        if not self._lead_ready(first, {first["uuid"]}, (), left):
            return None
        for m in with_it if played else ():   # never on with its own old queue
            try:
                self.soap(m["ip"], "AVTransport", "Pause", [("InstanceID", 0)])
            except SonosError:
                pass                          # refused when it stands still
        self.zones_at = 0
        self.topology(fresh=True)
        self.select(first["name"])
        lead = self.zone(first["name"]) or {**first, "coord": first["uuid"]}
        self.log("music: first room: it starts by itself")
        names = {m["name"] for m in want}
        return {"lead": lead, "left": [n for n in left if n not in names], "failed": [], "late": [], "wu": wu, "with": with_it, "back": back,
                "wait": [m for m in want if m["uuid"] != first["uuid"]]}

    FIRST_S = 12.0                            # a direct start took a real one 5 s

    def _first_plays(self, z: dict) -> bool:
        """It plays, and its position moves. One more Play if it stands there with it loaded."""
        was, still, on, pressed = "", 0, 0, False
        for _ in range(int(self.FIRST_S / 0.4)):
            try:
                st = self._state(z)
                pos = self.soap(z["ip"], "AVTransport", "GetPositionInfo", [("InstanceID", 0)]).get("RelTime") or "" if st == "PLAYING" else ""
            except SonosError:
                st = pos = ""
            if st == "PLAYING":
                on += 1
                if (was and pos and pos != was) or on > 7:   # (a stream may tell no position)
                    return True
                was = was or pos
            still = still + 1 if st in ("STOPPED", "PAUSED_PLAYBACK") else 0
            if still == 3 and not pressed:
                pressed, still = True, 0
                try:
                    self.soap(z["ip"], "AVTransport", "Play", [("InstanceID", 0), ("Speed", 1)])
                except SonosError:
                    pass
            self.sleep(0.4)
        return False

    def first_go(self, formed: dict, again=None, sent: bool = True) -> dict:
        """The order went to the first room (sent; False: it refused). It plays: the others join at once, each at its own volume. It doesn't: they
        play without it, by again(lead) (None: what was loaded, with the lead handed on), and it is told to join them whenever it wakes, so it
        never plays something else."""
        lead, wait, mine = formed["lead"], formed.pop("wait"), self.forming
        plays = sent and self._first_plays(lead)
        if self.forming != mine:
            return formed                     # something else was asked for
        zones = {m["uuid"]: m for m in self.topology(fresh=True)}
        wait = [zones.get(m["uuid"], m) for m in wait]
        tv = [m["name"] for m in wait if m["coord"] == m["uuid"] and m["uuid"] not in {x["uuid"] for x in formed["with"]} and m["name"] not in formed.get("take", ()) and self.tv_on(m)]
        go = [m for m in wait if m["name"] not in tv]
        if not plays and again and go:
            self.log("music: first room: it didn't start there, the others play")
            got = self.form_group(go, formed.get("apart", ()), formed.get("take", ()))
            again(got["lead"])
            self.sure_plays(got["lead"])
            self._late_first(lead, got["lead"])
            return {**got, "left": formed["left"], "not_first": lead["name"], "tv": tv}
        for m in go:
            self._join_once(m, lead, formed["wu"])
        late = go
        for _ in range(6):
            late = self._not_in(go, lead)
            if not late:
                break
            self.sleep(0.25)
        self.zones_at = 0
        self.topology(fresh=True)
        inn = [m for m in go if m not in late]
        if not plays and not again and inn:   # what was loaded: another one leads it, if this one still speaks
            self.log("music: first room: what was loaded didn't start there")
            to = self.pick_lead(inn)
            try:
                self.soap(lead["ip"], "AVTransport", "DelegateGroupCoordinationTo",
                          [("InstanceID", 0), ("NewCoordinator", to["uuid"]), ("RejoinGroup", 1)], timeout=6.0)
                if self._leads(to, 5.0):
                    self.soap(to["ip"], "AVTransport", "Play", [("InstanceID", 0), ("Speed", 1)])
                    formed = {**formed, "not_first": lead["name"]}
                    lead = {**to, "coord": to["uuid"]}
                    self.zones_at = 0
                    self.topology(fresh=True)
                    self.select(to["name"])
            except SonosError:
                pass
        self.log(f"music: first room: {'it plays' if plays else 'not heard playing'}, {len(inn)} of {len(go)} joined")
        if late:
            self.join_later(late, lead, formed["wu"], take=formed.get("take", ()))
        return {**formed, "lead": self.zone(lead["name"]) or lead, "late": [m["name"] for m in late], "tv": tv}

    def _late_first(self, z: dict, lead: dict, k: int = 0) -> None:
        mine = self.forming

        def again():
            if self.forming != mine:
                return
            try:
                self.soap(z["ip"], "AVTransport", "SetAVTransportURI", [("InstanceID", 0), ("CurrentURI", f"x-rincon:{lead['uuid']}"), ("CurrentURIMetaData", "")],
                          timeout=1.0)
            except SonosError:
                pass
            if self._not_in([z], lead) and k < 30:
                self._late_first(z, lead, k + 1)
        self.later(3.0 if k else 0.1, again)

    def first_back(self, formed: dict) -> None:
        """Nothing was started: the rooms are together again as they were."""
        lead, back = formed["lead"], formed["back"]
        for m, to in [(lead, back)] if back else [(m, lead) for m in formed["with"]]:
            self._join_once({**m, "coord": m["uuid"]}, to, formed["wu"])
        self.zones_at = 0

    def play_on(self, entry: dict, want: list[dict], apart=(), take=(), wait: bool = True) -> dict:
        """entry on these rooms: how they were formed. wait: the others and what became of it are waited for."""
        formed = self.form_group(want, apart, take, by_itself=True)
        if "wait" not in formed:
            self.play_entry(entry, formed["lead"])
            self.sure_plays(formed["lead"])
            return formed
        formed.update(apart=apart, take=take)
        sent = True
        try:
            self.play_entry(entry, formed["lead"])
        except SonosError as e:
            sent = "didn't answer" in str(e)   # (it may still start; a no is a no)
            if not sent and not getattr(e, "service", ""):
                self.first_back(formed)
                raise
        def go():
            try:
                return self.first_go(formed, lambda lead: self.play_entry(entry, lead), sent)
            except SonosError:
                self.first_back(formed)
                raise
        if wait:
            return go()
        self.later(0.0, go)
        return {k: v for k, v in formed.items() if k != "wait"}

    def _lead_ready(self, z: dict, wu: set, apart, left: list) -> bool:
        """z says that it leads, and only rooms of wu are with it. Who else is there leaves; else it leaves them."""
        for k in range(12):
            of = self._ask([z["ip"]])
            me = next((m for m in of if m["uuid"] == z["uuid"]), None)
            if not me:                        # silent: the next one leads
                if k:
                    return False
                continue
            others = [m for m in of if m["coord"] == me["coord"] and m["uuid"] not in wu]
            follows = me["coord"] != me["uuid"]
            if not follows and not others:
                return True
            go = [me] if follows or k > 3 or any(m["name"] in apart for m in others) else others
            left += [m["name"] for m in others if m["name"] not in left]
            for m in go:
                try:
                    self.soap(m["ip"], "AVTransport", "BecomeCoordinatorOfStandaloneGroup", [("InstanceID", 0)])
                except SonosError:
                    pass                      # looked at next
            self.sleep(0.25)
        return False

    def _join_once(self, m: dict, lead: dict, wu: set, level: int | None = None) -> None:
        """m is asked to join; one that leads rooms not asked for leaves them first, so it brings nobody along. No answer: seen in the leader's list.
        level: what plays there is at that (None: the volume stays). It can't be set: not asked, it could be louder."""
        try:
            if m["coord"] == m["uuid"] and any(x["coord"] == m["uuid"] and x["uuid"] not in wu for x in self.zones):
                self.soap(m["ip"], "AVTransport", "BecomeCoordinatorOfStandaloneGroup", [("InstanceID", 0)])
            if level is not None:
                self._late_level(m, lead, level)
            self.soap(m["ip"], "AVTransport", "SetAVTransportURI",
                      [("InstanceID", 0), ("CurrentURI", f"x-rincon:{lead['uuid']}"), ("CurrentURIMetaData", "")])
        except SonosError as e:
            self.log(f"music: group: one didn't say it joins: {e}")

    def _not_in(self, want: list[dict], lead: dict) -> list[dict]:
        """Who isn't in the leader's own list. (No answer: all of them.)"""
        inn = {m["uuid"] for m in self._ask([lead["ip"]]) if m["coord"] == lead["uuid"]}
        return [m for m in want if m["uuid"] != lead["uuid"] and m["uuid"] not in inn]

    JOIN_LATER = (8.0, 8.0, 15.0, 30.0)       # not sooner: the keychain has its order out by then, and a join may change the group's number

    def join_later(self, late: list[dict], lead: dict, wu: set, apart=(), k: int = 0, take=(), plays: bool = False, held: int = 0) -> None:
        """Asked again while the music goes on, a few times, until something else is asked for. No volume, unless it played already (plays)."""
        mine = self.forming

        def again():
            if self.forming != mine:
                self._levels_back(mine)
                return
            try:
                of = self._ask([lead["ip"]])
                if of and not any(m["uuid"] == lead["uuid"] == m["coord"] for m in of):
                    self._levels_back(mine)
                    return                    # it follows another one now: someone regrouped them
                if held < 6 and self.is_first(lead["name"]) and self._state(lead) not in ("PLAYING", ""):   # it is to play first
                    self.join_later(late, lead, wu, apart, k, take, plays, held + 1)
                    return
                for m in of:                  # one to ask about first never comes along
                    if m["coord"] == lead["uuid"] and m["name"] in apart:
                        self.soap(m["ip"], "AVTransport", "BecomeCoordinatorOfStandaloneGroup", [("InstanceID", 0)])
                        self._hush(m)
                still = self._not_in(late, lead) if of else late
                self._levels_in(still, lead)
                level = self._lead_level(lead) if plays and still else None
                off_tv = False
                for m in still:
                    tv = self.tv_on(m)
                    if m["name"] in take or not tv:
                        self._join_once(m, lead, wu, level)
                        off_tv = off_tv or tv
                if off_tv:                    # in once: a TV that comes on after that stays on
                    self.sleep(0.5)
                    still = self._not_in(still, lead)
            except SonosError:
                still = late
            self.zones_at = 0
            self.log(f"music: group: {len(late) - len(still)} more joined, {len(still)} asked again")
            if still and k + 1 < len(self.JOIN_LATER):
                self.join_later(still, lead, wu, apart, k + 1, take, plays)
            elif self.levels:                 # the last ones may still come
                self.later(self.JOIN_LATER[0], lambda: self._levels_back(mine))
        self.later(self.JOIN_LATER[k], again)

    def move_rooms(self, want: list[dict], take=()) -> dict:
        """The music playing elsewhere goes to these rooms: they join it, then the rooms it played in that weren't
        asked for leave (the last to leave hands the music on). Returns now_playing, with "formed"."""
        zones = {m["uuid"]: m for m in self.topology(fresh=True)}
        wu = {z["uuid"] for z in want}
        playing = next((c for c in zones.values() if c["uuid"] == c["coord"] and c["uuid"] not in wu
                        and self.live.get(c["coord"], {}).get("state") == "playing"), None)
        if not playing:
            formed = self.form_group(want, take=take, goes_on=True)   # it plays in one of them already, or nowhere
            now = self.now_playing(formed["lead"])
            now["formed"] = formed
            return now
        left, failed, level = [], [], self.ring_level(playing)
        for m in want:
            if m["coord"] != playing["uuid"]:
                try:
                    self.come_in(zones.get(m["uuid"], m), playing, level)
                except SonosError:
                    failed.append(m["name"])
        out = sorted((m for m in zones.values() if m["coord"] == playing["uuid"] and m["uuid"] not in wu),
                     key=lambda m: m["uuid"] == playing["uuid"])   # its leader last
        for m in out:
            try:
                self.soap(m["ip"], "AVTransport", "BecomeCoordinatorOfStandaloneGroup", [("InstanceID", 0)])
                left.append(m["name"])
                if self.is_ask_first(m["name"]):
                    self._hush(m)             # never on with its own old queue
            except SonosError:
                failed.append(m["name"])
        self.zones_at = 0
        self.topology(fresh=True)
        lead = next((self.zone(m["name"]) for m in want if m["name"] not in failed), None) or self.zone(want[0]["name"])
        self.select(lead["name"])
        now = self.now_playing(lead)
        now["formed"] = {"lead": lead, "left": left, "failed": failed}
        return now

    def act_rooms(self, action: str, want: list[dict], value=None) -> dict:
        """Pause or volume for several rooms: pause once per group they're in; louder and quieter together, in
        proportion; a number they said: each room exactly there. Always within its own limit. Returns now_playing for the first."""
        a = action.lower()
        if a == "pause":
            self.forming = getattr(self, "forming", 0) + 1
            done = set()
            for z in want:
                if z["coord"] not in done:
                    done.add(z["coord"])
                    self._avt(z, "Pause")
        elif len(want) > 1 and a in ("volume_up", "volume_down", "louder", "quieter"):
            self.vol_rooms(want, by=int(value or 6) if a in ("volume_up", "louder") else -int(value or 6))
        elif a in ("set_volume", "volume", "vol"):
            for z in want:
                self.speaker_volume(z["name"], int(value))
        elif a in ("volume_up", "volume_down", "louder", "quieter"):
            up = a in ("volume_up", "louder")
            for z in want:
                cur = int(self.soap(z["ip"], "RenderingControl", "GetVolume", [("InstanceID", 0), ("Channel", "Master")])
                          .get("CurrentVolume") or 0)
                if up and cur >= self.room_cap(z["name"]):
                    continue   # at or past its limit (the Sonos app): left alone
                self.speaker_volume(z["name"], max(0, cur + (int(value or 6) if up else -int(value or 6))))
        else:
            return self.act(action, value, room=want[0]["name"])
        return self.now_playing(want[0])

    def closest(self, query: str) -> str:
        """The recent or favorite title nearest to a name as heard ("Moonlit Otterz"), or ""."""
        q = (query or "").strip().lower()
        if not q:
            return ""
        best, score = "", 0.0
        for r in self.recents():
            t = r.get("title", "")
            for part in [t.lower()] + [w for w in re.split(r"\s*[-:(·]\s*", t.lower()) if w]:
                s = difflib.SequenceMatcher(None, q, part).ratio()
                if s > score:
                    best, score = t, s
        return best if score >= 0.6 else ""

    # ---- album art for the keychain (square: a JPEG when it asks for one, else RGB565 little-endian)
    def art(self, aid: str, size: str, jpg: bool = False) -> bytes | None:
        """jpg: a JPEG; raw pixels if one can't be made (the keychain takes either)."""
        if size not in ART_SIZES:
            return None
        with self.lock:
            urls = self.art_urls.get(aid, ())
            hit = self.art_cache.get((aid, size, jpg))
            failed = self.art_failed.get(aid, 0)
        if hit is not None:
            return hit
        if not urls or (failed and self.clock() - failed < ART_RETRY):
            return None
        px_size, via, dim = ART_SIZES[size]
        why = ""
        for url in urls:
            got, why = self.fetch_art(url, px_size, via)
            if got:
                out = None
                if jpg and size != "bg":
                    try:
                        out = sips_jpeg(got, px_size)
                    except (SonosError, OSError, subprocess.SubprocessError) as e:
                        self.log(f"music: no JPEG ({type(e).__name__}): raw pixels")
                if not out:
                    out = rgb565_dithered(box_blur(got, px_size, BG_BLUR), px_size, dim) if size == "bg" else rgb565(got, dim)
                with self.lock:
                    if len(self.art_cache) > 60:
                        self.art_cache.clear()
                    self.art_cache[(aid, size, jpg)] = out
                    self.art_failed.pop(aid, None)
                return out
        with self.lock:
            self.art_failed[aid] = self.clock()
        self.log(f"music: no picture ({why})")
        return None

    def fetch_art(self, url: str, px_size: int, via: int) -> tuple[list | None, str]:
        """One picture URL -> rows of pixels at px_size, or None and why (no addresses in the why)."""
        url = url.replace("{w}", "600").replace("{h}", "600").replace("{f}", "jpg")   # Apple's sized templates
        try:
            code, data, _ = self.http("GET", url, None, {}, ART_TIMEOUT)
        except (OSError, ValueError) as e:
            return None, f"fetch failed: {type(e).__name__}"
        if code != 200 or not data:
            return None, f"HTTP {code}, {len(data or b'')} bytes"
        big = art_with_margin(px_size)   # made a little larger, then the edge cropped off
        try:
            w, h, px = read_bmp(self.images(data, big, via))
        except (SonosError, OSError, subprocess.SubprocessError, struct.error, ValueError) as e:
            return None, f"couldn't convert {data[:4]!r}: {type(e).__name__}"
        if (w, h) != (big, big):
            return None, f"converted to {w}x{h}"
        return crop_center(px, big, px_size), ""

    # ---- events: who started a new playlist (EnqueuedTransportURI)
    def on_notify(self, sid: str, body: bytes):
        coord = next((u for u, (s, _) in self.subs.items() if s == sid), None)
        if not coord:
            return
        try:
            root = ET.fromstring(body)
        except ET.ParseError:
            return
        lc = child_text(root, "LastChange")
        facts = self.parse_last_change(lc)
        if not facts:
            return
        c = next((z for z in self.zones if z["uuid"] == coord), None)
        with self.lock:
            live = self.live.setdefault(coord, {})
            if "TransportState" in facts:
                live["state"] = PLAY_STATES.get(facts["TransportState"], "stopped")
                live["at"] = self.clock()
            if "CurrentPlayMode" in facts:
                live["mode"] = facts["CurrentPlayMode"]
            if "CurrentTrackMetaData" in facts:
                t = parse_didl(facts["CurrentTrackMetaData"])
                if t:
                    live.update(title=t.get("title") or t.get("stream") or "", artist=t.get("creator", ""),
                                album=t.get("album", ""), art=self.full_art(t.get("art", ""), c["ip"] if c else ""))
            if "CurrentTrackURI" in facts:
                live["track_uri"] = facts["CurrentTrackURI"]
                self.learn_account(facts["CurrentTrackURI"])
            if "AVTransportURI" in facts:
                live["uri"] = facts["AVTransportURI"]
            if "EnqueuedTransportURI" in facts:
                live["enq_uri"] = facts["EnqueuedTransportURI"]
                live["enq_meta"] = facts.get("EnqueuedTransportURIMetaData", "")
        if c:
            self.note_enqueued(c, live)

    @staticmethod
    def parse_last_change(xml: str) -> dict:
        try:
            root = ET.fromstring(xml)
        except ET.ParseError:
            return {}
        out = {}
        for el in root.iter():
            name = local(el.tag)
            if name not in ("Event", "InstanceID") and el.get("val") is not None:
                out[name] = el.get("val")
        return out

    def topology_of(self, ip: str) -> list[dict]:
        """The groups as this very speaker tells them now. Nothing kept is used or changed."""
        return self.parse_topology(self.soap(ip, "ZoneGroupTopology", "GetZoneGroupState", [])["ZoneGroupState"])

    def enqueued(self, ip: str, wait: float = 2.5) -> str:
        """The name of what this speaker was last told to play, from its own first event; "": it doesn't say."""
        with socket.create_server((self.my_ip(ip), 0)) as srv:
            srv.settimeout(wait)
            hdr = {"CALLBACK": f"<http://{srv.getsockname()[0]}:{srv.getsockname()[1]}/>", "NT": "upnp:event", "TIMEOUT": "Second-60"}
            code, _, h = self.http("SUBSCRIBE", f"http://{ip}:1400{AVT_EVENTS}", None, hdr, wait)
            sid = {k.upper(): v for k, v in (h or {}).items()}.get("SID", "")
            if code != 200 or not sid:
                return ""
            try:
                con, who = srv.accept()
                with con:
                    con.settimeout(wait)
                    if who[0] != ip:
                        return ""
                    got = b""
                    while b"\r\n\r\n" not in got or len(got.partition(b"\r\n\r\n")[2]) < int((re.search(rb"(?i)\r\ncontent-length: *(\d+)", got) or [0, 0])[1]):
                        more = con.recv(65536)
                        if not more or len(got) > 1_000_000:
                            break
                        got += more
                    con.sendall(b"HTTP/1.1 200 OK\r\nContent-Length: 0\r\nConnection: close\r\n\r\n")
                if sid.encode() not in got:
                    return ""
                facts = self.parse_last_change(child_text(ET.fromstring(got.partition(b"\r\n\r\n")[2]), "LastChange"))
                return parse_didl(facts.get("EnqueuedTransportURIMetaData", "")).get("title", "")
            except (OSError, ET.ParseError):
                return ""
            finally:
                try:
                    self.http("UNSUBSCRIBE", f"http://{ip}:1400{AVT_EVENTS}", None, {"SID": sid}, 1.0)
                except OSError:
                    pass

    def subscribe(self, c: dict):
        if not self.event_url:
            return
        cur = self.subs.get(c["coord"])
        hdr = {"TIMEOUT": "Second-1800"}
        if cur and cur[1] > self.clock():
            return
        if cur:
            hdr["SID"] = cur[0]
        else:
            hdr.update(CALLBACK=f"<{self.event_url}>", NT="upnp:event")
        try:
            code, _, h = self.http("SUBSCRIBE", f"http://{c['ip']}:1400{AVT_EVENTS}", None, hdr, 2.0)
        except OSError:
            code, h = 0, {}
        sid = {k.upper(): v for k, v in (h or {}).items()}.get("SID", "")
        if code == 200 and sid:
            self.subs[c["coord"]] = (sid, self.clock() + 1500)
        else:
            self.subs.pop(c["coord"], None)

    def start(self):
        """Event listener + a light poll: rooms every 30 s, transport every few seconds."""
        import http.server

        sonos = self

        class Notify(http.server.BaseHTTPRequestHandler):
            def log_message(self, *a):
                pass

            def do_NOTIFY(self):
                n = int(self.headers.get("Content-Length") or 0)
                body = self.rfile.read(min(n, 1_000_000)) if n > 0 else b""
                self.send_response(200)
                self.send_header("Content-Length", "0")
                self.end_headers()
                if sonos.zone_ip_known(self.client_address[0]):
                    sonos.on_notify(self.headers.get("SID", ""), body)

        def loop():
            srv = None
            while True:
                try:
                    zones = self.topology()
                    if zones and srv is None:
                        try:
                            me = self.my_ip(zones[0]["ip"])
                            srv = http.server.ThreadingHTTPServer((me, int(self.cfg.get("sonos_event_port") or 0)), Notify)
                            srv.daemon_threads = True
                            threading.Thread(target=srv.serve_forever, daemon=True).start()
                            self.event_url = f"http://{me}:{srv.server_address[1]}/sonos"
                        except OSError as e:
                            self.log(f"music: no event listener ({e.__class__.__name__}); recents from polling only")
                            srv = False
                    for c in {z["coord"]: z for z in zones}.values():
                        coord = next((z for z in zones if z["uuid"] == c["coord"]), c)
                        try:
                            self.subscribe(coord)
                            live = self.poll(coord)
                            self.note_enqueued(coord, live)
                        except SonosError:
                            pass
                except Exception as e:   # never stop for good
                    self.log(f"music: poll failed ({e.__class__.__name__})")
                time.sleep(POLL_S if self.zones else 60)
        threading.Thread(target=loop, daemon=True, name="sonos").start()

    def zone_ip_known(self, ip: str) -> bool:
        return any(z["ip"] == ip for z in self.zones)

    @staticmethod
    def my_ip(towards: str) -> str:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        try:
            s.connect((towards, 1400))
            return s.getsockname()[0]
        finally:
            s.close()

    # ---- for the keychain
    def summary(self) -> dict:
        now = self.now_playing()
        return {"now": now, "rooms": self.rooms(), "everywhere": self.everywhere(), "any_playing": self.any_playing(),
                "volume_max": self.vol_max(), "volume_limits": self.limits_line()}

    def art_for_url(self, url: str) -> str:
        """The keychain talking to the speakers itself sends their picture link. Only a link
        on a speaker this bridge knows, port 1400, is fetched (never any other host)."""
        m = re.match(r"http://(\d+\.\d+\.\d+\.\d+):1400/", url or "")
        if m and m.group(1) in self.hosts_known():
            return self.art_id(url)
        # Sonos Radio and some services give an outside link (https://sonosradio.imgix.net/...): fetched
        # only if the speakers themselves gave this bridge that exact link (16 Dec: Now playing
        # was blank on a Sonos Radio station; the bridge refused the keychain's link)
        return self.art_known_link(url) or self.art_ask_speakers(url)

    def art_ask_speakers(self, url: str) -> str:
        """A link nobody has seen yet (a new song the keychain read off its speaker before the bridge did):
        the speakers are asked what's playing now, and only a link they give is fetched. 20 Dec: 452 of 897
        covers were refused without asking. Stops at the match, after ART_ASK_S, and not twice in ART_ASK_EVERY."""
        now = self.clock()
        with self.lock:
            if not url or now - self.art_asked < ART_ASK_EVERY:
                return ""
            self.art_asked = now
        coords = {z["coord"]: self.coordinator(z) for z in [self.room(), *self.zones] if z}   # the room in use first
        for c in coords.values():
            if self.clock() - now > ART_ASK_S:
                break
            try:
                self.poll(c)
            except SonosError:
                continue
            k = self.art_known_link(url)
            if k:
                return k
        return ""

    def art_known_link(self, url: str) -> str:
        """The id of a picture link the bridge already has from the speakers, else "" (never a new host)."""
        if not url:
            return ""
        def plain(u: str) -> str:   # the speakers' metadata may leave "&amp;" in a link, once or twice
            for _ in range(3):
                u = html.unescape(u)
            return u
        want = plain(url)
        with self.lock:
            for k, urls in self.art_urls.items():
                if any(plain(u) == want for u in urls):
                    return k
            # a song the bridge has only seen in its own polls and events: no id was given out for it yet
            # (the keychain reads the speakers itself, so nobody had asked; 20 Dec)
            live = next((x["art"] for x in self.live.values() if x.get("art") and plain(x["art"]) == want), "")
        return self.art_id(live)

    def hosts_known(self) -> list[str]:
        """Every speaker address known now or last time (the keychain asks them itself)."""
        out = [z["ip"] for z in self.zones]
        return out + [h for h in self.state.get("hosts", []) if h not in out]

    def recents_out(self, limit: int = RECENTS_MAX, play_info: bool = False) -> dict:
        z = self.room()
        cur = self.enqueued.get(z["coord"], "") if z else ""
        playing = z and self.live.get(z["coord"], {}).get("state") == "playing"
        items = []
        for r in self.recents()[:limit]:
            item = {"id": r["id"], "title": r["title"], "kind": r.get("kind", "playlist"),
                    "service": r.get("service", "other"), "art": self.art_id(r.get("art", "")),
                    "ago": ago(self.clock() - r["t"]) if r.get("t") else "Favorite",
                    "playing": bool(playing and r["uri"] == cur), "room": r.get("room", ""),
                    "rooms": rooms_label(r.get("group") or ([{"name": r["room"]}] if r.get("room") else []))}
            if play_info:   # so the keychain can play it on the speakers itself, Mac or no Mac
                item.update(uri=r["uri"], meta=r.get("meta", ""), **({"t": int(r["t"])} if r.get("t") else {}),   # t: among Puffs' own
                            group="|".join(g["name"] for g in r.get("group") or []))
                if r.get("art"):   # its own address, for when the Mac is off
                    item["link"] = r["art"]
            items.append(item)
        if len(json.dumps(items)) > 30_000:   # the keychain takes 32 KB: the list before the pictures
            for item in items:
                item.pop("link", None)
        items.sort(key=lambda i: not i["playing"])   # the one playing now first, the rest as they were (11 Dec)
        return {"room": z["name"] if z else "", "items": items}


def art_why(sonos, aid: str, size: str, link: bool) -> str:
    """Why /music/art had no picture, for the log line (no addresses)."""
    if link and not aid:
        return "a link this bridge didn't get from the speakers"
    if size not in ART_SIZES:
        return "a size not served"
    if aid not in sonos.art_urls:
        return "an id this bridge never gave out (restarted since?)"
    return "the picture failed: see the music: no picture line"


def hms(t: str) -> int:
    """"0:03:21" -> 201 (seconds); "" or "NOT_IMPLEMENTED" -> 0."""
    try:
        parts = [int(x) for x in (t or "").split(":")]
    except ValueError:
        return 0
    n = 0
    for x in parts:
        n = n * 60 + x
    return n


def rooms_label(group: list[dict]) -> str:
    """"Office", "Office, Bedroom" (if it's short), else "Office + 4", as the Controls page says it."""
    names = [g["name"] for g in group if g.get("name")]
    if len(names) == 2 and len(names[0]) + len(names[1]) + 2 <= 22:
        return ", ".join(names)
    return names[0] + (f" + {len(names) - 1}" if len(names) > 1 else "") if names else ""


def and_list(names: list[str]) -> str:
    """"Kitchen", "Kitchen and Den", "Kitchen, Den and Loft"."""
    names = [n for n in names if n]
    return names[0] if len(names) == 1 else ", ".join(names[:-1]) + " and " + names[-1] if names else ""


def the_rooms(names: list[str]) -> str:
    return and_list(["the " + n for n in names])


def room_heard(said: str, name: str) -> bool:
    """Their own words hold this room's name, or a word of it (firmware sr_heard)."""
    flat = re.sub(r"[^a-z0-9]", "", name.lower())
    if len(flat) > 5 and flat in re.sub(r"[^a-z0-9]", "", said.lower()):
        return True
    words = set(re.findall(r"[a-z0-9]+", said.lower()))
    return any(w in words for w in re.findall(r"[a-z0-9]+", name.lower()) if w not in ("room", "the", "speaker", "sonos"))


W_IN = {"including", "includes", "include", "with", "even", "also", "well", "too"}
W_OUT = {"but", "not", "except", "excluding", "without", "minus", "besides", "than", "apart", "don't", "dont"}
W_REST = {"and", "plus", "the", "my", "in", "on", "of", "as", "along", "from", "other", "for", "do", "please", "house", "speaker", "speakers",
          "room", "rooms", "."}
W_AFTER = {"now", "tonight", "today", "thanks", "thank", "at", "while", "until", "puffs"}
W_OURS = W_IN | W_OUT | W_REST


def where_said(said: str, names: list[str], room: str, groups=()) -> int:
    """What their own words do with room beside a group or "everywhere" (29 Dec: "upstairs, including the bedroom" is a
    yes to it): 1 in, -1 out, 0 not said, or not clearly. Read from the group's name on, only as long as every word
    belongs there. The same as the firmware's sr_with, which says why."""
    if len((said or "").encode()) >= 512:
        return 0
    t = heard_words(said)
    return 0 if len(t) > 130 else _Heard(t, names, groups).beside(room)


def heard_words(said: str, commas=False) -> list[str]:
    said = (said or "").replace("\u2019", "'")
    return ["and" if w in "&+" else "." if w in ".?!;" else w.lower() for w in re.findall(r"[A-Za-z0-9][A-Za-z0-9']*|[.?!;&+" + ("," if commas else "") + "]", said)]


O_NOT = {"not", "don't", "dont", "never", "cannot"}
O_BUT = {"but", "except", "excluding", "without", "minus", "besides", "than", "apart"}
O_LEAVE = {"leave", "leaving", "skip", "skipping", "avoid", "avoiding"}
O_PLAY = {"play", "put", "start", "resume", "continue", "move"}
O_GLUE = {"in", "on", "at", "the", "my", "to", "for", "from", "of", "even", "including", "include", "with", "and", "or", "play", "playing", "start",
          "starting", "put", "putting", "it", "this", "music", "anything", "any", "also", "either", "as", "well", "wake", "waking", "bother", "disturb",
          "use", "using", "speaker", "speakers", "room", "rooms", ".", ","}
O_WAKE = {"wake", "waking", "bother", "bothering", "disturb", "disturbing"}
O_LOUD = {"loud", "loudly", "louder"}
O_TOO = {"too", "so", "very", "super", "really", "overly"}
O_HOW = {"make", "play", "it", "be", "get", "turn", "up", "that", "music", "have", "put", "playing", "go", "going", "anything", "this", "the"}
O_THING = {"music", "song", "songs", "stuff", "things", "anything", "one", "ones"}
O_AT = {"in", "on", "at", "to", "into", "through", "inside", "using", "for"}
O_SOFT = {"please", "just", "and", "but", "instead", "then", "actually"}
O_QUIET = {"quiet", "silent", "out", "off", "asleep"}
O_IS = {"is", "isn't", "asleep", "sleeping", "sleeps"}
O_YES = {"yes", "yeah", "yep", "yup", "sure", "ok", "okay", "right", "correct", "exactly", "please"}


def _nots(w: str) -> bool:
    return w in O_NOT or (len(w) > 3 and w.endswith("n't"))


def only_said(said: str, names: list[str], room: str, groups=()) -> int:
    """When room is the only one asked for: 1 they named it as the place, -1 they said no to it ("don't play in the
    den", "leave the den out"), 0 not said, or not clearly. "Not too loud in the den" is no no. (firmware sr_only)"""
    t = heard_words(said, True)
    return 0 if len(t) > 130 or len((said or "").encode()) >= 512 else _Heard(t, names, groups).only(room)


def group_heard(said: str, names: list[str], groups=()) -> str:
    """The one group in their words ("everywhere": all), not said no to; "" none, or two. (firmware sr_group_said)"""
    t = heard_words(said, True)
    return "" if len(t) > 130 or len((said or "").encode()) >= 512 else _Heard(t, names, groups).group()


def said_yes(said: str) -> bool:
    """No more than a yes to what was just asked. (firmware sr_yes)"""
    t = [w for w in heard_words(said)]
    k = len([w for w in t if w != "."])
    return bool(k) and k <= 6 and t[0] in O_YES and not any(_nots(w) or w in ("no", "but", "wait") for w in t)


def lets_in(said: str, rooms: list[str]) -> bool:
    """Their own words let every one of these rooms in, as an answer to "Include the Den too?": a yes, or its name with a
    word like "include" or "too". A question, a no, or anything less clear: False. (firmware sr_lets_in)"""
    if not said or not rooms or said_no(said):
        return False
    if said_yes(said):
        return True
    t = heard_words(said)
    if not t or len(t) > 14 or any(w in O_NOT_IN for w in t):
        return False
    join = any(w in O_IN or (w == "well" and i and t[i - 1] == "as") for i, w in enumerate(t))
    only = all(w in ("the", "in", "and", "my", "please", "room", ".") or any(room_heard(w, r) for r in rooms) for w in t)
    return (join or only) and all(room_heard(said, r) for r in rooms)


O_IN = {"include", "includes", "including", "add", "also", "too", "bring", "even"}
O_NOT_IN = {"but", "wait", "later", "without", "except", "is", "are", "was", "were", "does", "did", "do", "what", "what's", "whats", "which",
            "who", "who's", "how", "why", "when", "where", "where's", "if"}


def said_no(said: str) -> bool:
    """A clear no is in it: "no", "don't", "leave it out". (firmware sr_no)"""
    leave = False
    for w in heard_words(said):
        if w in ("no", "nope", "nah", "without", "skip") or _nots(w) or (leave and w == "out"):
            return True
        leave |= w in ("leave", "keep", "stay", "stays")
    return False


class _Heard:
    """Their own words, read for rooms and groups: where_said, only_said and group_heard."""
    def __init__(self, t: list[str], names: list[str], groups):
        self.t, self.names, self.groups = t, names, groups

    @staticmethod
    def flat(s: str) -> str:
        return re.sub(r"[^a-z0-9]", "", s.lower())

    def spelled(self, at, name):
        t = self.t
        got, want = "", self.flat(name)
        for i in range(at, len(t)):
            got += self.flat(t[i])
            if want and got == want:
                return i + 1 - at
            if not want.startswith(got):
                break
        return 0

    def room_at(self, at):   # (which room or None, its words); (False, 0): it could be two
        t, names = self.t, self.names
        if at >= len(t):
            return None, 0
        n, l = max(((n, self.spelled(at, n)) for n in names), key=lambda x: x[1], default=(None, 0))
        if l:
            return n, l
        if t[at] in W_OURS or t[at] == "sonos":
            return None, 0
        some = [n for n in names if t[at] in [self.flat(w) for w in n.split(" ")]]
        return (some[0], 1) if len(some) == 1 else (False, 0) if some else (None, 0)

    def group_at(self, at):
        t = self.t
        two = t[at + 1] if at + 1 < len(t) else ""
        if t[at] == "everywhere":
            return 1
        if (t[at] == "every" and two in ("room", "speaker")) or (t[at] == "whole" and two == "house"):
            return 2
        if t[at] == "all":
            i = at + 1
            while i < len(t) and t[i] in ("of", "the", "my", "sonos"):
                i += 1
            if i < len(t) and t[i] in ("rooms", "speakers", "them"):
                return i + 1 - at
        return next((l for l in (self.spelled(at, g) for g in self.groups) if l), 0)

    def beside(self, room) -> int:
        t = self.t
        res = 0
        for a in range(len(t)):
            i = self.group_at(a)
            if not i:
                continue
            i, last, out, joined = i + a, "", False, False
            while i < len(t):
                r, l = self.room_at(i)
                if r is False:
                    break
                if r:
                    after = t[i + l:i + l + 2] or ["."]
                    if after[0] not in W_OURS and not self.room_at(i + l)[0] and after[0] not in W_AFTER:
                        break                        # "and the Den is asleep"
                    too = after[0] in ("too", "also") or after == ["as", "well"]
                    v = -1 if out else 1 if joined or too else 0
                    if r == room and v:
                        if res and res != v:
                            return 0                 # both were said: asked
                        res = v
                    i, last = i + l, ""
                    continue
                w = t[i]
                i += 1
                if w in ("and", "plus"):
                    joined = True
                elif w in W_OUT:
                    out, last = True, "but" if w == "but" else "out"
                elif w in W_IN:
                    if out and (last == "but" or (last != "out" and (w.startswith("includ") or w == "with"))):
                        out = False
                    joined = joined or (not out and w != "too")
                    last = "" if last == "but" else last
                elif w not in W_REST:
                    break
        return res

    def loud(self, at) -> int:   # "not too loud", "don't make it so loud": where it goes on; 0: a no
        t = self.t
        for i in range(at, min(len(t), at + 5)):
            if t[i] in O_LOUD or t[i] in O_TOO:
                on = i + 1 if t[i] in O_LOUD else i + 2
                return 0 if on < len(t) and t[on] in O_THING else on
            if t[i] not in O_HOW:
                return 0
        return 0

    def only(self, room) -> int:
        t = self.t + ["."]
        kind, adj, bound, wake, music, pos, neg, unclear = "", False, False, False, False, False, False, False
        i = 0
        while i < len(self.t):
            w = t[i]
            r, l = self.room_at(i)
            if r:
                after, b = t[min(i + l, len(self.t))], i - 1
                while b >= 0 and t[b] in ("the", "my"):
                    b -= 1
                at = b >= 0 and t[b] in O_AT
                if r == room:
                    if after in O_IS:
                        unclear = True
                    elif not kind:               # (else a title: "den tapes")
                        pos = pos or at or after in ".," or after in W_OURS or after in W_AFTER or after in O_PLAY
                    elif kind == "keep":
                        neg, unclear = neg or after in O_QUIET, unclear or after not in O_QUIET
                    elif not adj:
                        ok = kind == "but" and at and not wake
                        pos, unclear = pos or ok, unclear or not ok
                    elif bound or (kind == "no" and not music):
                        unclear = True           # "not the attic, the den": it could be the one they want
                    else:
                        neg = True
                i += l
                continue
            i += 1
            after = t[i]
            if _nots(w):
                on = self.loud(i)
                if on:
                    i, kind = on, ""
                elif not (i > 1 and t[i - 2] == "why"):
                    kind, adj, bound, wake = "not", True, False, False
            elif w == "no" and after not in ".,":
                kind, adj, bound, music, wake = "no", True, False, False, False
            elif w in O_BUT or (w == "out" and after == "of"):
                if w == "but":                   # a no after a group, "anywhere", "any room"; else only a word between two others
                    all_ = i > 1 and (t[i - 2].startswith(("any", "every")) or t[i - 2] in ("room", "rooms", "speaker", "speakers", "all", "house"))
                    if not all_ and not any(g and a + g == i - 1 for a, g in ((a, self.group_at(a)) for a in range(i - 1))):
                        kind = "" if after in O_PLAY else kind
                        continue
                kind, adj, bound, wake = "but", True, False, False
            elif w in O_LEAVE or w == "keep":
                k = i
                while k < len(self.t) and t[k] in ("the", "my", "out"):
                    k += 1
                if k < len(self.t) and self.room_at(k)[0]:
                    kind, adj, bound, wake, i = "keep" if w == "keep" else "leave", True, False, False, k
                elif kind:
                    adj = False
            elif not kind:
                continue
            elif w in ".,":
                bound = True
            elif bound and w in O_PLAY:          # "don't stop, play it in the den"
                kind = ""
            elif bound and w in O_SOFT and after in O_PLAY:
                continue
            else:
                bound = bound and w not in ("and", "or")
                music = music or w in ("music", "playing")
                wake = wake or w in O_WAKE
                adj = adj and w in O_GLUE
        if self.t and (_nots(self.t[-1]) or self.t[-1] == "no"):   # "in the den, no"
            unclear = True
        return (0 if pos else -1) if neg else 0 if unclear else int(pos)

    def group(self) -> str:
        t, every, one, a = self.t, False, "", 0
        while a < len(t):
            g = self.group_at(a)
            if not g:
                a += 1
                continue
            for b in range(a - 1, -1, -1):       # "not upstairs": nothing of it is sure
                if _nots(t[b]) or t[b] in O_BUT or t[b] in O_LEAVE or t[b] == "no" or t[b:b + 2] == ["out", "of"]:
                    return ""
                if t[b] not in O_GLUE or t[b] in ".," or (b and t[b] in O_PLAY and (t[b - 1] in ".," or t[b - 1] in O_SOFT)):   # "... and play it upstairs"
                    break
            name = next((n for n in self.groups if self.spelled(a, n)), "")
            if not name:
                every = True
            elif one and one != name:            # two of them: asked
                return ""
            else:
                one = name
            a += g
        return one or ("everywhere" if every else "")


def group_said(res: dict, formed: dict | None) -> str:
    """What the voice adds about the rooms: only what left or failed (the group is said by name)."""
    out = []
    left = [n for n in (formed or {}).get("left") or [] if n not in (res.get("asks") or [])]
    if left:
        out.append(f"{and_list(left)} left the group.")
    gone = list(res.get("offline") or []) + list((formed or {}).get("failed") or [])
    if gone:
        out.append(f"{and_list(gone)} didn't answer, so {'they were' if len(gone) > 1 else 'it was'} skipped.")
    late = (formed or {}).get("late") or []
    if (formed or {}).get("not_first"):
        out.append(f"It didn't start in {the_rooms([formed['not_first']])}, so the others play without it for now.")
    res = {**res, "tv": [*(res.get("tv") or []), *((formed or {}).get("tv") or [])]}
    if late:
        out.append(f"{and_list(late)} {'haven' if len(late) > 1 else 'hasn'}'t joined yet, and {'are' if len(late) > 1 else 'is'} asked again.")
    if res.get("tv"):
        out.append(f"The TV is on in {and_list(res['tv'])}, so {'they were' if len(res['tv']) > 1 else 'it was'} left alone.")
    if res.get("missing"):
        out.append(f"There's no room called {and_list(res['missing'])}.")
    return " ".join(out)


def where(label: str) -> str:
    """"upstairs", "in the Kitchen and Den"."""
    if label.lower() in ("upstairs", "downstairs", "everywhere", "outside", "inside") or label.lower().startswith(("everywhere ", "in ", "on ")):
        return label
    return "in " + label


def ago(sec: float) -> str:
    m = int(sec // 60)
    if m < 1:
        return "now"
    if m < 60:
        return f"{m} min ago"
    if m < 48 * 60:
        return f"{m // 60} h ago"
    return f"{m // 1440} d ago"


# ------------------------------------------------------------------ voice

FAST = re.compile(r"^\W*(?:(?:hey )?puffs,? )?(?P<cmd>pause(?: the music| it)?|resume(?: the music)?|"
                  r"(?:(?:can you |could you )?(?:go ahead and )?(?:play|start) (?:some |the )?music|hit play)"
                  r"(?: on (?:my |the )?sonos)?|"
                  r"next(?: song| track)?|skip(?: this| this song| it)?|louder|quieter|softer|"
                  r"turn it (?:up|down)|volume (?:up|down)|what(?:'s| is) playing|what song is this)"
                  r"(?: please)?\W*$", re.I)


# several rooms at once (27 Dec: the model said "I can't group" for a named group of all rooms but one)
ALL_ROOMS = {"everywhere", "everything", "every room", "every speaker", "all", "all rooms", "all speakers", "all the rooms", "all the speakers",
             "all of them", "all of the rooms", "all of the speakers", "rooms", "speakers", "whole house", "the whole house"}
PHRASE_OUT = re.compile(r"\s(but not|except for|except|but|without|besides|other than|apart from|minus|excluding|not)\s", re.I)
PHRASE_IN = re.compile(r",|\s(?:and|&|\+|plus|including|as well as|along with|with|even|also)\s", re.I)
PHRASE = re.compile(PHRASE_OUT.pattern + "|" + PHRASE_IN.pattern, re.I)
MUSIC_ROOMS = ("It can play on several rooms at once, grouping them itself: rooms for a list, except_rooms for 'everything "
               "but', group_name for a name the user set up; Puffs works out the rooms. When they name some rooms ('upstairs "
               "is everything but the cinema'), call define_group with group_name and the rooms (or except_rooms) once, "
               "then the action with group_name; a name kept before needs no defining again. A group they name goes in group_name as said, "
               "never as a list of its rooms; a room they add ('upstairs, including the den') goes in rooms beside it, one they take out "
               "('upstairs but not the den') in except_rooms. When a result says it left a room out and asks 'Include the ... too?', ask that; action "
               "include is their yes to it, leave_out their no, and neither is for anything else. Never say you can't group "
               "speakers or play in several rooms.")


def fast_command(text: str) -> str | None:
    """A bare one-liner the bridge can do without Claude: its action, else None."""
    m = FAST.match(text or "")
    if not m:
        return None
    c = m.group("cmd").lower()
    if c.startswith("pause"):
        return "pause"
    if c.startswith("resume") or "hit play" in c or re.search(r"\b(?:play|start) (?:some |the )?music", c):
        return "resume"   # Play on what's loaded, never something new (16 Dec)
    if c.startswith(("next", "skip")):
        return "next"
    if c in ("louder", "turn it up", "volume up"):
        return "volume_up"
    if c in ("quieter", "softer", "turn it down", "volume down"):
        return "volume_down"
    return "whats_playing"


def spoken(action: str, now: dict, entry: dict | None = None) -> str:
    """A short line for the voice: "Kids Dance Party, playing in the Kitchen." """
    room = now.get("room") or "the speaker"
    the = "" if room.lower().startswith("the ") else "the "
    name = (entry or {}).get("title") or now.get("container") or now.get("title") or ""
    if action == "resume" and now.get("resumed") is not False:   # "Resuming Spotify on Bedroom + 5."
        what = now.get("title") or now.get("container") or now.get("svc") or "the music"
        return f"Resuming {what} on {now.get('rooms_label') or room}."
    if action == "resume":   # nothing was loaded: it started something; say so
        return f"Nothing was loaded, so {name + ', ' if name else ''}playing in {the}{room}."
    if action in ("play_recent", "play", "resume", "move") and name:
        return f"{name}, playing in {the}{room}."
    if action == "pause":
        return f"Paused in {the}{room}."
    if action in ("play", "resume"):
        return f"Playing in {the}{room}."
    if action in ("next", "skip"):
        t = now.get("title")
        return f"Next up: {t}." if t else "Skipped."
    if action.startswith("volume") or action in ("louder", "quieter"):
        return f"Volume {now.get('volume', 0)}."
    if action.startswith("shuffle"):
        return "Shuffle on." if now.get("shuffle") else "Shuffle off."
    if action.startswith("repeat"):
        return {"one": "Repeating this song.", "all": "Repeat on."}.get(now.get("repeat"), "Repeat off.")
    if action == "everywhere":
        return "Playing everywhere."
    if action == "whats_playing":
        if now.get("state") != "playing" or not now.get("title"):
            return f"Nothing's playing in {the}{room}."
        who = f" by {now['artist']}" if now.get("artist") else ""
        return f"{now['title']}{who}, in {the}{room}."
    return "Done."


def card(now: dict) -> dict:
    """The chat's music card (16 Dec, mockup spotify-card.png): the song, the artist, the service and
    the group ("Spotify · Bedroom + 5"), its place in the song, and play/pause for that group.
    Tapping it opens Now playing."""
    title = now.get("title") or now.get("container") or "Sonos"
    return {"music": 1, "title": title,
            "artist": now.get("artist", "") if now.get("title") else "",
            "svc": now.get("svc", ""), "rooms": now.get("rooms_label") or now.get("room", ""),
            "room": now.get("room", ""), "art": now.get("art", ""), "state": now.get("state", ""),
            "pos": int(now.get("pos") or 0), "dur": int(now.get("dur") or 0)}


def wants_card(action: str) -> bool:
    """Every music answer gets the card but a volume one (16 Dec: those stay a line)."""
    a = (action or "").lower()
    return not (a.startswith(("vol", "volume", "set_volume")) or a in ("louder", "quieter"))
