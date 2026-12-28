"""Email a picture Puffs made: "send this to me", "send the crow to Sam" (25 Dec).

The drawings live on the keychain's card, so the Mac fetches the one meant, once, when asked (GET /api/pictures and
/api/pictures/<id>.jpg|gif, firmware sync.c), and hands it to puffs_mail.

Who gets it (25 Dec): it is really sent only to the owner and to the people the owner listed. For
anyone else it is saved as a draft, never sent. The list lives in ~/.config/puffs/config.json, never in the repo:

    "mail_me": "you@example.com",
    "mail_send_to": [{"name": "Dana", "aliases": ["my sister"], "address": "dana@example.org"}]

Only the owner edits it: no tool can add to it, and an address said aloud or read in a mail never counts.
"""
from __future__ import annotations

import json
import re
import urllib.error
import urllib.parse

ADDR = re.compile(r"[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,}")
ME = {"me", "myself", "self", "my email", "my inbox", "i"}
THIS = {"", "this", "it", "that", "this one", "that one", "this picture", "that picture", "the picture", "the drawing",
        "this drawing", "that drawing", "last", "latest", "newest", "the last one", "the latest one"}
SEEN_S = 180                    # a drawing looked at full screen this recently is "this", unless a newer one was made since
MOST = 8 * 1024 * 1024
SMALL = {"a", "an", "the", "of", "my", "our", "picture", "drawing", "image", "one", "with", "and", "in", "on", "that", "this"}


class PictureError(Exception):
    """A problem to say in a few plain words."""


def norm(s) -> str:
    return " ".join(re.sub(r"[^\w\s'@.+-]", " ", str(s or "").lower()).split()).strip(" .")


def is_me(to) -> bool:
    return norm(to) in ME


# ------------------------------------------------------------------ which picture

def pick(listing: dict, which: str = "") -> dict:
    """The drawing meant. listing: {"pictures": newest first [{"id", "name", "ago", "anim"}], "seen": id, "seen_ago": s,
    "drawing": one is still being made}. No words: the one they were just looking at, else the newest."""
    pics = [p for p in listing.get("pictures") or [] if isinstance(p, dict) and isinstance(p.get("id"), int) and p["id"] > 0]
    want = norm(which)
    if want in THIS:
        if listing.get("drawing"):
            raise PictureError("That picture is still being drawn. Ask again once it's on the screen.")
        if not pics:
            raise PictureError("There are no pictures on Puffs yet.")
        seen, ago = listing.get("seen"), listing.get("seen_ago")
        if isinstance(ago, (int, float)) and 0 <= ago <= SEEN_S:
            newest = pics[0].get("ago")
            made_since = isinstance(newest, (int, float)) and 0 <= newest < ago
            hit = next((p for p in pics if p["id"] == seen), None)
            if hit and not made_since:
                return hit
        return pics[0]
    words = {w for w in re.findall(r"\w+", want) if w not in SMALL}
    score = [(len(words & set(re.findall(r"\w+", norm(p.get("name"))))), p) for p in pics]
    best = max((n for n, _ in score), default=0)
    if not words or best == 0:
        names = ", ".join(str(p.get("name") or "a drawing") for p in pics[:4])
        raise PictureError("No picture by that name." + (f" The latest are: {names}." if names else ""))
    return next(p for n, p in score if n == best)      # newest of the best matches


def fetch(dev, which: str = "") -> tuple[dict, str, str, bytes]:
    """(the drawing, file name, type, bytes) from the keychain. An animated one as its GIF when the card still has it."""
    try:
        got = pick(dev.json("GET", "/api/pictures"), which)
        for ext, kind in ((("gif", "gif"),) if got.get("anim") else ()) + (("jpg", "jpeg"),):
            try:
                with dev._req("GET", f"/api/pictures/{got['id']}.{ext}") as r:
                    data = r.read(MOST + 1)
            except urllib.error.HTTPError as e:
                if e.code == 404 and ext == "gif":     # made before the GIFs were kept: its still
                    continue
                raise
            if len(data) > MOST or not data.startswith(b"GIF8" if ext == "gif" else b"\xff\xd8"):
                raise PictureError("The picture didn't come across whole. Try again.")
            if ext == "jpg" and b"\xff\xd9" not in data[-32:] or ext == "gif" and not data.rstrip(b"\0").endswith(b";"):
                raise PictureError("The picture didn't come across whole. Try again.")
            stem = re.sub(r"[^A-Za-z0-9]+", "-", str(got.get("name") or "drawing")).strip("-")[:50] or "drawing"
            return got, f"{stem}.{ext}", f"image/{kind}", data
    except urllib.error.HTTPError as e:
        raise PictureError("Puffs needs its next update before it can hand over pictures." if e.code in (404, 405)
                           else "Puffs didn't hand over the picture.") from None
    except (OSError, ValueError) as e:
        raise PictureError("The Mac couldn't fetch the picture from Puffs. Both need to be on the home Wi-Fi.") from e
    raise PictureError("Puffs didn't hand over the picture.")


# ------------------------------------------------------------------ who it is for

def owner(cfg: dict) -> str:
    a = str(cfg.get("mail_me") or "").strip()
    return a if ADDR.fullmatch(a) else ""


def people(cfg: dict) -> list[dict]:
    """The owner's list, only the entries that are whole."""
    out = []
    for p in cfg.get("mail_send_to") or []:
        if isinstance(p, dict) and norm(p.get("name")) and ADDR.fullmatch(str(p.get("address") or "").strip()):
            out.append({"name": str(p["name"]).strip(), "address": str(p["address"]).strip(),
                        "says": {norm(x) for x in [p["name"], *(p.get("aliases") or [])] if norm(x)}})
    return out


def may_send(cfg: dict, address: str) -> bool:
    """The one gate in front of every real send."""
    a = str(address or "").strip().lower()
    return bool(a) and a in {owner(cfg).lower(), *(p["address"].lower() for p in people(cfg))}


def recipient(cfg: dict, to: str, contacts) -> dict:
    """{"name", "address", "send"}: the owner, someone on the list, else someone in Contacts (a draft)."""
    who = norm(to)
    if not who:
        raise PictureError("Who should it go to?")
    if is_me(who) or (owner(cfg) and who == owner(cfg).lower()):
        if not owner(cfg):
            raise PictureError("The Mac doesn't know your own address yet (mail_me in the settings file).")
        return {"name": "you", "address": owner(cfg), "send": True, "me": True}
    bare = re.sub(r"^(?:my|our)\s+", "", who)
    hits = [p for p in people(cfg) if who in p["says"] or bare in p["says"] or f"my {bare}" in p["says"]]
    if len(hits) > 1:
        raise PictureError("Which one: " + " or ".join(p["name"] for p in hits) + "?")
    if hits:
        return {"name": hits[0]["name"], "address": hits[0]["address"], "send": True, "me": False}
    # not on the list: a draft. Contacts looks for the first name alone when the whole name isn't there, so check it
    found = {}
    if "@" not in who:
        want = set(re.findall(r"\w+", re.sub(r"'s\b", "", bare)))
        for line in contacts(to):
            name = str(line).split(";")[0].strip()
            mails = ADDR.findall(str(line))
            if mails and want and want <= set(re.findall(r"\w+", norm(name))):
                found.setdefault(name, mails[0])
    if len(found) > 1:
        raise PictureError("Which one: " + " or ".join(list(found)[:4]) + "?")
    name, address = next(iter(found.items()), (str(to).strip()[:60], ""))
    return {"name": name, "address": address, "send": False, "me": False}
