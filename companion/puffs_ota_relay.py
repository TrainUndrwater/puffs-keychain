"""Flashing over Wi-Fi through the bridge (19 Dec; docs/OTA.md).

The Mac can't open a connection to the keychain on this network (every connection it starts times
out; the keychain's own requests to the bridge work). So it goes the other way round:

- tools/puffs_ota.py hands the build to the bridge (POST /api/ota-relay): the Mac itself only
  (the peer address is checked, not just the bind), signed with the home key (never the token),
  at most one app slot, held in memory only; the bridge works out the sha256 itself;
- the bridge offers it in the keychain's /status check-in ({"ota": {"size", "sha256"}}), which the
  keychain's home link seals;
- the keychain fetches it in pieces (GET /ota/image?off=&len=, signed and sealed like every
  keychain request), keeps it only if the sha256 matches, and reports (POST /ota/report): "got"
  as it restarts, then "good" once the new build has stayed up;
- tools/puffs_ota.py reads the reports (GET /api/ota-relay) and times the whole thing.
"""
from __future__ import annotations

import hashlib
import hmac
import ipaddress
import json
import threading
import time

import puffs_away
import puffs_ble

OTA_SLOT_BYTES = 5 * 1024 * 1024   # firmware/partitions.csv: ota_0 and ota_1 are 5M each
_busy = threading.Lock()


def is_local(ip: str) -> bool:
    try:
        return ipaddress.ip_address(ip).is_loopback
    except ValueError:
        return False


_seen: list[str] = []


def signed_ok(headers, method: str, path: str, body: bool, token: str) -> bool:
    """X-Puffs-Auth "v2 <ts> <nonce> <mac>" over this method, path and query, fresh and used once."""
    try:
        v, ts, nonce, mac = (headers.get("X-Puffs-Auth") or "").split(" ")
        ts = int(ts)
        digest = (headers.get("X-Puffs-Body") or "") if body else ""   # the body signed too (22 Dec)
        if body and len(digest) != 64:
            return False
        want = puffs_away.mac_for(puffs_away.home_key(token), method, path, ts, nonce, body, digest)
    except (ValueError, TypeError):
        return False
    if v != "v2" or abs(time.time() - ts) > 120 or nonce in _seen:
        return False
    if not hmac.compare_digest(mac.encode(), want.encode()):
        return False
    _seen.append(nonce)
    del _seen[:-64]
    return True


STAGE_S = 15 * 60     # a staged build is offered this long
CHUNK_MAX = 256 * 1024
_staged: dict = {}    # image, sha256, size, at
_reports: list = []   # the keychain's reports since the build was staged, newest last


def stage(peer: str, path: str, headers, rfile, token: str) -> tuple[int, dict]:
    """(HTTP status, JSON body) for POST /api/ota-relay: hold the build for the keychain to fetch."""
    if not is_local(peer):
        return 403, {"error": "the Mac itself only"}
    if not signed_ok(headers, "POST", path, True, token):
        return 401, {"error": "not signed"}
    raw = (headers.get("Content-Length") or "").strip()
    if not raw.isdigit() or int(raw) <= 0:
        return 411, {"error": "needs a Content-Length"}
    n = int(raw)
    if n > OTA_SLOT_BYTES:
        return 413, {"error": f"bigger than an app slot ({OTA_SLOT_BYTES} bytes)"}
    if not _busy.acquire(blocking=False):
        return 409, {"error": "another upload is going"}
    try:
        image = rfile.read(n)
        if len(image) != n:
            return 400, {"error": "cut short"}
        if image[:1] != b"\xe9":
            return 400, {"error": "not an app image"}
        sha = hashlib.sha256(image).hexdigest()
        if not hmac.compare_digest(sha, (headers.get("X-Puffs-Body") or "").lower()):
            return 401, {"error": "the build doesn't match its signature"}
        # "?now=1" (tools/puffs_ota.py --now, 27 Dec): the owner said push. In the signed path, so only a signed tool sets it;
        # the keychain then takes it though touched a moment ago (never in a call, a recording or a clip)
        now = "now=1" in path.partition("?")[2].split("&")
        _staged.clear()
        _staged.update(image=image, sha256=sha, size=n, at=time.time(), now=now)
        _reports.clear()
        puffs_ble.nudge("build")   # a resting keychain on battery hears it over Bluetooth (docs/BLE.md)
        return 202, {"staged": True, "bytes": n, "sha256": sha, "now": now}
    finally:
        _busy.release()


def offer() -> dict | None:
    """What /status carries for the keychain: the staged build's size and sha256, while fresh."""
    if _staged and (time.time() - _staged["at"] > STAGE_S or
                    any(r.get("state") in ("got", "failed", "refused") for r in _reports)):
        _staged.clear()   # taken, turned down or stale: offered once, and the memory goes back
    if not _staged:
        return None
    o = {"size": _staged["size"], "sha256": _staged["sha256"]}
    if _staged.get("now"):
        o["now"] = True
    return o


def chunk(query: dict) -> tuple[int, bytes]:
    """GET /ota/image?off=&len= from the keychain (already authorized): a piece of the staged build."""
    try:
        off, ln = int((query.get("off") or ["-1"])[0]), int((query.get("len") or ["0"])[0])
    except ValueError:
        return 400, b"bad range"
    if offer() is None:   # nothing staged, or no longer offered
        return 404, b"nothing staged"
    if off < 0 or ln <= 0 or ln > CHUNK_MAX or off + ln > _staged["size"]:
        return 400, b"bad range"
    return 200, _staged["image"][off:off + ln]


def report(body: bytes) -> tuple[int, bytes]:
    """POST /ota/report from the keychain (already authorized): how the fetch went."""
    try:
        r = json.loads(body or b"{}")
    except ValueError:
        return 400, b"bad json"
    if not isinstance(r, dict):
        return 400, b"bad json"
    keep = {k: str(r.get(k, ""))[:80] for k in ("state", "why", "version", "sha", "elf")}
    keep["ms"] = int(r.get("ms") or 0) if str(r.get("ms") or 0).isdigit() else 0
    keep["code"] = int(r.get("code") or 0) if str(r.get("code") or 0).isdigit() else 0   # 409: in use (26 Dec)
    keep["at"] = round(time.time(), 1)
    _reports.append(keep)
    del _reports[:-8]
    return 200, b"{}"


def status(peer: str, path: str, headers, token: str) -> tuple[int, dict]:
    """(HTTP status, JSON body) for GET /api/ota-relay: what's staged and what the keychain said."""
    if not is_local(peer):
        return 403, {"error": "the Mac itself only"}
    if not signed_ok(headers, "GET", path, False, token):
        return 401, {"error": "not signed"}
    offer()   # drops a stale or taken build
    st = {"sha256": _staged["sha256"], "size": _staged["size"], "age_s": round(time.time() - _staged["at"])} if _staged else None
    return 200, {"staged": st, "offered": offer() is not None, "reports": list(_reports)}
