#!/usr/bin/env python3
"""Fastmail on Puffs itself, so email and the calendar work in a call while the Mac is off.

  python3 tools/puffs_fastmail.py setup    asks for two new sign-ins made only for Puffs (not shown as you type), checks
                                            them with Fastmail (reads only) and keeps them in the macOS Keychain. Puffs
                                            fetches them at home by itself
  python3 tools/puffs_fastmail.py check    tries the kept ones again; changes nothing
  python3 tools/puffs_fastmail.py forget   takes them out of the Keychain, and Puffs erases its copy next time it's home

Nothing is sent, saved or changed at Fastmail by any of these. No sign-in is printed, logged or written to a file.
"""
import getpass
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "companion"))
import puffs_caldav  # noqa: E402
import puffs_fastmail_kit as fk  # noqa: E402
import puffs_picture  # noqa: E402
import puffs_secrets  # noqa: E402

CONFIG = Path("~/.config/puffs/config.json").expanduser()

FIRST = """This puts two Fastmail sign-ins on Puffs. Make both new, only for Puffs, so you can end them on their own.

What Puffs does with them: reads your mail and calendar when you ask, saves drafts, puts pictures in your own inbox,
and sends pictures to the people on your approved list, ten a day at most. It never deletes anything.

What you should know: those limits are in Puffs' own software. Fastmail has no sign-in that carries them. Someone who
took Puffs and copied the sign-ins out of its memory could read, change and delete all your mail, send email as you to
anyone, and change your calendar. If Puffs is ever lost, remove both at Fastmail (Settings, Privacy & Security): they
stop working and your own password stays the same.
"""
TOKEN_STEPS = """
1 of 2, mail. At Fastmail on the web: Settings, Privacy & Security, Manage API tokens, New API token.
   Name it "Puffs mail". Type: JMAP. Scopes: Email, and Email submission. Nothing else.
"""
PASS_STEPS = """
2 of 2, calendar. The same page: Manage app passwords and access, New app password.
   Name it "Puffs calendar only". Access: calendars alone, not mail. (Not the older "Puffs Calendar" one.)
"""


def settings() -> dict:
    try:
        return json.loads(CONFIG.read_text())
    except (OSError, ValueError):
        raise fk.KitError("Puffs' settings file on this Mac can't be read") from None


def look(cfg: dict, user: str, password: str, token: str) -> dict:
    me = puffs_picture.owner(cfg)
    if not me:
        raise fk.KitError("your own address isn't in the settings yet (mail_me)")
    d = {"user": user, "pass": password, "token": token, **fk.look_mail(token, me)}
    if fk.opens_mail(user, password):
        raise fk.KitError("that app password opens mail too. Make one for calendars alone")
    d["cals"], there, events, unwritten, zoned = fk.look_calendars(puffs_caldav.Fastmail(user, password))
    k = fk.whole(cfg, d)
    print(f"Mail: reads, saves drafts and sends from your own address. {len(k['people'])} people on your approved list.")
    print(f"Calendar: {len(d['cals'])} calendars, {events} events in the next month. The password can't open mail.")
    if there > len(d["cals"]):
        print(f"  Puffs has room for {fk.CALS} calendars: {there - len(d['cals'])} are left out.")
    if unwritten:
        print(f"  {unwritten} repeating events didn't come written out: Puffs will say it couldn't place them. Tell Claude.")
    if zoned:
        print(f"  {zoned} events name their own time zone: Puffs may show those at the wrong hour. Tell Claude.")
    return d


def main() -> int:
    what = sys.argv[1] if len(sys.argv) > 1 else ""
    if what not in ("setup", "check", "forget"):
        print(__doc__)
        return 1
    if not puffs_secrets.available():
        print("needs the macOS Keychain")
        return 1
    try:
        if what == "forget":
            print("Forgotten here. Puffs erases its copy within the hour once it's home with the Mac on. "
                  "To end the sign-ins for good, remove both at Fastmail." if fk.forget() else "There was nothing kept.")
            return 0
        cfg = settings()
        if what == "check":
            d = fk.kept()
            if d is None:
                print("nothing kept yet: python3 tools/puffs_fastmail.py setup")
                return 1
            look(cfg, d["user"], d["pass"], d["token"])
            return 0
        print(FIRST)
        if input("Go on? (y/n) ").strip().lower() not in ("y", "yes"):
            print("Nothing kept.")
            return 1
        print(TOKEN_STEPS)
        token = getpass.getpass("Paste the API token (not shown): ").strip()
        print(PASS_STEPS)
        user = input("Your Fastmail login (the address you sign in with): ").strip()
        password = getpass.getpass("Paste the app password (not shown): ").strip()
        if not (token and user and password):
            print("Nothing kept.")
            return 1
        print("\nChecking with Fastmail...")
        d = look(cfg, user, password, token)
        puffs_secrets.put(fk.ITEM, json.dumps(d))
        print("Kept in the Keychain. Puffs fetches it at home within a few minutes, once it has the version that uses it.")
        return 0
    except (fk.KitError, puffs_secrets.SecretError) as e:
        print(f"Stopped, nothing was changed: {e}.")
        return 1


if __name__ == "__main__":
    sys.exit(main())
