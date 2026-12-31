#!/usr/bin/env python3
"""Maps and drive times on Puffs itself, from Mapbox, so the calendar card has them while the Mac is off.

  python3 tools/puffs_mapbox.py setup    asks for your Mapbox public token (not shown as you paste), tries it once with a small
                                          map of a public place and keeps it in the macOS Keychain. Puffs fetches it at home
  python3 tools/puffs_mapbox.py check    tries the kept one again; changes nothing
  python3 tools/puffs_mapbox.py forget   takes it out of the Keychain, and Puffs erases its copy next time it's home

The token is never printed, logged or written to a file.
"""
import getpass
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "companion"))
import puffs_mapbox_kit as mk  # noqa: E402
import puffs_secrets  # noqa: E402

FIRST = """This lets Puffs get the map and the drive time for an event by itself.

What goes to Mapbox: the event's address and your home address, nothing else. Never a title, a name or an email.
Puffs asks at most 60 times a day.

1. Make a free account at mapbox.com. Skip the card if it asks for one.
2. On the account page (console.mapbox.com), Tokens: copy the "Default public token". It starts with pk.
"""


def main(argv: list) -> int:
    what = argv[0] if len(argv) == 1 else ""
    if what not in ("setup", "check", "forget"):
        print(__doc__)
        return 1
    if not puffs_secrets.available():
        print("needs the macOS Keychain")
        return 1
    try:
        if what == "forget":
            print("Forgotten here. Puffs erases its copy within the hour once it's home with the Mac on." if mk.forget() else "There was nothing kept.")
            return 0
        if what == "check":
            token = mk.kept()
            if token is None:
                print("nothing kept yet: python3 tools/puffs_mapbox.py setup")
                return 1
            mk.check(token)
            print("Mapbox answers. The token works.")
            return 0
        print(FIRST)
        token = getpass.getpass("Paste the public token (not shown): ").strip()
        if not token:
            print("Nothing kept.")
            return 1
        mk.check(token)
        puffs_secrets.put(mk.ITEM, token)
        print("It works, and it's kept in the Keychain. Puffs fetches it at home once it has the version that uses it.")
        return 0
    except (mk.KitError, puffs_secrets.SecretError) as e:
        print(f"Stopped, nothing was changed: {e}.")
        return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
