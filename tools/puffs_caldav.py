#!/usr/bin/env python3
"""Fastmail sign-in for Accept / Decline on Puffs (companion/puffs_caldav.py) and for sending pictures to the
people on your list (companion/puffs_mail.py).

  python3 tools/puffs_caldav.py setup    asks for your Fastmail login and an app password with mail and calendars (no echo),
                                          checks them with Fastmail (reads only), keeps them in the macOS Keychain
  python3 tools/puffs_caldav.py check    signs in and counts your calendars; changes nothing
  python3 tools/puffs_caldav.py forget   takes the sign-in out of the Keychain

The password is never printed, logged or written to a file.
"""
import getpass
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "companion"))
import puffs_caldav  # noqa: E402
import puffs_secrets  # noqa: E402


def check(server) -> int:
    try:
        home, mine = server.me()
        n = len(server.calendars(home))
    except Exception as e:
        print(f"Fastmail didn't take it: {e}")
        return 1
    print(f"Signed in: {n} calendar(s), {len(mine)} address(es) of yours. Restart the bridge from the Puffs menu to use it.")
    return 0


def main() -> int:
    what = sys.argv[1] if len(sys.argv) > 1 else ""
    if not puffs_secrets.available():
        print("needs the macOS Keychain")
        return 1
    if what == "setup":
        user = input("Fastmail login (your address): ").strip()
        pw = getpass.getpass("App password (mail and calendars; not shown as you type): ").strip()
        if not user or not pw:
            print("nothing kept")
            return 1
        if check(puffs_caldav.Fastmail(user, pw)):
            return 1
        puffs_secrets.put(puffs_caldav.KEYCHAIN_ITEM, json.dumps({"user": user, "password": pw}))
        print("Kept in the Keychain.")
        return 0
    if what == "check":
        s = puffs_caldav.from_keychain(puffs_secrets)
        if not s:
            print("no Fastmail calendar sign-in kept yet: python3 tools/puffs_caldav.py setup")
            return 1
        return check(s)
    if what == "forget":
        r = puffs_secrets._run(["delete-generic-password", "-s", puffs_secrets.SERVICE, "-a", puffs_caldav.KEYCHAIN_ITEM])
        print("forgotten" if r.returncode == 0 else "there wasn't one")
        return 0
    print(__doc__)
    return 1


if __name__ == "__main__":
    sys.exit(main())
