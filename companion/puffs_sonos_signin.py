#!/usr/bin/env python3
"""Sonos' sign-in for the keychain, once.

    python3 puffs_sonos_signin.py            opens Sonos' own sign-in page in your browser, then hands the sign-in to Puffs
    python3 puffs_sonos_signin.py status     is one waiting here for Puffs? (nothing secret shown)
    python3 puffs_sonos_signin.py forget     deletes the one waiting here

You sign in to Sonos yourself; this never sees the password. What comes back (a refresh token) waits in the login
Keychain until Puffs, at home, has taken it over the sealed link and has it in its own flash; then the Mac's copy is
deleted here, because Sonos may change the token at each use and only one place can follow that. After that the Mac isn't needed.
To take Puffs' access away: the Sonos app or account.sonos.com, connected services.

Sonos' music tools are looked up when they are used, never by a name written here (Sonos' MCP terms, 4.3 and 7).
"""
from __future__ import annotations

import base64
import hashlib
import http.server
import json
import secrets
import statistics
import subprocess
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
import webbrowser
from pathlib import Path

import puffs_secrets

ORIGIN = "https://mcp.ws.sonos.com"
MCP = ORIGIN + "/mcp"
ITEM = "sonos-signin"                    # the Keychain item waiting for Puffs
TAKEN = Path("~/.cache/puffs/sonos-taken").expanduser()   # the bridge (which can't write the Keychain) notes the id Puffs has
WAIT_SIGNIN_S, WAIT_PUFFS_S = 3600, 300
MOST = 4 * 1024 * 1024


class SigninError(Exception):
    pass


class _NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *a, **k):
        return None


def _open(url: str, data: bytes | None = None, headers: dict | None = None, timeout: float = 15):
    if not url.startswith(ORIGIN + "/"):
        raise SigninError("Sonos named an address that isn't its own")
    return urllib.request.build_opener(_NoRedirect()).open(urllib.request.Request(url, data=data, headers=headers or {}), timeout=timeout)


def _json(url: str, data: bytes | None = None, headers: dict | None = None) -> dict:
    try:
        with _open(url, data, headers) as r:
            got = json.loads(r.read(MOST))
    except urllib.error.HTTPError as e:      # never its body: it can repeat what was sent
        raise SigninError(f"Sonos answered {e.code}") from None
    except (OSError, ValueError) as e:
        raise SigninError(f"no answer from Sonos ({type(e).__name__})") from None
    if not isinstance(got, dict):
        raise SigninError("Sonos sent an unexpected answer")
    return got


# ---- the bridge's side: runs in its sandbox, so it only reads the Keychain
def waiting() -> dict | None:
    puffs_secrets._cache.pop(ITEM, None)     # another program (this one, run by hand) writes it
    try:
        d = json.loads(puffs_secrets.get(ITEM) or "null")
    except ValueError:
        return None
    finally:
        puffs_secrets._cache.pop(ITEM, None)
    return d if isinstance(d, dict) and all(isinstance(d.get(k), str) and d[k] for k in ("id", "client_id", "refresh_token")) else None


def kit(have: str = "", taken: Path | None = None) -> tuple[int, bytes]:
    """For GET /sonos/kit?have=<the id Puffs has in flash>. 204: nothing for it, or it has this one already."""
    try:
        d = waiting()
    except (puffs_secrets.SecretError, OSError, subprocess.SubprocessError):
        return 503, b"{}"                     # it can't be read now: Puffs asks again
    if d is None:
        return 204, b""
    if have == d["id"]:
        path = taken or TAKEN
        try:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(have)            # an id made up here, nothing of Sonos'
        except OSError:
            pass
        return 204, b""
    return 200, json.dumps({k: d[k] for k in ("id", "client_id", "refresh_token")}).encode()


# ---- by hand
def forget() -> None:
    r = puffs_secrets._run(["delete-generic-password", "-s", puffs_secrets.SERVICE, "-a", ITEM])
    puffs_secrets._cache.pop(ITEM, None)
    if r.returncode not in (0, 44):          # 44: there was none
        raise SigninError("the Keychain didn't delete the waiting sign-in")


def register(meta: dict, redirect: str) -> str:
    got = _json(meta["registration_endpoint"], json.dumps({
        "client_name": "Puffs", "redirect_uris": [redirect], "grant_types": ["authorization_code", "refresh_token"],
        "response_types": ["code"], "token_endpoint_auth_method": "none"}).encode(), {"Content-Type": "application/json"})
    if not isinstance(got.get("client_id"), str):
        raise SigninError("Sonos didn't give Puffs a client id")
    return got["client_id"]


def token(meta: dict, form: dict) -> dict:
    got = _json(meta["token_endpoint"], urllib.parse.urlencode({**form, "resource": MCP}).encode(),
                {"Content-Type": "application/x-www-form-urlencoded"})
    if not isinstance(got.get("access_token"), str):
        raise SigninError("Sonos gave no pass")
    return got


def browser_code(meta: dict, scopes: list, opener=webbrowser.open) -> tuple[str, str, str, str]:
    """(client id, code, verifier, redirect), from the person signing in on Sonos' page."""
    verifier, state, got = secrets.token_urlsafe(64), secrets.token_urlsafe(24), {}

    class H(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            u = urllib.parse.urlsplit(self.path)
            q = {k: v[0] for k, v in urllib.parse.parse_qs(u.query).items()}
            if u.path != "/callback" or not secrets.compare_digest(q.get("state", ""), state):
                return self.send_error(404)
            got.update(q)
            self.send_response(200)
            self.send_header("Content-Type", "text/plain; charset=utf-8")
            self.end_headers()
            self.wfile.write(b"Puffs is signed in to Sonos. You can close this tab." if "code" in q
                             else b"The Sonos sign-in didn't finish.")

        def log_message(self, *a):           # the address holds the code
            pass

    with http.server.HTTPServer(("127.0.0.1", 0), H) as srv:
        srv.timeout = 1
        redirect = f"http://127.0.0.1:{srv.server_port}/callback"
        client = register(meta, redirect)
        challenge = base64.urlsafe_b64encode(hashlib.sha256(verifier.encode()).digest()).decode().rstrip("=")
        url = meta["authorization_endpoint"] + "?" + urllib.parse.urlencode({
            "response_type": "code", "client_id": client, "redirect_uri": redirect, "state": state, "scope": " ".join(scopes),
            "code_challenge": challenge, "code_challenge_method": "S256", "resource": MCP})
        if not url.startswith(ORIGIN + "/"):
            raise SigninError("Sonos named a sign-in page that isn't its own")
        print("Opening Sonos' sign-in page. Sign in there and allow Puffs.", flush=True)
        opener(url)
        end = time.monotonic() + WAIT_SIGNIN_S
        while not got and time.monotonic() < end:
            srv.handle_request()
    if "code" not in got:
        raise SigninError("the sign-in wasn't finished")
    return client, got["code"], verifier, redirect


class Mcp:
    """Just enough of MCP (streamable HTTP) to time it, read-only."""

    def __init__(self, access: str):
        self.access, self.session, self.n = access, "", 0

    def ask(self, method: str, params: dict | None = None, note: bool = False) -> dict:
        self.n += 1
        body = {"jsonrpc": "2.0", "method": method, **({"params": params} if params is not None else {}), **({} if note else {"id": self.n})}
        h = {"Authorization": "Bearer " + self.access, "Content-Type": "application/json",
             "Accept": "application/json, text/event-stream", **({"Mcp-Session-Id": self.session} if self.session else {})}
        try:
            with _open(MCP, json.dumps(body).encode(), h, 20) as r:
                self.session = r.headers.get("Mcp-Session-Id") or self.session
                raw = r.read(MOST).decode("utf-8", "replace")
        except urllib.error.HTTPError as e:
            raise SigninError(f"Sonos' music tools answered {e.code}") from None
        if note:
            return {}
        for part in [raw] + [x[5:] for x in raw.splitlines() if x.startswith("data:")]:
            try:
                d = json.loads(part)
            except ValueError:
                continue
            if isinstance(d, dict) and d.get("id") == self.n:
                return d.get("result") or {}
        raise SigninError("Sonos' music tools sent no answer")

    def hello(self):
        self.ask("initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "Puffs", "version": "1"}})
        self.ask("notifications/initialized", note=True)


def measure(access: str, times: int = 5) -> list[str]:
    """How long Sonos takes, read-only: its tool list, and the one tool that lists the rooms (found in that list, now)."""
    m, out = Mcp(access), []
    m.hello()

    def timed(what, ask):
        ms, got = [], None
        for _ in range(times):
            t = time.monotonic()
            got = ask()
            ms.append(round((time.monotonic() - t) * 1000))
        out.append(f"{what}: {statistics.median(ms)} ms in the middle ({min(ms)} to {max(ms)}, {times} times)")
        return got
    tools = (timed("tool list", lambda: m.ask("tools/list")) or {}).get("tools") or []
    out.append(f"{len(tools)} tools, {len(json.dumps(tools, separators=(',', ':')).encode()) // 1024} KB")
    rooms = [t for t in tools if (t.get("annotations") or {}).get("readOnlyHint") is True and not (t.get("inputSchema") or {}).get("required")
             and "household" in str(t.get("description")).lower() and "group" in str(t.get("description")).lower()]
    if len(rooms) == 1:
        timed("room list", lambda: m.ask("tools/call", {"name": rooms[0]["name"], "arguments": {}}))
    else:
        out.append("room list: not timed (no single read-only tool for it)")
    return out


def sign_in(opener=webbrowser.open) -> int:
    meta = _json(ORIGIN + "/.well-known/oauth-authorization-server")
    scopes = _json(ORIGIN + "/.well-known/oauth-protected-resource").get("scopes_supported") or []
    client, code, verifier, redirect = browser_code(meta, scopes, opener)
    first = token(meta, {"grant_type": "authorization_code", "client_id": client, "code": code, "code_verifier": verifier, "redirect_uri": redirect})
    if not isinstance(first.get("refresh_token"), str):
        raise SigninError("Sonos gave no lasting sign-in")
    id_ = secrets.token_hex(8)

    def keep(refresh: str) -> None:
        puffs_secrets.put(ITEM, json.dumps({"id": id_, "client_id": client, "refresh_token": refresh}))
    TAKEN.unlink(missing_ok=True)
    print(f"Signed in. Each pass is good for {first.get('expires_in', '?')} s.")
    again = token(meta, {"grant_type": "refresh_token", "client_id": client, "refresh_token": first["refresh_token"]})
    new = again.get("refresh_token") or first["refresh_token"]
    keep(new)                                # after the one try here: Puffs gets the newest
    print("The refresh token " + ("changes at each use." if new != first["refresh_token"] else "stays the same."))
    print(f"Lengths: pass {len(again['access_token'])}, refresh {len(new)} characters.")
    try:
        print("\n".join(measure(again["access_token"])))
    except (SigninError, OSError) as e:
        print(f"Not timed: {e}")
    print("Now switch on Settings > AI > Find any music on Puffs, at home. Waiting for Puffs to take the sign-in...", flush=True)
    end = time.monotonic() + WAIT_PUFFS_S
    while time.monotonic() < end:
        if tidy(id_):
            print("Puffs has it. The Mac's copy is deleted.")
            return 0
        time.sleep(3)
    print("Puffs hasn't taken it yet. It will when it's on, at home, with the switch on. Then run: puffs_sonos_signin.py status")
    return 0


def tidy(id_: str) -> bool:
    """Deletes the Mac's copy once Puffs has this very one in flash."""
    try:
        if TAKEN.read_text().strip() != id_:
            return False
    except OSError:
        return False
    forget()
    TAKEN.unlink(missing_ok=True)
    return True


def main(argv: list[str]) -> int:
    try:
        if not argv:
            return sign_in()
        if argv == ["status"]:
            d = waiting()
            print("Nothing is waiting here." if d is None else "Puffs has it. The Mac's copy is deleted." if tidy(d["id"])
                  else "A sign-in is waiting here for Puffs.")
            return 0
        if argv == ["forget"]:
            forget()
            print("Deleted.")
            return 0
    except (SigninError, puffs_secrets.SecretError) as e:
        print(f"Stopped: {e}", file=sys.stderr)
        return 1
    print(__doc__.strip())
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
