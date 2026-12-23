"""The link password swap (owner, 22 Dec 6:02 PM: "Yes, swap it once"): a new sync token for the Mac and the keychain,
handed over the home link, never over USB, never written to a log.

1. A backup of config.json (config.json.bak-rekey-<time>, 600).
2. The keychain gets the new home key, masked (puffs_away.rekey_mask), in a request signed with the current one: it keeps
   it waiting and still takes the old one.
3. config.json gets the new token, and the old one as token_prev: the home port takes both (puffs_away.home_keys_follow).
4. A request signed with the new key: the keychain answers, and from then on only the new one works there.
5. token_prev goes. If 2 or 4 fail, the config goes back to the old token; the keychain still has its old key.
"""
import json
import os
import secrets
import shutil
import time
import urllib.error
import urllib.request
from pathlib import Path

import puffs_away


def _write(path: Path, cfg_file: dict) -> None:
    # In place, no new file: the bridge the Mac app starts may not make files in ~/.config/puffs (22 Dec 8:46 PM:
    # "Operation not permitted" on the backup). The backup is made first, by tools/puffs_rekey.py.
    text = json.dumps(cfg_file, indent=2) + "\n"
    fd = os.open(path, os.O_WRONLY | os.O_TRUNC)
    with os.fdopen(fd, "w") as f:
        f.write(text)
        f.flush()
        os.fsync(f.fileno())


def _set(cfg: dict, path: Path | None, token: str, prev: str | None) -> None:
    """The token (and the old one, or none) into config.json and the running config, keys only touched"""
    data = json.loads(path.read_text()) if path else {}
    data["token"] = token
    data.pop("token_prev", None)
    cfg["token"] = token
    cfg.pop("token_prev", None)
    if prev:
        data["token_prev"] = prev
        cfg["token_prev"] = prev
    if path:
        _write(path, data)
    puffs_away.home_keys_follow(cfg)


def _send(opener, url: str, method: str, token: str) -> int:
    req = urllib.request.Request(url, data=b"" if method == "POST" else None, method=method,
                                 headers=puffs_away.signed_headers(token, method, url))
    try:
        with opener(req, timeout=8) as r:
            r.read()
            return r.status
    except urllib.error.HTTPError as e:
        return e.code


def rekey(cfg: dict, ip: str, path: Path, opener=None, log=print, now=time.time, backup: str = "", write: bool = True) -> dict:
    """{"ok": bool, "step": what happened}. Neither token is ever in what it returns or logs."""
    if opener is None:
        import puffs_sync
        opener = puffs_sync._NO_REDIRECT.open
    old = cfg.get("token") or ""
    if len(old) < 16 or not ip:
        return {"ok": False, "step": "no keychain address or no token"}
    if backup:   # made by the Mac tool (it may make files there; the bridge may not)
        if "/" in backup or not backup.startswith(path.name + ".bak-rekey-"):
            return {"ok": False, "step": "no backup of config.json to fall back on"}
        b = path.with_name(backup)
        try:   # (the bridge may not be able to open a file the tool made: it checked the backup itself, 8:54 PM)
            ok = b.is_file() and json.loads(b.read_text()).get("token") == old
        except OSError:
            ok = b.exists()
        if not ok:
            return {"ok": False, "step": "no backup of config.json to fall back on"}
        backup = b
    else:
        backup = path.with_name(path.name + time.strftime(".bak-rekey-%Y%m%d-%H%M%S", time.localtime(now())))
        try:
            shutil.copyfile(path, backup)
            os.chmod(backup, 0o600)
        except OSError as e:
            return {"ok": False, "step": f"couldn't back up config.json ({type(e).__name__}); nothing changed"}
    try:
        if write:
            _write(path, json.loads(path.read_text()))   # writable at all? (same contents) before Puffs is told anything
    except OSError as e:
        return {"ok": False, "step": f"config.json can't be written ({type(e).__name__}); nothing changed", "backup": backup.name}
    new = secrets.token_urlsafe(32)
    nonce = secrets.token_hex(16)
    masked = puffs_away.rekey_mask(puffs_away.home_key(old), nonce, puffs_away.home_key(new))
    try:
        code = _send(opener, f"http://{ip}/api/homekey?nonce={nonce}&key={masked}", "POST", old)
    except OSError as e:
        return {"ok": False, "step": f"the keychain didn't answer the handover ({type(e).__name__})", "backup": backup.name}
    if code != 200:
        return {"ok": False, "step": f"the keychain refused the handover ({code})", "backup": backup.name}
    log("rekey: the keychain holds the new key, waiting for its first use")
    _set(cfg, path if write else None, new, old)
    try:
        code = _send(opener, f"http://{ip}/api/status", "GET", new)
    except OSError:
        code = 0
    if code != 200:
        _set(cfg, path if write else None, old, None)
        log("rekey: the keychain didn't take the new key; back to the old one (still its key)")
        return {"ok": False, "step": f"the new key wasn't taken ({code}); config back to the old token", "backup": backup.name}
    _set(cfg, path if write else None, new, None)
    log("rekey: done; the keychain and the Mac use the new key, the old one no longer works")
    out = {"ok": True, "step": "swapped", "backup": backup.name}
    if not write:   # the Mac tool writes config.json (the bridge the app starts may not: 22 Dec 8:55 PM); never logged
        out["new"] = new
    return out
