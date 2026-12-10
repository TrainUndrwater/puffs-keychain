"""Away from home: the keychain on a phone hotspot reaches the bridge through
Tailscale Funnel (https://<mac>.<tailnet>.ts.net -> 127.0.0.1:<away_port>).

The away port listens on the Mac itself only (Funnel connects from there), and
answers only requests signed with the away key, never the home token:

    X-Puffs-Auth: v1 <unix time> <nonce, 32 hex> <hex HMAC-SHA256>
    signed text:  "v1\\n<METHOD>\\n<path with query>\\n<unix time>\\n<nonce>"

- The time must be within WINDOW_S of the Mac's clock, and each nonce works once.
- After MAX_BAD bad requests within BAD_WINDOW_S the away port goes quiet for
  LOCKOUT_S: bad requests are refused without logging. Correctly signed ones
  still pass, so scanners on the public address can't lock the keychain out.
- The away key lives only in ~/.config/puffs/config.json ("away_key") and the
  keychain's secrets.cfg, and is separate from the home token so either can be
  changed alone. See docs/AWAY.md.
"""
from __future__ import annotations

import hashlib
import hmac
import http.server
import re
import threading
import time

WINDOW_S = 120
MAX_BAD = 10
BAD_WINDOW_S = 600
LOCKOUT_S = 900
MIN_KEY = 32
_HEADER = re.compile(r"v1 (\d{9,12}) ([0-9a-f]{32}) ([0-9a-f]{64})")


def sign(key: str, method: str, path: str, ts: int, nonce: str) -> str:
    msg = f"v1\n{method}\n{path}\n{ts}\n{nonce}".encode()
    return hmac.new(key.encode(), msg, hashlib.sha256).hexdigest()


def header(key: str, method: str, path: str, ts: int | None = None, nonce: str | None = None) -> str:
    """What the keychain sends (used by the tests and the Mac-side check)."""
    import secrets
    ts = int(time.time()) if ts is None else ts
    nonce = nonce or secrets.token_hex(16)
    return f"v1 {ts} {nonce} {sign(key, method, path, ts, nonce)}"


class Guard:
    def __init__(self, key: str, clock=time.time):
        if len(key) < MIN_KEY:
            raise ValueError(f"away_key must be {MIN_KEY}+ characters")
        self.key = key
        self.clock = clock
        self._seen: dict[str, float] = {}
        self._bad: list[float] = []
        self._locked_until = 0.0
        self._lock = threading.Lock()

    def check(self, method: str, path: str, value: str | None) -> tuple[bool, str]:
        now = self.clock()
        with self._lock:
            m = _HEADER.fullmatch((value or "").strip())
            if not m:
                return self._fail(now, "no signature")
            ts, nonce, got = int(m.group(1)), m.group(2), m.group(3)
            if abs(now - ts) > WINDOW_S:
                return self._fail(now, "clock off")
            if not hmac.compare_digest(got, sign(self.key, method, path, ts, nonce)):
                return self._fail(now, "bad signature")
            for n, t in list(self._seen.items()):   # forget nonces older than the window
                if now - t > 2 * WINDOW_S:
                    del self._seen[n]
            if nonce in self._seen:
                return self._fail(now, "replayed")
            self._seen[nonce] = now
            return True, "ok"

    def _fail(self, now: float, why: str) -> tuple[bool, str]:
        if now < self._locked_until:
            return False, "locked"
        self._bad = [t for t in self._bad if now - t < BAD_WINDOW_S] + [now]
        if len(self._bad) >= MAX_BAD:
            self._locked_until = now + LOCKOUT_S
            self._bad = []
            return False, why + ", locked for 15 min"
        return False, why


def away_handler(Handler, guard: Guard, log=print):
    """The normal bridge handler, but signed requests only, and no Mac-only routes."""

    class AwayHandler(Handler):
        def _authorized(self) -> bool:   # never the home token, never remembers an IP
            ok, why = guard.check(self.command, self.path, self.headers.get("X-Puffs-Auth"))
            if not ok and why != "locked":
                log(f"away: refused {self.command} {self.path.partition('?')[0]} ({why})")
            return ok

        def do_POST(self):
            if self.path == "/task":   # Mac jobs report here locally, never from outside
                return self._reply(404, b"not found")
            return super().do_POST()

        def log_message(self, *a):   # keep Funnel traffic out of the request log
            pass

    return AwayHandler


class LoopbackServer(http.server.ThreadingHTTPServer):
    daemon_threads = True

    def verify_request(self, request, client_address) -> bool:
        return client_address[0] in ("127.0.0.1", "::1")


def start(cfg: dict, Handler, log=print) -> LoopbackServer | None:
    """Starts the away port when an away key is set; else does nothing."""
    key = cfg.get("away_key") or ""
    if not key:
        return None
    if len(key) < MIN_KEY:
        log(f"away: away_key is shorter than {MIN_KEY} characters; away port off")
        return None
    port = int(cfg.get("away_port", 8767))
    srv = LoopbackServer(("127.0.0.1", port), away_handler(Handler, Guard(key), log))
    threading.Thread(target=srv.serve_forever, name="away", daemon=True).start()
    log(f"away: signed requests only on 127.0.0.1:{port} (for Tailscale Funnel)")
    return srv
