#!/usr/bin/env python3
"""The bridge's on/off switches in ~/.config/puffs/config.json, for the Mac app (18 Dec).

    puffs_config.py get               the switches as JSON
    puffs_config.py set cameras off   change one (the names are in SWITCHES)

Only these switches are touched: every other key, its order and the file's
0600 mode stay as they are. The first change keeps a copy next to it
(config.json.before-mac-app). Prints no secrets: the away key is reported only
as set or not set. A change takes effect when the bridge restarts.
"""
import json
import os
import sys
import tempfile
from pathlib import Path

CONFIG = Path(os.environ.get("PUFFS_CONFIG", "~/.config/puffs/config.json")).expanduser()

# name -> (path in config.json, value when the key is missing)
SWITCHES = {
    "cameras": (("cameras", "enabled"), False),
    "watch": (("watch",), True),
    "sonos": (("sonos",), True),
    "away": (("away",), True),
    # what OpenAI may have (the panel's "What OpenAI can see"); off until the owner says yes
    "live_voice": (("live_voice",), False),
    "voice_personal": (("voice_personal",), False),
    "voice_private": (("voice_private",), False),
    "voice_cameras": (("voice_cameras",), False),
    "gpt_pictures": (("gpt_pictures",), False),
    # the Puffs notes copied to its memory card (puffs_mynotes.py); off: the keychain erases its copy
    "notes_on_puffs": (("notes_on_puffs",), True),
}


def load(path: Path = CONFIG) -> dict:
    return json.loads(path.read_text()) if path.exists() else {}


def get(cfg: dict) -> dict:
    out = {}
    for name, (keys, default) in SWITCHES.items():
        v = cfg
        for k in keys:
            v = v.get(k, default) if isinstance(v, dict) else default
        out[name] = bool(v)
    out["away_set"] = bool(cfg.get("away_key"))
    out["cameras_set"] = isinstance(cfg.get("cameras"), dict)
    out["long_jobs"] = False   # Mac jobs are gone (30 Dec); an app from before that can't read this without it
    out["tts"] = cfg.get("tts", "say")
    return out


def set_switch(cfg: dict, name: str, on: bool) -> dict:
    if name not in SWITCHES:
        raise KeyError(name)
    keys, _ = SWITCHES[name]
    node = cfg
    for k in keys[:-1]:
        if not isinstance(node.get(k), dict):
            node[k] = {}
        node = node[k]
    node[keys[-1]] = on
    return cfg


def save(cfg: dict, path: Path = CONFIG) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    mode = path.stat().st_mode & 0o777 if path.exists() else 0o600
    backup = path.with_name(path.name + ".before-mac-app")
    if path.exists() and not backup.exists():
        backup.write_bytes(path.read_bytes())
        os.chmod(backup, mode)
    fd, tmp = tempfile.mkstemp(dir=path.parent, prefix=".config-", suffix=".json")
    try:
        with os.fdopen(fd, "w") as f:
            json.dump(cfg, f, indent=2, ensure_ascii=False)
            f.write("\n")
        os.chmod(tmp, mode)
        os.replace(tmp, path)   # never a half-written config
    except BaseException:
        os.unlink(tmp)
        raise


def main(argv: list[str]) -> int:
    if argv[:1] == ["get"]:
        print(json.dumps(get(load())))
        return 0
    if len(argv) == 3 and argv[0] == "set" and argv[1] in SWITCHES and argv[2] in ("on", "off"):
        cfg = set_switch(load(), argv[1], argv[2] == "on")
        save(cfg)
        print(json.dumps(get(cfg)))
        return 0
    print(__doc__.strip(), file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
