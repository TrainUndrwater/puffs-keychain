"""Bluetooth LE nudges for the keychain (owner, 19 Dec 11:30 AM; docs/BLE.md).

On battery the keychain keeps Wi-Fi off while it rests and holds one idle Bluetooth link to
PuffsBar, the menu bar app on this Mac. When something is waiting for it (a camera event, a
new alert, a build to flash, a finished job), the bridge makes a signed 20-byte nudge and
PuffsBar writes it over Bluetooth; the keychain then turns Wi-Fi on and fetches the real thing
over its usual signed, sealed requests. A nudge says only "look now" and what about, never
any content, so the Bluetooth link needs no pairing.

PuffsBar asks for nudges with GET /ble/next on 127.0.0.1 (long poll). It never sees the
token: the frames come signed from here, and it only carries them.

Frame (firmware/main/ble_logic.h, the same layout):
    [0] version 1  [1] kind  [2..5] seq, little-endian (this Mac's clock in 1/10 s)
    [6..11] zero   [12..19] HMAC-SHA-256(k_ble, bytes 0..11), first 8 bytes
    k_ble = HMAC-SHA-256(home key as its 64 hex characters, "puffs-ble-v1")
"""
from __future__ import annotations

import hashlib
import hmac
import threading
import time

KINDS = {"hello": 1, "camera": 2, "alert": 3, "build": 4, "done": 5, "check": 6}
HELLO_EVERY_S = 300   # the keychain counts the link as the Mac while hellos keep coming (15 min)
LABEL = b"puffs-ble-v1"


def ble_key(token: str) -> bytes:
    import puffs_away
    return hmac.new(puffs_away.home_key(token).encode(), LABEL, hashlib.sha256).digest()


def frame(key: bytes, kind: str, seq: int) -> bytes:
    body = bytes([1, KINDS[kind]]) + (seq & 0xFFFFFFFF).to_bytes(4, "little") + bytes(6)
    return body + hmac.new(key, body, hashlib.sha256).digest()[:8]


class Nudges:
    """What is waiting for the keychain, as signed frames for PuffsBar to carry."""

    def __init__(self, token: str, clock=time.time):
        self.key = ble_key(token)
        self.clock = clock
        self._cond = threading.Condition()
        self._waiting: list[str] = []   # kinds, oldest first, each once
        self._seq = 0
        self._hello_at = 0.0
        self.sent = 0

    def _next_seq(self) -> int:
        seq = int(self.clock() * 10) & 0xFFFFFFFF
        if seq <= self._seq:   # two in the same 1/10 s, or the clock stepped back: still increasing
            seq = self._seq + 1
        self._seq = seq
        return seq

    def push(self, kind: str) -> None:
        if kind not in KINDS or kind == "hello":
            return
        with self._cond:
            if kind not in self._waiting:
                self._waiting.append(kind)
            self._cond.notify_all()

    def take(self, wait: float = 25, hello: bool = False) -> list[bytes]:
        """Frames to write now: what's waiting, or after `wait` seconds nothing. A hello comes
        first when asked (a fresh connection) or when the last one is HELLO_EVERY_S old."""
        with self._cond:
            end = time.monotonic() + max(0.0, min(wait, 55))
            while not self._waiting and not hello and self.clock() - self._hello_at < HELLO_EVERY_S:
                left = end - time.monotonic()
                if left <= 0:
                    break
                self._cond.wait(min(left, 5))
            kinds = (["hello"] if hello or self.clock() - self._hello_at >= HELLO_EVERY_S else []) + self._waiting
            self._waiting = []
            if "hello" in kinds:
                self._hello_at = self.clock()
            out = [frame(self.key, k, self._next_seq()) for k in kinds]
            self.sent += len(out)
            return out


_box: Nudges | None = None


def start(token: str) -> Nudges | None:
    """Once at bridge start. Without a real token nothing can be signed: nudges stay off."""
    global _box
    try:
        _box = Nudges(token)
    except ValueError:
        _box = None
    return _box


def nudge(kind: str) -> None:
    """Something is waiting for the keychain (camera, alert, build, done, check). Never blocks."""
    if _box is not None:
        _box.push(kind)


def take(query: dict) -> tuple[int, dict]:
    """GET /ble/next?wait=25&hello=1 (PuffsBar, this Mac only): {"frames": [hex, ...]}."""
    if _box is None:
        return 503, {"error": "no token: Bluetooth nudges are off"}
    try:
        wait = float((query.get("wait") or ["25"])[0])
    except ValueError:
        wait = 25
    hello = (query.get("hello") or ["0"])[0] == "1"
    return 200, {"frames": [f.hex() for f in _box.take(wait, hello)]}
