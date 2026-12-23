"""The link password swap, once (owner, 22 Dec 6:02 PM "Yes, swap it once"; 6:42 PM "Claude changes that one line").

  python3 tools/puffs_rekey.py swap          the bridge hands Puffs a new key and switches (companion/puffs_rekey.py)
  python3 tools/puffs_rekey.py secrets-line  firmware/config/secrets.cfg's CONFIG_PUFFS_SYNC_TOKEN line to the new token,
                                             nothing else in it read out or changed; a backup in ~/.config/puffs

Neither token is printed. The bridge has to be running (it reaches the keychain; this Mac's shell may not).
"""
import hashlib
import json
import os
import shutil
import sys
import time
import urllib.error
import urllib.request
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import puffs_sign  # noqa: E402

CONFIG = Path.home() / ".config" / "puffs" / "config.json"
SECRETS = Path(__file__).resolve().parent.parent / "firmware" / "config" / "secrets.cfg"
KEY = "CONFIG_PUFFS_SYNC_TOKEN="


def swap() -> int:
    cfg = json.loads(CONFIG.read_text())
    backup = CONFIG.with_name(CONFIG.name + time.strftime(".bak-rekey-%Y%m%d-%H%M%S"))   # made here: the bridge may not make files
    shutil.copyfile(CONFIG, backup)
    os.chmod(backup, 0o600)
    if json.loads(backup.read_text()).get("token") != cfg.get("token"):
        print(json.dumps({"ok": False, "step": "backup doesn't match config.json"}))
        return 1
    url = f"http://127.0.0.1:{cfg.get('bridge_port', 8765)}/api/rekey?backup={backup.name}"
    try:
        with urllib.request.urlopen(puffs_sign.request(url, cfg["token"], data=b"", method="POST"), timeout=60) as r:
            out = json.loads(r.read())
    except urllib.error.HTTPError as e:
        out = json.loads(e.read() or b"{}")
    if out.get("ok") and out.get("new"):   # config.json written here, in place, only its token (the bridge already uses it)
        data = json.loads(CONFIG.read_text())
        data["token"] = out["new"]
        data.pop("token_prev", None)
        fd = os.open(CONFIG, os.O_WRONLY | os.O_TRUNC)
        with os.fdopen(fd, "w") as f:
            f.write(json.dumps(data, indent=2) + "\n")
        out["step"] += "; config.json has the new token"
    print(json.dumps({k: out.get(k) for k in ("ok", "step", "backup")}))
    return 0 if out.get("ok") else 1


def secrets_line() -> int:
    new = json.loads(CONFIG.read_text())["token"]
    raw = SECRETS.read_bytes()
    lines = raw.split(b"\n")
    hits = [i for i, l in enumerate(lines) if l.startswith(KEY.encode())]
    if len(hits) != 1:
        print(f"expected one {KEY} line, found {len(hits)}: nothing changed")
        return 1
    others = lambda ls: hashlib.sha256(b"\n".join(l for i, l in enumerate(ls) if i != hits[0])).hexdigest()
    before = others(lines)
    backup = CONFIG.parent / time.strftime("secrets.cfg.bak-%Y%m%d-%H%M%S")   # outside the repo: never in git
    shutil.copy2(SECRETS, backup)
    os.chmod(backup, 0o600)
    lines[hits[0]] = (KEY + '"' + new + '"').encode()
    tmp = SECRETS.with_name(SECRETS.name + ".tmp")
    tmp.write_bytes(b"\n".join(lines))
    os.chmod(tmp, os.stat(SECRETS).st_mode & 0o777)
    os.replace(tmp, SECRETS)
    after_lines = SECRETS.read_bytes().split(b"\n")
    same = len(after_lines) == len(lines) and others(after_lines) == before
    print(f"secrets.cfg: line {hits[0] + 1} replaced; {len(lines)} lines before and after; every other line "
          f"{'unchanged (same hash)' if same else 'CHANGED: check it'}; backup {backup.name}")
    return 0 if same else 1


if __name__ == "__main__":
    sys.exit({"swap": swap, "secrets-line": secrets_line}.get(sys.argv[1] if len(sys.argv) > 1 else "", lambda: print(__doc__) or 2)())
