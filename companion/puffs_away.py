"""Away from home: the keychain on a phone hotspot reaches the bridge through
Tailscale Funnel (https://<mac>.<tailnet>.ts.net -> 127.0.0.1:<away_port>).

The away port listens on the Mac itself only (Funnel connects from there) and
is the only part of the bridge the internet can reach, so it trusts nothing
but the away key:

- Every request is signed, and every body in both directions is sealed with
  AES-256-GCM, with keys made from the away key by HMAC-SHA-256. No public-key
  step is involved, so this lock doesn't depend on the elliptic-curve maths
  that https (and the December 2026 warnings) rest on: if https were broken or
  a certificate forged, requests and answers still couldn't be read, changed,
  replayed or cut short. The exact format is in firmware/main/seal.h, and
  tests/seal_host_test.c checks the keychain's C code against this file.
- The home token is refused here. A signature works once, within WINDOW_S of
  the Mac's clock, and never if it was made before the bridge last started.
- After MAX_BAD bad requests within BAD_WINDOW_S the port goes quiet for
  LOCKOUT_S: bad requests are refused without logging. Correctly signed ones
  still pass, so scanners on the public address can't lock the keychain out.
- At most MAX_CONNECTIONS requests are served at once; extra ones are dropped.
- The away key lives only in ~/.config/puffs/config.json ("away_key") and the
  keychain's secrets.cfg, separate from the home token so either can be
  changed alone. See docs/AWAY.md.
"""
from __future__ import annotations

import hashlib
import hmac
import http.server
import io
import os
import re
import threading
import time

WINDOW_S = 120
MAX_BAD = 10
BAD_WINDOW_S = 600
LOCKOUT_S = 900
MIN_KEY = 32
MAX_CONNECTIONS = 8
REC = 4096            # most plaintext in one record
TAG = 16
NS = 16               # our random bytes at the start of every sealed answer
BODY_LIMIT = 8 * 1024 * 1024
_HEADER = re.compile(r"v2 (\d{9,12}) ([0-9a-f]{32}) ([0-9a-f]{64})")


class SealError(Exception):
    pass


def _aesgcm(key: bytes):
    from cryptography.hazmat.primitives.ciphers.aead import AESGCM   # pinned in requirements.txt
    return AESGCM(key)


def _h(key: bytes, msg: str) -> bytes:
    return hmac.new(key, msg.encode(), hashlib.sha256).digest()


def mac_for(key: str, method: str, path: str, ts: int, nonce: str, body: bool, digest: str = "") -> str:
    """digest: the body's SHA-256 (hex), for a request to the keychain's own /api server: the body is signed
    too (review, 22 Dec: a swapped body passed with a good signature). Empty: as before (the sealed links,
    whose bodies AES-GCM already guards)."""
    k_auth = _h(key.encode(), "puffs-away-v2 auth")
    return _h(k_auth, f"v2\n{method}\n{path}\n{ts}\n{nonce}\n{'1' if body else '0'}"
              + (f"\n{digest}" if digest else "")).hex()


def key_c2s(key: str, ts: int, nonce: str) -> bytes:
    return _h(key.encode(), f"puffs-away-v2 c2s\n{ts}\n{nonce}")


def key_s2c(key: str, ts: int, nonce: str, ns: bytes) -> bytes:
    return _h(key.encode(), f"puffs-away-v2 s2c\n{ts}\n{nonce}\n{ns.hex()}")


class Sealer:
    """Turns plaintext into records. extra = bytes signed with every record
    (the HTTP status in answers)."""

    def __init__(self, key: bytes, extra: bytes = b""):
        self._gcm, self._extra, self._n, self.done = _aesgcm(key), extra, 0, False

    def record(self, data: bytes, last: bool = False) -> bytes:
        if self.done or len(data) > REC:
            raise SealError("sealing after the last record")
        head = bytes([1 if last else 0]) + len(data).to_bytes(3, "big")
        out = head + self._gcm.encrypt(b"\0\0\0\0" + self._n.to_bytes(8, "big"), bytes(data), head + self._extra)
        self._n += 1
        self.done = last
        return out

    def all(self, data: bytes) -> bytes:
        parts = [data[i:i + REC] for i in range(0, len(data), REC)] or [b""]
        return b"".join(self.record(p, i == len(parts) - 1) for i, p in enumerate(parts))


class Opener:
    """Takes sealed bytes in any size pieces and gives back the plaintext.
    Raises SealError on a forged, reordered or oversized record; .complete
    says whether the last record arrived (if not, the stream was cut short)."""

    def __init__(self, key: bytes, extra: bytes = b""):
        self._gcm, self._extra, self._n, self._buf, self.complete = _aesgcm(key), extra, 0, bytearray(), False

    def feed(self, data: bytes) -> bytes:
        self._buf += data
        out = bytearray()
        while len(self._buf) >= 4:
            if self.complete:
                raise SealError("data after the last record")
            kind, n = self._buf[0], int.from_bytes(self._buf[1:4], "big")
            if kind > 1 or n > REC:
                raise SealError("bad record header")
            if len(self._buf) < 4 + n + TAG:
                break
            head, body = bytes(self._buf[:4]), bytes(self._buf[4:4 + n + TAG])
            try:
                out += self._gcm.decrypt(b"\0\0\0\0" + self._n.to_bytes(8, "big"), body, head + self._extra)
            except Exception:
                raise SealError("record failed its check") from None
            del self._buf[:4 + n + TAG]
            self._n += 1
            self.complete = kind == 1
        if self.complete and self._buf:
            raise SealError("data after the last record")
        return bytes(out)


class Session:
    """One accepted request: who it is (time + nonce) and the keys that follow."""

    def __init__(self, key: str, ts: int, nonce: str):
        self._key, self.ts, self.nonce = key, ts, nonce

    def opener(self) -> Opener:   # for the request body
        return Opener(key_c2s(self._key, self.ts, self.nonce))

    def sealer(self, status: int) -> tuple[bytes, Sealer]:   # for the answer: (Ns, sealer)
        ns = os.urandom(NS)
        return ns, Sealer(key_s2c(self._key, self.ts, self.nonce, ns), status.to_bytes(2, "big"))


class Guard:
    def __init__(self, key: str, clock=time.time, forgive_clock=False):
        self.forgive_clock = forgive_clock   # home: a keychain with a wrong clock isn't an attack
        if len(key) < MIN_KEY:
            raise ValueError(f"away_key must be {MIN_KEY}+ characters")
        self.key = key
        self.also: list[str] = []   # the link password swap's overlap: the old key, taken till the keychain uses the new
        self.clock = clock
        self._started = int(clock())   # a signature from before this start is refused: the
        self._seen: dict[str, float] = {}   # list of used nonces doesn't survive a restart
        self._bad: list[float] = []
        self._locked_until = 0.0
        self._lock = threading.Lock()

    def check(self, method: str, path: str, value: str | None, body: bool) -> tuple[Session | None, str]:
        now = self.clock()
        with self._lock:
            m = _HEADER.fullmatch((value or "").strip())
            if not m:
                return self._fail(now, "no signature")
            ts, nonce, got = int(m.group(1)), m.group(2), m.group(3)
            key = next((k for k in [self.key, *self.also] if hmac.compare_digest(got, mac_for(k, method, path, ts, nonce, body))), None)
            if key is None:
                return self._fail(now, "bad signature")
            if abs(now - ts) > WINDOW_S:
                return (None, "clock off") if self.forgive_clock else self._fail(now, "clock off")
            if ts <= self._started:
                return None, "signed before the bridge started"   # the keychain just asks again
            for n, t in list(self._seen.items()):   # forget nonces older than the window
                if now - t > 2 * WINDOW_S:
                    del self._seen[n]
            if nonce in self._seen:
                return self._fail(now, "replayed")
            self._seen[nonce] = now
            return Session(key, ts, nonce), "ok"   # answered sealed with the key it was signed with

    def _fail(self, now: float, why: str) -> tuple[None, str]:
        if now < self._locked_until:
            return None, "locked"
        self._bad = [t for t in self._bad if now - t < BAD_WINDOW_S] + [now]
        if len(self._bad) >= MAX_BAD:
            self._locked_until = now + LOCKOUT_S
            self._bad = []
            return None, why + ", quiet for 15 min"
        return None, why


class _SealedWriter:
    """Stands in for wfile once the headers are out: whatever the handler
    writes as its body (plain with a known length, or HTTP chunks) leaves the
    Mac as sealed records. The last record goes out only when the body is
    complete, so a reply that breaks off is seen as cut short."""

    def __init__(self, raw, sealer: Sealer, mode: str, length: int = 0):
        self._raw, self._sealer, self._mode, self._left, self._buf = raw, sealer, mode, length, bytearray()
        if mode == "length" and length == 0:
            self._emit(b"", True)

    def _emit(self, data: bytes, last: bool):
        if self._sealer.done:
            return
        parts = [data[i:i + REC] for i in range(0, len(data), REC)] or [b""]
        self._raw.write(b"".join(self._sealer.record(p, last and i == len(parts) - 1) for i, p in enumerate(parts)))

    def write(self, data) -> int:
        data = bytes(data)
        if self._mode == "length":
            take = data[:self._left]
            self._left -= len(take)
            if take:
                self._emit(take, self._left == 0)
        elif self._mode == "chunked":
            self._buf += data
            while True:   # our own handler's chunks: "<hex>\r\n<data>\r\n", then "0\r\n\r\n"
                eol = self._buf.find(b"\r\n")
                if eol < 0:
                    break
                size = int(bytes(self._buf[:eol]), 16)
                if len(self._buf) < eol + 2 + size + 2:
                    break
                payload = bytes(self._buf[eol + 2:eol + 2 + size])
                del self._buf[:eol + 2 + size + 2]
                if size == 0:
                    self._emit(b"", True)
                    break
                self._emit(payload, False)
        else:   # no length given: the body runs until the handler is done
            if data:
                self._emit(data, False)
        return len(data)

    def finish(self):
        if self._mode == "close":
            self._emit(b"", True)

    def flush(self):
        self._raw.flush()

    def close(self):
        self._raw.close()

    @property
    def closed(self):
        return self._raw.closed


def home_key(token: str) -> str:
    """The key for the same lock at home, made from the sync token so the token
    itself never crosses the Wi-Fi (firmware: seal_home_key)."""
    if len(token or "") < 16:
        raise ValueError("token must be 16+ characters")
    return _h(token.encode(), "puffs-home-v2 key").hex()


_home_guard = None   # the home port's (start_home): its keys follow the config through a link password swap


def home_keys_follow(cfg: dict) -> None:
    """The home port takes the config's token, and during a swap its old one too (token_prev)."""
    g = _home_guard
    if g is None:
        return
    with g._lock:
        g.key = home_key(cfg.get("token") or "")
        g.also = [home_key(cfg["token_prev"])] if len(cfg.get("token_prev") or "") >= 16 else []


def rekey_mask(cur_key: str, nonce: str, new_key: str) -> str:
    """A new home key, masked for the trip to the keychain (firmware: seal_rekey_unmask):
    new XOR HMAC-SHA-256(current home key, "puffs-rekey-v1\n<nonce>"), hex."""
    pad = _h(cur_key.encode(), "puffs-rekey-v1\n" + nonce)
    return bytes(a ^ b for a, b in zip(bytes.fromhex(new_key), pad)).hex()


def signed_headers(token: str, method: str, url: str, body: bytes | bool = False, extra: dict | None = None) -> dict:
    """Headers for a request from the Mac to the keychain's own /api server:
    a single-use signature instead of the token. body: the bytes that will be sent (signed by their
    SHA-256 in X-Puffs-Body); the keychain refuses a body without it (review, 22 Dec)."""
    if body is True:
        raise ValueError("signed_headers needs the body's bytes, not True")
    data = body or b""
    import urllib.parse
    u = urllib.parse.urlsplit(url)
    path = (u.path or "/") + ("?" + u.query if u.query else "")
    if len(token or "") < 16:   # no key can be made from it; the keychain refuses such a token anyway
        return {**(extra or {}), "X-Puffs-Token": token or ""}
    ts, nonce = int(time.time()), os.urandom(16).hex()
    digest = hashlib.sha256(data).hexdigest() if data else ""
    h = {**(extra or {}),
         "X-Puffs-Auth": f"v2 {ts} {nonce} {mac_for(home_key(token), method, path, ts, nonce, bool(data), digest)}"}
    if digest:
        h["X-Puffs-Body"] = digest
    if not token_stays_home():
        h["X-Puffs-Token"] = token   # for a keychain not yet flashed with a build that reads signatures
    return h


_stays: bool | None = None


def token_stays_home(path=None) -> bool:
    """True once config.json says "home_link": "sealed": from then on the Mac
    never sends the plain token to the keychain. Until then it goes along with
    the signature, as before, so an older keychain build keeps working."""
    global _stays
    if _stays is None or path is not None:
        import json
        from pathlib import Path
        try:
            cfg = json.loads(Path(path or "~/.config/puffs/config.json").expanduser().read_text())
            _stays = cfg.get("home_link") == "sealed"
        except (OSError, ValueError):
            _stays = False
    return _stays


def home_handler(Handler, guard: Guard, plain_token="home", on_ok=None, on_clock_off=None, log=print):
    """The bridge handler for the home port: the keychain's requests arrive
    signed and sealed like away ones (with the home key). A request with the
    plain token is still served: from this Mac always, from the home network
    unless plain_token is "mac"."""
    return away_handler(Handler, guard, log, home={"plain_token": plain_token, "on_ok": on_ok,
                                                   "on_clock_off": on_clock_off})


# What the away port may serve: an ALLOW list (review, 22 Dec: a deny list had missed /ble/next and
# /api/screen-pass). Everything else answers 404 away: Mac tools, tests, OTA, the keys (/live/kit, /camera/kit, /mail/kit).
# The music and camera lists match puffs_bridge.MUSIC_GET etc. (test_away.AllowList checks).
AWAY_GET = ("/status", "/partial", "/voices", "/watch", "/watch/say", "/place/map",
            "/music", "/music/recents", "/music/rooms", "/music/art", "/music/limits",
            "/camera", "/camera/clip", "/camera/frame", "/camera/app", "/camera/pending")
AWAY_POST = ("/ask", "/voice", "/model", "/batlog", "/household", "/live/call", "/live/hello",
             "/camera/mute", "/camera/pause", "/camera/settings", "/camera/mutes", "/music/act", "/music/play", "/music/room", "/music/first")
AWAY_POST_UNDER = ("/watch/",)


def away_allowed(method: str, path: str) -> bool:
    p = path.partition("?")[0]
    if method == "GET":
        return p in AWAY_GET
    return p in AWAY_POST or (p.startswith(AWAY_POST_UNDER) and ".." not in p)


def away_handler(Handler, guard: Guard, log=print, home: dict | None = None):
    """The normal bridge handler behind the second lock: signed requests only,
    sealed bodies both ways, and no Mac-only routes. (home: see home_handler.)"""
    where = "home" if home else "away"

    class AwayHandler(Handler):
        _session: Session | None = None
        _sealed_upload: Opener | None = None
        _status = 0
        _mode = "close"
        _length = 0

        def _authorized(self) -> bool:   # away: never the home token, never remembers an IP
            self._session = self._sealed_upload = None
            if home and self.headers.get("X-Puffs-Auth") is None:
                if home["plain_token"] == "mac" and self.client_address[0] not in ("127.0.0.1", "::1"):
                    return False
                return super()._authorized()
            chunked = "chunked" in self.headers.get("Transfer-Encoding", "").lower()
            raw_len = (self.headers.get("Content-Length") or "0").strip()
            n = int(raw_len) if raw_len.isdigit() else -1
            body = chunked or n != 0
            session, why = guard.check(self.command, self.path, self.headers.get("X-Puffs-Auth"), body)
            if session and body and not chunked:   # a small body: open it now, hand the handler the plaintext
                try:
                    if not 0 < n <= BODY_LIMIT:
                        raise SealError("bad length")
                    opener = session.opener()
                    plain = opener.feed(self.rfile.read(n))
                    if not opener.complete:
                        raise SealError("cut short")
                except SealError as e:
                    session, why = None, f"body: {e}"
                else:
                    self._plain_rfile, self.rfile = self.rfile, io.BytesIO(plain)
                    self.headers.replace_header("Content-Length", str(len(plain)))
            if not session:
                if why != "locked":
                    log(f"{where}: refused {self.command} {self.path.partition('?')[0]} ({why})")
                if home and why == "clock off" and home["on_clock_off"]:
                    home["on_clock_off"](self.client_address[0])
                return False
            self._session = session
            if home and home["on_ok"]:
                home["on_ok"](self.client_address[0])
            if chunked:
                self._sealed_upload = session.opener()
            return True

        def _read_body(self, on_chunk=None):
            opener = self._sealed_upload
            if opener is None:
                return super()._read_body(on_chunk)
            plain, bad = bytearray(), []

            def opened(data: bytes):   # the question as it streams in, for live captions
                if bad:
                    return
                try:
                    part = opener.feed(data)
                except SealError as e:
                    bad.append(str(e))
                    return
                plain.extend(part)
                if on_chunk and part:
                    on_chunk(part)

            got = super()._read_body(opened)
            if got is None or bad or not opener.complete:
                log(f"{where}: dropped a question ({bad[0] if bad else 'cut short'})")
                return None
            return bytes(plain)

        # ---- the answer: headers as usual, then the body sealed
        def send_response(self, code, message=None):
            self._status, self._mode, self._length = code, "close", 0
            super().send_response(code, message)

        def send_header(self, keyword, value):
            if self._session:
                k = keyword.lower()
                if k == "content-length":
                    self._mode, self._length = "length", int(value)
                    return
                if k == "transfer-encoding":
                    self._mode = "chunked"
                    return
                if k == "connection":
                    return
            super().send_header(keyword, value)

        def end_headers(self):
            if not self._session:
                return super().end_headers()
            super().send_header("Connection", "close")   # one request per connection; the body ends when it closes
            super().end_headers()
            self.close_connection = True
            ns, sealer = self._session.sealer(self._status)
            self.wfile.write(ns)
            self.wfile = _SealedWriter(self.wfile, sealer, self._mode, self._length)

        def finish(self):
            if isinstance(self.wfile, _SealedWriter):
                try:
                    self.wfile.finish()
                except OSError:
                    pass
            super().finish()

        def _mac_only(self, method: str) -> bool:   # Funnel arrives from 127.0.0.1 too: only AWAY_* answer away
            return not home and not away_allowed(method, self.path)

        def do_GET(self):
            if self._mac_only("GET"):
                self.close_connection = True
                return self._reply(404, b"not found")
            return super().do_GET()

        def do_POST(self):
            if self._mac_only("POST"):   # Mac jobs, tools and tests report here locally, never from outside
                self.close_connection = True   # its body is never read
                return self._reply(404, b"not found")
            return super().do_POST()

        def log_message(self, *a):   # keep Funnel traffic out of the request log
            pass

    return AwayHandler


def start_home(cfg: dict, Handler, on_ok=None, on_clock_off=None, log=print):
    """The handler class for the home port. Falls back to the plain handler
    (token only) when the token is too short or 'cryptography' is missing."""
    try:
        _aesgcm(bytes(32))
        guard = Guard(home_key(cfg.get("token") or ""), forgive_clock=True)
        global _home_guard
        _home_guard = guard
        home_keys_follow(cfg)
    except (ImportError, ValueError) as e:
        log(f"home: signed requests off ({e}); plain token only")
        return Handler
    mode = "mac" if cfg.get("home_link") == "sealed" else "home"
    log("home: signed and sealed requests" + (" only; the plain token works from this Mac alone" if mode == "mac"
                                             else "; the plain token is still taken on the home network"))
    return home_handler(Handler, guard, mode, on_ok, on_clock_off, log)


class LoopbackServer(http.server.ThreadingHTTPServer):
    daemon_threads = True
    request_queue_size = 8

    def __init__(self, *a, **kw):
        super().__init__(*a, **kw)
        self._slots = threading.BoundedSemaphore(MAX_CONNECTIONS)

    def verify_request(self, request, client_address) -> bool:
        return client_address[0] in ("127.0.0.1", "::1")

    def process_request(self, request, client_address):
        if not self._slots.acquire(blocking=False):   # full: drop it, don't queue work
            return self.shutdown_request(request)
        super().process_request(request, client_address)

    def process_request_thread(self, request, client_address):
        try:
            super().process_request_thread(request, client_address)
        finally:
            self._slots.release()


def start(cfg: dict, Handler, log=print) -> LoopbackServer | None:
    """Starts the away port when an away key is set; else does nothing."""
    key = cfg.get("away_key") or ""
    if not key:
        return None
    if not cfg.get("away", True):   # switched off in the Mac app; the key stays in config.json
        log("away: switched off (\"away\": false in config.json)")
        return None
    if len(key) < MIN_KEY:
        log(f"away: away_key is shorter than {MIN_KEY} characters; away port off")
        return None
    try:
        _aesgcm(bytes(32))
    except ImportError:
        log("away: the 'cryptography' package is missing (see requirements.txt); away port off")
        return None
    port = int(cfg.get("away_port", 8767))
    srv = LoopbackServer(("127.0.0.1", port), away_handler(Handler, Guard(key), log))
    threading.Thread(target=srv.serve_forever, name="away", daemon=True).start()
    log(f"away: signed and sealed requests only on 127.0.0.1:{port} (for Tailscale Funnel)")
    return srv


# ------------------------------------------------------------------ the keychain's side
# Used by the tests and by `python3 puffs_away.py check <url>` on the Mac; the
# real one is firmware/main/seal.c.

class Client:
    def __init__(self, key: str, method: str, path: str, body: bool, ts: int | None = None, nonce: str | None = None):
        self.key, self.ts = key, int(time.time()) if ts is None else ts
        self.nonce = nonce or os.urandom(16).hex()
        self.header = f"v2 {self.ts} {self.nonce} {mac_for(key, method, path, self.ts, self.nonce, body)}"
        self.sealer = Sealer(key_c2s(key, self.ts, self.nonce))

    def open(self, status: int, data: bytes) -> bytes:
        """A whole sealed answer -> plaintext. SealError if forged or cut short."""
        if len(data) < NS:
            raise SealError("no answer")
        opener = Opener(key_s2c(self.key, self.ts, self.nonce, data[:NS]), status.to_bytes(2, "big"))
        plain = opener.feed(data[NS:])
        if not opener.complete:
            raise SealError("cut short")
        return plain


def _check(argv: list[str]) -> int:
    """python3 puffs_away.py check https://<mac>.<tailnet>.ts.net  (reads away_key from config.json)"""
    import json
    import urllib.request
    from pathlib import Path
    if len(argv) != 2 or argv[0] != "check":
        print(_check.__doc__)
        return 2
    key = json.loads(Path("~/.config/puffs/config.json").expanduser().read_text()).get("away_key", "")
    c = Client(key, "GET", "/status", False)
    req = urllib.request.Request(argv[1].rstrip("/") + "/status", headers={"X-Puffs-Auth": c.header})
    with urllib.request.urlopen(req, timeout=10) as r:
        plain = c.open(r.status, r.read())
    print(f"ok: sealed answer opened, {len(plain)} bytes of status")
    return 0


if __name__ == "__main__":
    import sys
    sys.exit(_check(sys.argv[1:]))
