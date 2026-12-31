"""Mapbox on Puffs itself: the map and the drive time on the calendar card with the Mac off (30 Dec). One public token (pk.), typed into  python3 tools/puffs_mapbox.py setup, kept in the macOS Keychain (item ITEM). Puffs takes
it from GET /map/kit, over the sealed link at home only, with home's address for the drive, and keeps both in its flash. No item: 410,
and Puffs erases its copy. Neither is ever printed, logged or in an error's words."""
from __future__ import annotations

import hashlib
import json
import re
import subprocess
import urllib.error
import urllib.request

import puffs_secrets

ITEM = "mapbox-on-puffs"
TOKEN = re.compile(r"pk\.[A-Za-z0-9_-]{20,400}\.[A-Za-z0-9_-]{10,100}")
HOME_MOST = 160                 # maps_logic.h MAPS_HOME_MAX
TRY = "https://api.mapbox.com/styles/v1/mapbox/streets-v12/static/-122.4783,37.8199,11/64x64?access_token="   # the Golden Gate Bridge


class KitError(Exception):
    """What is wrong, in plain words, never with the token in it."""


def ask(url: str) -> tuple[int, bytes]:
    try:
        with urllib.request.urlopen(urllib.request.Request(url, headers={"User-Agent": "puffs"}), timeout=15) as r:
            return r.status, r.read(200_000)
    except urllib.error.HTTPError as e:
        return e.code, b""
    except OSError:             # (its words can hold the address asked, so they are dropped)
        return 0, b""


def check(token: str, get=ask) -> None:
    """One small map of a public place. Raises KitError."""
    if token.startswith("sk."):
        raise KitError("that is a secret token (sk.). Paste the public one, it starts with pk.")
    if not TOKEN.fullmatch(token):
        raise KitError("that doesn't look like a Mapbox public token (it starts with pk.)")
    status, body = get(TRY + token)
    if status == 200 and body[:8] == b"\x89PNG\r\n\x1a\n":
        return
    raise KitError({401: "Mapbox doesn't know that token", 403: "Mapbox refused it: the token must have no URL restriction and the styles:tiles scope",
                    429: "Mapbox's limit is reached, try again later", 0: "Mapbox didn't answer"}.get(status, f"Mapbox gave no map (HTTP {status})"))


def kept() -> str | None:
    """None: nothing there (told apart from a Keychain that can't be read now, SecretError)."""
    r = puffs_secrets._run(["find-generic-password", "-s", puffs_secrets.SERVICE, "-a", ITEM])
    if r.returncode == 44:      # errSecItemNotFound
        return None
    puffs_secrets._cache.pop(ITEM, None)     # setup is another process: never an old copy
    token = puffs_secrets.get(ITEM) if not r.returncode else None
    if not token:
        raise puffs_secrets.SecretError("the Keychain can't be read now")
    return token


def kit(cfg: dict, have: str = "") -> tuple[int, bytes]:
    """For GET /map/kit?have=<the v Puffs has>. No network."""
    try:
        token = kept()
        if token is None:
            return 410, b"{}"
        if not TOKEN.fullmatch(token):
            return 503, b"{}"
        home = " ".join(str(cfg.get("home_address") or "").split())
        k = {"token": token, "home": home if len(home.encode()) <= HOME_MOST else ""}      # no home: a map, no drive time
        k["v"] = hashlib.sha256(json.dumps(k, sort_keys=True).encode()).hexdigest()[:16]
    except (puffs_secrets.SecretError, OSError, subprocess.SubprocessError, ValueError):
        return 503, b"{}"       # Puffs keeps what it has and asks again
    return (204, b"") if have == k["v"] else (200, json.dumps(k, separators=(",", ":"), ensure_ascii=False).encode())


def forget() -> bool:
    r = puffs_secrets._run(["delete-generic-password", "-s", puffs_secrets.SERVICE, "-a", ITEM])
    puffs_secrets._cache.pop(ITEM, None)
    if r.returncode not in (0, 44):
        raise puffs_secrets.SecretError("the Keychain didn't delete it")
    return r.returncode == 0
