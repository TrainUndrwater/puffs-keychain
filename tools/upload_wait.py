"""Waiting while the owner uses Puffs (tools/puffs_upload_pals.py)."""
import os
import time
import urllib.error

# 27 Dec 9:15: an upload froze the home face for a minute while the owner used Puffs. Puffs now answers 409 "in use:
# touched N s ago" within 3 min of a touch (and stops a file mid-way when one comes, closing the connection). Then
# this waits, asking every 30 s for up to 60 min with one line said, and sends that file again; the files already
# sent in this run stay in <pal>.new on the card and aren't sent again.
WAIT_EVERY_S = int(os.environ.get("PUFFS_UPLOAD_WAIT_S", "30"))   # (tests: shorter)
WAIT_MOST_S = 60 * 60


class StillInUse(Exception):
    pass


def send(do, what, sleep=time.sleep, say=print):
    """do(): one try. A 409 "in use" or a dropped/absent answer waits and tries again; anything else is raised."""
    waited, said = 0, False
    while True:
        try:
            r = do()
            if said:
                say(f"  {what}: going on after {waited // 60} min {waited % 60} s")
            return r
        except urllib.error.HTTPError as e:   # (an OSError too: first)
            body = e.body = e.read().decode(errors="replace")[:60]   # (kept: a read body can't be read again)
            if e.code != 409 or not body.startswith("in use"):
                raise
            why = body
        except (OSError, TimeoutError) as e:   # the connection closed mid-file (a touch), or no answer
            why = f"no answer ({type(e).__name__})"
        if waited >= WAIT_MOST_S:
            raise StillInUse(f"{what}: Puffs still in use after {WAIT_MOST_S // 60} min ({why})")
        if not said:
            say(f"  {what}: Puffs is in use ({why}); waiting, asking every {WAIT_EVERY_S} s for up to {WAIT_MOST_S // 60} min")
            said = True
        sleep(WAIT_EVERY_S)
        waited += WAIT_EVERY_S
