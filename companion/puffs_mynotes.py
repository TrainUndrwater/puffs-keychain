"""A copy of the Puffs notes for the keychain's memory card, so it can answer from them while the Mac is off (29 Dec). The Mac does all the work once: it picks the notes, packs them and encrypts
each pack; the keychain keeps the packs as they come and opens them only while it answers a question.

Only the Puffs folder ("vault"), never the main Obsidian vault, and never through a link that leads out of it. Left out:
LEFT_OUT below (logs, the app's own files, email drafts and past chats, which can hold mail). Needs "voice_personal":
with the Mac off a question's matching notes go to OpenAI, as they do in a call through the Mac.

    "notes_on_puffs": false in config.json (tools/puffs_config.py set notes_on_puffs off, then restart the bridge):
    the keychain erases its copy at its next check-in.

/status carries "mn": the copy's stamp, or "off". A keychain with another stamp asks:
    GET /mynotes                  {"stamp", "packs": {"7": "<24 hex>", ...}}
    GET /mynotes?pack=7&v=<hex>   that pack
    POST /mynotes/asks {"asks": [{"do": "remember"|"forget", "text", "day"}]}
What it was asked to remember or forget with the Mac off (29 Dec): put into Memory.md, the same file the
Mac's own "remember" keeps, and that note packed again at once. The answer has the copy's new stamp; the keychain keeps
its own list until its copy has that stamp, so nothing is missing in between. The same asks again change nothing.
What it was asked to add to a list or a note then (31 Dec) comes the same way, in a body of its own:
    {"do": "list"|"note", "id": "<16 hex>", "to": "Shopping"|"Notes/Garden.md", "add": ["milk", ...]}
Each id is taken once (TAKEN). A bridge from before answers 400, and the keychain keeps them.
A line changed, taken out or put back then (31 Dec) too, in a body of its own, in order (puffs_tools.take_edits):
    {"do": "change"|"remove"|"back", "id", "to": "Lists/Shopping.md", "line": "- [ ] milk", "new": (change), "ref": (back) the id of the removal}
Only in a note the copy can hold, and only a line that is in there exactly once. The answer names those not done: "no": [ids].
A line that went is kept in REMOVED, outside the notes: 60 days at least, 500 lines; with no room nothing is taken out.
A note always lives in the same pack (by its path), so a changed note resends one small pack; a deleted one's pack comes
again without it. A pack's name is made from what is in it, so the same notes give the same name and are never resent.

A pack: AES-256-GCM of the notes, the 16-byte tag last. Key: HMAC(home key, KEY_FOR). IV: the first 12 bytes of
HMAC(key, number and notes), the pack's name in hex. So the card alone, taken out, shows nothing readable.
Inside: for each note "\\x01<changed, epoch>\\t<path>\\n<text>\\n". No name or word of a note is ever logged.
"""
from __future__ import annotations

import hashlib
import hmac
import json
import os
import re
import threading
import time
from pathlib import Path

import puffs_away
import puffs_tools

PACKS = 32                      # mynotes_logic.h's, as the two below
PACK_MAX = 64 * 1024            # one pack's notes, bytes
NOTES_MAX = 1000
TOTAL_MAX = 768 * 1024          # the whole copy; past it the oldest notes stay on the Mac
KEY_FOR = b"puffs-mynotes-v1 key"
NOTE_MAX = 40 * 1024            # of one note
LEFT_OUT = ("logs", "app", "dev", "drafts", "conversations")   # top folders
SCAN_S = 5 * 60                 # the folder is looked at this often, while the keychain checks in
AWAY_WAIT_S = 30 * 60           # notes that are only in iCloud: waited for this long before the copy goes without them


MEMORY = puffs_tools.Tools.MEMORY_FILE   # remember_logic.h's RM_NOTE; always in the copy, however old or full
ASKS_MAX = 24
TAKEN = "App/puffs-added.json"     # the ids of what was added; no words in it. App is never in the copy
REMOVED = "App/puffs-removed.json"  # the lines Puffs took out or changed, as they were
EDITS = ("change", "remove", "back")


def allowed(cfg: dict) -> bool:
    return cfg.get("voice_personal") is True and cfg.get("notes_on_puffs", True) is True


def pack_key(token: str) -> bytes:
    return hmac.new(puffs_away.home_key(token).encode(), KEY_FOR, hashlib.sha256).digest()


def seal(key: bytes, i: int, plain: bytes) -> tuple[str, bytes]:
    from cryptography.hazmat.primitives.ciphers.aead import AESGCM
    head = b"%02d" % i
    iv = hmac.new(key, head + plain, hashlib.sha256).digest()[:12]
    return iv.hex(), AESGCM(key).encrypt(iv, plain, head)


def number(rel: str) -> int:
    return hashlib.sha256(rel.encode()).digest()[0] % PACKS


def _entry(rel: str, changed: float, text: str) -> bytes:
    text = re.sub(r"[\x00-\x08\x0b-\x1f\x7f]", "", text.replace("\r\n", "\n").replace("\r", "\n"))
    name = re.sub(r"[\x00-\x1f\x7f]", " ", rel)
    whole = text.encode("utf-8", "replace")[:NOTE_MAX].decode(errors="ignore").strip()
    return f"\x01{int(changed)}\t{name}\n{whole}\n".encode("utf-8", "replace")


class Copy:
    def __init__(self, cfg: dict, log=print, live: bool = True, tools=None):
        self.tools = tools               # puffs_tools.Tools: it writes Memory.md
        self._adding = threading.Lock()
        self._folder = threading.Lock()  # one look at a time (the timer's, and the asks')
        self.cfg, self.log, self.live = cfg, log, live   # live: GPT calls are on; without them nobody could ask
        self.root = Path(cfg.get("vault") or "~/Documents/Puffs").expanduser() / (cfg.get("folder") or "")
        self.key = pack_key(cfg.get("token") or "")
        self.notes: dict = {}            # rel -> (mtime, size, entry)
        self.packs: dict = {}            # number -> (name, bytes)
        self.stamp = ""                  # "": not known yet, the keychain keeps what it has
        self.at, self.away_since = 0.0, 0.0
        self._lock, self._busy = threading.Lock(), False

    # ---- what the keychain hears
    def offer(self) -> str:
        """For /status: the stamp, "off" (erase it), or "" (say nothing). Never waits for the disk."""
        if not self.live or not allowed(self.cfg):
            return "off"
        with self._lock:
            due = not self._busy and (not self.at or time.monotonic() - self.at > SCAN_S)
            if due:
                self._busy = True
        if due:
            threading.Thread(target=self._look, daemon=True, name="mynotes").start()
        return self.stamp

    def get(self, query: dict) -> tuple[int, bytes, str]:
        if not self.live or not allowed(self.cfg):
            return 410, b"{}", "application/json"
        with self._lock:
            packs, stamp = self.packs, self.stamp
        if not stamp:
            return 503, b"{}", "application/json"
        if "pack" not in query:
            return 200, json.dumps({"stamp": stamp, "packs": {str(i): p[0] for i, p in packs.items()}}).encode(), "application/json"
        try:
            name, data = packs[int(query["pack"][0])]
        except (ValueError, KeyError, IndexError):
            return 404, b"", "application/octet-stream"
        if name != (query.get("v") or [""])[0]:   # changed since its list: the keychain asks for the list again
            return 404, b"", "application/octet-stream"
        return 200, data, "application/octet-stream"

    def asks(self, body: bytes) -> tuple[int, bytes]:
        """Taken even with the copy switched off: what was asked before that isn't lost with it."""
        try:
            asks = json.loads(body)["asks"]
            if not isinstance(asks, list) or len(asks) > ASKS_MAX:
                raise ValueError
            adds = [(a["do"], a["id"], a["to"], a["add"]) for a in asks if a.get("do") in ("list", "note")]
            for _, i, to, lines in adds:
                if not (isinstance(i, str) and re.fullmatch(r"[0-9a-f]{16}", i) and isinstance(to, str) and isinstance(lines, list) and lines
                        and all(isinstance(x, str) and x.strip() for x in lines)):
                    raise ValueError
                puffs_tools.safe_rel(to)
            edits = [a for a in asks if a.get("do") in EDITS]
            if edits and len(edits) != len(asks):
                raise ValueError
            for a in edits:
                words = [a["line"]] + ([a["new"]] if a["do"] == "change" else [])
                ids = [a["id"]] + ([a["ref"]] if a["do"] == "back" else [])
                if not (all(isinstance(i, str) and re.fullmatch(r"[0-9a-f]{16}", i) for i in ids) and isinstance(a["to"], str)
                        and all(isinstance(w, str) and w.strip() and "\n" not in w and "\r" not in w for w in words)):
                    raise ValueError
                puffs_tools.safe_rel(a["to"])
            asks = [(a["do"], a["text"], a.get("day") or "") for a in asks if a.get("do") not in ("list", "note", *EDITS)]
            if len(asks) > ASKS_MAX or not all(isinstance(x, str) for a in asks for x in a) or any(a[0] not in ("remember", "forget") for a in asks):
                raise ValueError
        except (ValueError, TypeError, KeyError, AttributeError, puffs_tools.ToolError):
            return 400, b"{}"
        if self.tools is None:
            return 503, b"{}"
        try:
            kept, gone = self.tools.take_asks(asks) if asks else (0, 0)
            refused = []
            if edits:
                with self._adding:
                    refused = self.tools.take_edits(edits, self.root / TAKEN, self.root / REMOVED, self.may_edit)
            if adds:
                with self._adding:       # one sent again while the first is still being written waits for it
                    added = self.tools.take_adds(adds, self.root / TAKEN)
            on = self.live and allowed(self.cfg)
            if on and not self.look():   # some notes are still in iCloud only: asked again later
                return 503, b"{}"
        except Exception as e:           # the disk, Obsidian or a permission: the keychain keeps them and asks again
            self.log(f"notes for Puffs: what it was asked to keep couldn't be saved yet ({e.__class__.__name__})")
            return 503, b"{}"
        if edits:
            self.log(f"notes for Puffs: {len(edits) - len(refused)} of {len(edits)} changed lines from the keychain are in the notes, {len(refused)} weren't as it had them")
        elif asks or not adds:
            self.log(f"notes for Puffs: {kept} things to remember and {gone} to forget came from the keychain")
        if adds:
            self.log(f"notes for Puffs: {added} of {len(adds)} additions to lists and notes from the keychain written, the rest were here already")
        return 200, json.dumps({"stamp": self.stamp if on else "off", **({"no": refused} if edits else {})}).encode()

    @staticmethod
    def may_edit(rel: str) -> bool:
        """A note the copy can hold (_files), and not Memory.md: "forget" has its own way."""
        parts = rel.split("/")
        return not (any(x.startswith(".") for x in parts) or (len(parts) > 1 and parts[0].casefold() in LEFT_OUT) or rel.casefold() == MEMORY.casefold())

    # ---- the folder
    def _look(self) -> None:
        try:
            self.look()
        except Exception as e:           # the disk, or the Documents permission: the last copy stands
            self.log(f"notes for Puffs: the folder couldn't be read ({e.__class__.__name__}); its copy stays as it is")
        finally:
            with self._lock:
                self.at, self._busy = time.monotonic(), False

    def _files(self):
        """(path inside, Path, stat) of each note. A folder that can't be listed raises: never taken for an empty one."""
        real = self.root.resolve()

        def failed(e):
            raise e
        for d, dirs, names in os.walk(self.root, onerror=failed):   # (links to folders aren't followed)
            here = Path(d)
            top = here == self.root
            dirs[:] = [x for x in dirs if not x.startswith(".") and not (top and x.casefold() in LEFT_OUT)
                       and not (here / x).is_symlink()]
            for n in names:
                f = here / n
                if n.startswith(".") or not n.lower().endswith(".md") or f.is_symlink() or real not in f.resolve().parents:
                    continue
                try:
                    yield f.relative_to(self.root).as_posix(), f, f.stat()
                except FileNotFoundError:   # deleted meanwhile
                    continue

    def look(self) -> bool:
        """True: the copy is as the folder is now."""
        with self._folder:
            return self._read()

    def _read(self) -> bool:
        if not self.root.is_dir():
            raise FileNotFoundError(self.root)
        notes, away = {}, []
        for rel, f, st in self._files():
            old = self.notes.get(rel)
            if old and old[:2] == (st.st_mtime, st.st_size):
                notes[rel] = old
            elif puffs_tools.is_dataless(st):   # in iCloud only: reading it here would wait for the download
                away.append(f)
                if old:
                    notes[rel] = old
            else:
                notes[rel] = (st.st_mtime, st.st_size, _entry(rel, st.st_mtime, f.read_text(encoding="utf-8", errors="replace")))
        self.notes = notes
        if away:
            puffs_tools.fetch_in_background(away)
            self.away_since = self.away_since or time.monotonic()
            if time.monotonic() - self.away_since < AWAY_WAIT_S:
                return False
        else:
            self.away_since = 0.0
        self._pack()
        return True

    def _pack(self) -> None:
        total, count, left, inside = 0, 0, 0, {}
        for rel, (_, _, entry) in sorted(self.notes.items(), key=lambda n: (n[0] != MEMORY, -n[1][0], n[0])):   # the newest first
            i = number(rel)
            if count >= NOTES_MAX or total + len(entry) > TOTAL_MAX or sum(len(e) for _, e in inside.get(i, [])) + len(entry) > PACK_MAX:
                left += 1
                continue
            inside.setdefault(i, []).append((rel, entry))
            total += len(entry)
            count += 1
        old, packs = self.packs, {}
        for i, got in sorted(inside.items()):
            packs[i] = seal(self.key, i, b"".join(e for _, e in sorted(got)))
        stamp = hashlib.sha256(json.dumps({i: p[0] for i, p in packs.items()}).encode()).hexdigest()[:12]
        if stamp == self.stamp:
            return
        with self._lock:
            self.packs, self.stamp = packs, stamp
        changed = sum(1 for i in range(PACKS) if packs.get(i) != old.get(i))
        self.log(f"notes for Puffs: {count} notes, {total // 1024} KB, {changed} packs changed" +
                 (f"; {left} didn't fit" if left else ""))
