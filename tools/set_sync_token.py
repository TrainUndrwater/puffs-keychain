#!/usr/bin/env python3
"""
Make a random sync token and put it in both places that need it:

  firmware/config/secrets.cfg      the CONFIG_PUFFS_SYNC_TOKEN line only
  ~/.config/puffs/config.json      the Mac companion's "token" (created from
                                   companion/config.example.json if missing)

Nothing is printed except what changed. Run it from anywhere:

    python3 tools/set_sync_token.py

Then rebuild and flash the firmware so the keychain knows the new token.
"""
import json
import os
import re
import secrets
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SECRETS = ROOT / "firmware" / "config" / "secrets.cfg"
EXAMPLE_CFG = ROOT / "companion" / "config.example.json"
MAC_CFG = Path.home() / ".config" / "puffs" / "config.json"


def main() -> None:
    if not SECRETS.exists():
        raise SystemExit(f"{SECRETS} is missing: copy secrets.cfg.example to secrets.cfg and fill in Wi-Fi first")
    token = secrets.token_urlsafe(24)

    text = SECRETS.read_text()
    new, n = re.subn(r"^CONFIG_PUFFS_SYNC_TOKEN=.*$", f'CONFIG_PUFFS_SYNC_TOKEN="{token}"', text, count=1, flags=re.M)
    if n == 0:
        new = text.rstrip("\n") + f'\nCONFIG_PUFFS_SYNC_TOKEN="{token}"\n'
    SECRETS.write_text(new)
    os.chmod(SECRETS, 0o600)   # only you can read it

    cfg = json.loads(MAC_CFG.read_text()) if MAC_CFG.exists() else json.loads(EXAMPLE_CFG.read_text())
    if not MAC_CFG.exists():
        cfg["delete_after_sync"] = False   # keep notes on the card until the first syncs look right
    cfg["token"] = token
    MAC_CFG.parent.mkdir(parents=True, exist_ok=True)
    MAC_CFG.write_text(json.dumps(cfg, indent=2) + "\n")
    os.chmod(MAC_CFG, 0o600)

    for d in (Path(cfg.get("vault", "~/Documents/Puffs")).expanduser(),
              Path(cfg.get("audio_dir", "~/Puffs/audio")).expanduser()):
        d.mkdir(parents=True, exist_ok=True)

    print(f"New sync token written to {SECRETS.relative_to(ROOT)} and {MAC_CFG}")
    print("Now rebuild and flash the firmware so the keychain uses it.")


if __name__ == "__main__":
    main()
