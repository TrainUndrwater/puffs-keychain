#!/usr/bin/env python3
"""Sign-ins kept in the macOS Keychain instead of plain files (audit, 18 Dec 2026).

The Google camera sign-in (which can open a live view of the cameras), the Gmail sign-ins
and the mail tokens used to sit as readable files in ~/.config/puffs. After

    python3 puffs_secrets.py migrate          shows what it would move, changes nothing
    python3 puffs_secrets.py migrate --yes    moves them
    python3 puffs_secrets.py status           where each sign-in lives now (no values shown)

each sign-in file holds only a pointer ({"keychain": "<name>"}) and the real value lives in
your login Keychain (service "puffs"), encrypted on disk and locked with the Mac. The bridge
reads and refreshes it there through /usr/bin/security; values go to `security` on its
standard input, never on a command line, and nothing here prints one.

What this does and doesn't buy: the sign-ins are no longer plain text on disk (backups,
synced folders, a sandboxed helper, anything that can only read files). A program running as
you that knows to ask `security` for them can still get them: for that, the Keychain would
have to tie each item to one signed app, which a rebuilt-on-this-Mac app can't keep.

Not moved: the bridge token and away key. The keychain's firmware build needs the same two
values in firmware/config/secrets.cfg, so the Keychain would hold a copy, not the only one.
"""
from __future__ import annotations

import base64
import json
import os
import subprocess
import sys
from pathlib import Path

SERVICE = "puffs"
SECURITY = "/usr/bin/security"
CONFIG_DIR = Path("~/.config/puffs")
POINTER = "keychain"
_cache: dict[str, str] = {}


class SecretError(Exception):
    pass


def available() -> bool:
    return sys.platform == "darwin" and Path(SECURITY).is_file()


def _run(args=None, stdin: str | None = None) -> subprocess.CompletedProcess:
    return subprocess.run([SECURITY] + (args or ["-i"]), input=stdin, capture_output=True, text=True, timeout=15)


def get(name: str) -> str | None:
    """The stored text for name, or None when there is no such item."""
    if name not in _cache:
        r = _run(["find-generic-password", "-s", SERVICE, "-a", name, "-w"])
        if r.returncode != 0 or not r.stdout.strip():
            return None
        try:
            _cache[name] = base64.b64decode(r.stdout.strip(), validate=True).decode()
        except ValueError:
            raise SecretError(f"the Keychain item for {name} isn't one Puffs wrote")
    return _cache[name]


def put(name: str, text: str) -> None:
    """Stores or replaces name. Kept as base64 so any text survives the `security` command line."""
    if not name or any(c in name for c in "\"\\\n\r"):
        raise SecretError("bad name for a Keychain item")
    b64 = base64.b64encode(text.encode()).decode()
    r = _run(stdin=f'add-generic-password -U -s {SERVICE} -a "{name}" -l "Puffs: {name}" -w "{b64}"\n')
    if r.returncode != 0 or "error" in (r.stderr or "").lower():
        raise SecretError(f"the Keychain didn't take {name}")
    _cache[name] = text


def pointer_name(path: Path) -> str | None:
    """The Keychain name a sign-in file points to, or None for an ordinary file."""
    try:
        got = json.loads(Path(path).read_text())
    except (OSError, ValueError):
        return None
    return got.get(POINTER) if isinstance(got, dict) and set(got) == {POINTER} and isinstance(got[POINTER], str) else None


def load_json(path: Path) -> dict:
    """A sign-in file's contents: from the Keychain when the file is a pointer, else the file itself.
    Raises OSError or ValueError like reading the file would."""
    path = Path(path).expanduser()
    name = pointer_name(path)
    if name is None:
        return json.loads(path.read_text())
    text = get(name)
    if text is None:
        raise OSError(f"{path.name} points to the Keychain item {name!r}, which is missing")
    return json.loads(text)


def save_json(path: Path, obj: dict, write_file) -> None:
    """Saves a sign-in where it lives: the Keychain when the file is a pointer, else write_file(path, obj)."""
    path = Path(path).expanduser()
    name = pointer_name(path)
    if name is None:
        write_file(path, obj)
    else:
        put(name, json.dumps(obj))


SHORT_LIVED = ("access_token", "expiry", "expires_in", "expires_at")
_warned: set[str] = set()


def save_refreshed(path: Path, obj: dict, write_file) -> None:
    """After an hourly token refresh. A plain file is rewritten as before. A Keychain item is
    left alone when only the short-lived access token changed: the Keychain is there for the
    long-lived sign-in, the hour's token lives in memory, and a restart just refreshes again.
    (The sandboxed bridge can read the Keychain but not write it: this write failed every hour.)
    If the long-lived part did change and the Keychain won't take it, say so once and carry on
    with the copy in memory; never an error for the caller."""
    path = Path(path).expanduser()
    name = pointer_name(path)
    if name is None:
        return write_file(path, obj)

    def lasting(d):
        return {k: v for k, v in (d or {}).items() if k not in SHORT_LIVED}
    try:
        if lasting(json.loads(get(name) or "{}")) == lasting(obj):
            return
        put(name, json.dumps(obj))
    except (SecretError, ValueError) as e:
        if name not in _warned:
            _warned.add(name)
            print(f"puffs_secrets: the new sign-in for {name} is kept in memory only ({e}); "
                  "if it stops working after a restart, run the login again", file=sys.stderr, flush=True)


# ------------------------------------------------------------------ moving them over

SIGNIN_FILES = ("google-sdm.json", "google-sdm-client.json", "gmail-client.json")


def signin_files(folder: Path) -> list[Path]:
    folder = Path(folder).expanduser()
    names = [folder / n for n in SIGNIN_FILES] + sorted(folder.glob("gmail-*.json"))
    seen, out = set(), []
    for p in names:
        if p.is_file() and p not in seen:
            seen.add(p)
            out.append(p)
    return out


def plan(folder: Path, cfg: dict) -> list[tuple[str, str]]:
    """[(what, where it is now)] for everything migrate would move."""
    out = [(p.name, "file") for p in signin_files(folder) if pointer_name(p) is None]
    for a in cfg.get("mail_accounts") or []:
        for field in ("token", "app_password"):
            if isinstance(a, dict) and a.get("name") and a.get(field) and a[field] != POINTER:
                out.append((f"mail account {a['name']} ({field})", "config.json"))
    if cfg.get("fastmail_token") and cfg["fastmail_token"] != POINTER:
        out.append(("fastmail_token (older single-account setting): move it to mail_accounts first", "config.json, left alone"))
    return out


def _write_private(path: Path, text: str) -> None:
    tmp = path.with_name(path.name + ".tmp")
    fd = os.open(tmp, os.O_CREAT | os.O_WRONLY | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w") as f:
        f.write(text)
    os.replace(tmp, path)


def migrate(folder: Path, config: Path, say=print) -> int:
    """Each value is written to the Keychain and read back before its file is changed, so a
    failure part-way leaves every sign-in readable where it was."""
    import puffs_mail
    folder, moved = Path(folder).expanduser(), 0
    for p in signin_files(folder):
        if pointer_name(p) is not None:
            continue
        text = p.read_text()
        json.loads(text)   # only real sign-in files
        name = p.stem
        put(name, text)
        _cache.pop(name, None)
        if get(name) != text:
            raise SecretError(f"{p.name}: the Keychain copy doesn't match; nothing changed for it")
        _write_private(p, json.dumps({POINTER: name}) + "\n")
        say(f"moved {p.name}")
        moved += 1
    config = Path(config).expanduser()
    if config.is_file():
        cfg, changed = json.loads(config.read_text()), False
        for a in cfg.get("mail_accounts") or []:
            for field in ("token", "app_password"):
                if isinstance(a, dict) and a.get("name") and a.get(field) and a[field] != POINTER:
                    puffs_mail.keychain_set(a["name"], a[field])
                    if puffs_mail.keychain_get(a["name"]) != a[field]:
                        raise SecretError(f"mail account {a['name']}: the Keychain copy doesn't match")
                    a[field] = POINTER
                    changed = True
                    say(f"moved mail account {a['name']} ({field})")
                    moved += 1
        if changed:
            mode = config.stat().st_mode & 0o777
            _write_private(config, json.dumps(cfg, indent=2, ensure_ascii=False) + "\n")
            os.chmod(config, mode)
    return moved


def main(argv: list[str]) -> int:
    folder, config = CONFIG_DIR.expanduser(), CONFIG_DIR.expanduser() / "config.json"
    cfg = json.loads(config.read_text()) if config.is_file() else {}
    if argv[:1] == ["status"]:
        for p in signin_files(folder):
            print(f"{p.name}: {'Keychain' if pointer_name(p) else 'plain file'}")
        for a in cfg.get("mail_accounts") or []:
            if isinstance(a, dict) and a.get("name"):
                kc = POINTER in (a.get("token"), a.get("app_password"))
                print(f"mail account {a['name']}: {'Keychain' if kc else 'config.json' if a.get('token') or a.get('app_password') else 'its own sign-in file'}")
        return 0
    if argv[:1] == ["migrate"]:
        todo = plan(folder, cfg)
        if not todo:
            print("Nothing to move: every sign-in is already in the Keychain.")
            return 0
        if "--yes" not in argv:
            print("Would move to the Keychain (run again with --yes):")
            for what, where in todo:
                print(f"  {what}  [{where}]")
            print("Then restart the bridge from the Puffs menu. Old copies may remain in Time Machine backups.")
            return 0
        if not available():
            print("The macOS Keychain isn't available here; nothing moved.", file=sys.stderr)
            return 1
        try:
            n = migrate(folder, config)
        except (SecretError, OSError, ValueError) as e:
            print(f"Stopped: {e}", file=sys.stderr)
            return 1
        print(f"Moved {n}. Restart the bridge from the Puffs menu.")
        return 0
    print(__doc__.strip())
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
