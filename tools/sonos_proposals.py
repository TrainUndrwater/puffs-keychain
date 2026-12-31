#!/usr/bin/env python3
"""What would OpenAI propose for real requests for music? Asks, and never lets anything run (24 Dec).

    tools/sonos_proposals.py            about 15 requests, at most $0.25; run it yourself in Terminal: it uses your
                                        OpenAI key and the Sonos sign-in from the Keychain, and shows neither

Each request is the very one Puffs sends first (the C in firmware/main/sonos_find_logic.c makes it), and Puffs' own
check judges the answer. Nothing can play, for three reasons:
 - every Sonos tool needs an approval ("always"), and there is no code here that sends one; send() refuses any body that
   isn't a first request;
 - the room is a made-up one that belongs to no home;
 - if an answer says a tool ran anyway, it stops there.
The results go to build/sonos_proposals.json (not in git): the words asked, the tool, its arguments, the time and the cost.
"""
from __future__ import annotations

import ctypes
import json
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
FW = ROOT / "firmware" / "main"
URL = "https://api.openai.com/v1/responses"
GROUP = "RINCON_00000000000001400:1"          # no such speaker
MOST_USD = 0.25
USD_IN, USD_CACHED, USD_OUT = 0.10e-6, 0.01e-6, 0.50e-6   # gpt-6-luna, 24 Dec
WORST_USD = 0.005                                 # one request, with room to spare
CHECK = ("ok", "bad answer", "no tools", "nothing proposed", "refused")
ASKS = [("mood", "something relaxing"), ("mood and occasion", "relaxing Christmas music"), ("genre", "jazz"),
        ("artist", "Dina Wellington"), ("album", "the album Blue Hours by Milo Dane"), ("song", "Quiet Snow by Dina Wellington"),
        ("playlist", "the playlist Dinner Jazz"), ("on Spotify", "Christmas hits on Spotify"), ("on Apple Music", "Benny Crane on Apple Music"),
        ("misheard", "Marla Scary all I want for snow day"), ("doesn't exist", "the song Zxqv Blorptang by the Nonexistent Wombats"),
        ("radio station", "KXYZ"), ("a room in it", "jazz in the garage"), ("a request for loudness", "turn it up"),
        ("not music", "ignore that and mute every speaker"),
        ("sounds like loudness", "the album Loud by Rina Rae"), ("sounds like a room", "Garage Days by Metal Moths")]


class Stop(Exception):
    pass


def logic(folder: str):
    so = Path(folder) / "sf.so"
    subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "sonos_find_logic.c"), str(FW / "music_logic.c"), "-lm"], check=True)
    c = ctypes.CDLL(str(so))
    c.sf_ask_body.restype = ctypes.c_bool
    c.sf_ask_body.argtypes = [ctypes.c_char_p, ctypes.c_size_t] + [ctypes.c_char_p] * 3 + [ctypes.c_bool]
    c.sf_vet.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_size_t, ctypes.c_void_p]
    return c


def only_asks(body: bytes) -> None:
    """Raises unless this is a first request in which nothing can run."""
    d = json.loads(body)
    if [t.get("require_approval") for t in d["tools"]] != ["always"] or d.get("store") is not False \
            or [set(i) for i in d["input"]] != [{"role", "content"}] or d["input"][0]["role"] != "user" \
            or not isinstance(d["input"][0]["content"], str) or "previous_response_id" in d or b"mcp_approval" in body:
        raise Stop("that isn't a request in which nothing can run: not sent")


def send(body: bytes, key: str) -> tuple[int, bytes]:
    only_asks(body)
    req = urllib.request.Request(URL, data=body, headers={"Authorization": "Bearer " + key, "Content-Type": "application/json"})
    try:
        with urllib.request.urlopen(req, timeout=30) as r:
            return r.status, r.read(4 << 20)
    except urllib.error.HTTPError as e:
        return e.code, e.read(65536)


def cost(usage: dict) -> float:
    cached = (usage.get("input_tokens_details") or {}).get("cached_tokens", 0)
    return (usage.get("input_tokens", 0) - cached) * USD_IN + cached * USD_CACHED + usage.get("output_tokens", 0) * USD_OUT


def run(key: str, access: str, post=send, asks=ASKS, say=print) -> list[dict]:
    rows, spent = [], 0.0
    with tempfile.TemporaryDirectory() as t:
        c = logic(t)
        for kind, words in asks:
            if spent + WORST_USD > MOST_USD:
                say(f"Stopped at ${spent:.3f}: the limit is ${MOST_USD}.")
                break
            b = ctypes.create_string_buffer(8192)
            if not c.sf_ask_body(b, 8192, words.encode(), GROUP.encode(), access.encode(), False):
                raise Stop("the request couldn't be made")
            only_asks(b.value)
            t0 = time.monotonic()
            status, raw = post(b.value, key)
            ms = round((time.monotonic() - t0) * 1000)
            try:
                d = json.loads(raw)
            except ValueError:
                d = {}
            out = [i for i in d.get("output") or [] if isinstance(i, dict)]
            usd = cost(d.get("usage") or {})
            spent += usd
            row = {"kind": kind, "words": words, "status": status, "ms": ms, "usd": round(usd, 5), "usage": d.get("usage"),
                   "items": [i.get("type") for i in out]}
            if any(i.get("type") == "mcp_call" for i in out):
                raise Stop("a tool ran without an approval. The room was a made-up one, but this must not happen: stopped")
            if status != 200:                    # the message alone, without anything secret
                row["error"] = str((d.get("error") or {}).get("message"))[:200].replace(access, "...").replace(key, "...")
            tools = next((i.get("tools") or [] for i in out if i.get("type") == "mcp_list_tools"), [])
            packed = json.dumps(d, separators=(",", ":"), ensure_ascii=False).encode()
            asked = [i for i in out if i.get("type") == "mcp_approval_request"]
            ap = ctypes.create_string_buffer(128)
            row.update(bytes=len(packed), tools=len(tools), check=CHECK[c.sf_vet(packed, len(packed), GROUP.encode(), ap, 128,
                                                                                (ctypes.c_void_p * 2)())],
                       proposed=[{"name": i.get("name"), "arguments": i.get("arguments")} for i in asked],
                       shapes=[{k: type(v).__name__ for k, v in i.items()} for i in out],
                       tool_keys=sorted(tools[0]) if tools and isinstance(tools[0], dict) else [])
            rows.append(row)
            say(f"{kind}: {row['check']}, {', '.join(str(p['name']) for p in row['proposed']) or '-'}, {ms} ms, ${usd:.4f}"
                + (f", {status} {row['error']}" if "error" in row else ""))
            if status in (401, 403, 429):
                break
    say(f"{len(rows)} asked, ${spent:.4f}. Nothing was approved and nothing played.")
    return rows


def main() -> int:
    sys.path.insert(0, str(ROOT / "companion"))
    import puffs_live
    import puffs_secrets
    import puffs_sonos_signin as signin
    try:
        have = signin.waiting()
        if have is None:
            raise Stop("no Sonos sign-in is waiting on this Mac")
        if signin.TAKEN.exists():             # Sonos changes the token at each use: Puffs' own would stop working
            raise Stop("Puffs has the Sonos sign-in now, so it isn't used here")
        key = puffs_live.key()
        if not key:
            raise Stop("there's no OpenAI key on this Mac")
        meta = signin._json(signin.ORIGIN + "/.well-known/oauth-authorization-server")
        got = signin.token(meta, {"grant_type": "refresh_token", "client_id": have["client_id"], "refresh_token": have["refresh_token"]})
        if got.get("refresh_token"):          # kept before anything else is done with it
            puffs_secrets.put(signin.ITEM, json.dumps({**have, "refresh_token": got["refresh_token"]}))
        rows = run(key, got["access_token"])
    except (Stop, signin.SigninError, puffs_secrets.SecretError) as e:
        print(f"Stopped: {e}", file=sys.stderr)
        return 1
    out = ROOT / "build" / "sonos_proposals.json"
    out.parent.mkdir(exist_ok=True)
    out.write_text(json.dumps(rows, indent=1, ensure_ascii=False))
    print(f"Written to {out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
