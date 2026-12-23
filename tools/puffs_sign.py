"""Requests from the Mac tools to the keychain, signed instead of carrying the token.

The keychain's own /api server takes a single-use signature made from the sync
token (companion/puffs_away.py, signed_headers), so the token itself is never
on the Wi-Fi. Use request() wherever a tool talks to the keychain.
"""
import sys
import urllib.request
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "companion"))
import puffs_away  # noqa: E402


def request(url: str, token: str, data: bytes | None = None, method: str | None = None,
            extra: dict | None = None) -> urllib.request.Request:
    method = method or ("POST" if data is not None else "GET")
    return urllib.request.Request(url, data=data, method=method,
                                  headers=puffs_away.signed_headers(token, method, url, data or b"", extra))
