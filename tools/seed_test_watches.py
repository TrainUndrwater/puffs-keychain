#!/usr/bin/env python3
"""[TEST] watches and alerts for trying Watching on the keychain (owner, 11 Dec 7:46).

    tools/seed_test_watches.py --seed    add them (replaces any earlier [TEST] ones)
    tools/seed_test_watches.py --clear   take them all out again

The bridge keeps Watching's state in memory, so run this with the bridge
stopped and start it again afterwards. Everything here is made up: replies go
to example.com, which can never be a real address, so a Yes only writes a
vault note (never a mailbox draft), and [TEST] watches never run a check.
Ids start with "test", which is how --clear finds them."""
import argparse
import json
import sys
import time
from pathlib import Path

STATE = Path("~/.config/puffs/watch.json").expanduser()

LONG = ("Sam says the spring meetup moved from the library to the community hall on Oak Street because "
        "the library is closed for repairs that week. The time stays 6:30, parking is behind the hall, and "
        "they need a head count by Thursday so they can order enough chairs. Want me to draft a reply?")


def items(now: float) -> list[dict]:
    def mail(n, title, question, name, addr, subject, text):
        return {"id": f"test-a{n}", "key": f"test:a{n}", "source": "Mail", "title": f"[TEST] {title}",
                "question": question, "to_name": name, "to_addr": addr, "subject": f"Re: [TEST] {subject}",
                "context": json.dumps({"from_name": name, "subject": f"[TEST] {subject}", "text": text}),
                "account": "", "ts": now - n * 600}
    return [
        mail(1, "Meetup venue changed", LONG, "Sam Rivera", "sam@example.com", "Spring meetup venue",
             "The meetup moved to the community hall on Oak Street. Same time. Head count by Thursday?"),
        mail(2, "Dinner Friday at 7", "Alex invited you to dinner Friday at 7. Should I accept on your behalf?",
             "Alex Kim", "alex@example.com", "Dinner Friday?", "Want to come to dinner Friday at 7? Reply by Wednesday."),
        {"id": "test-a3", "key": "test:a3", "source": "To-do", "title": "[TEST] Buy light bulbs",
         "question": "Light bulbs are still on your to-do list. Want me to remind you tonight?",
         "to_name": "", "to_addr": "", "subject": "", "context": json.dumps({"text": "Buy light bulbs"}),
         "account": "", "ts": now - 1800},
        mail(4, "Invoice 1042 question", "Jordan asked whether invoice 1042 was paid. Want me to draft a reply?",
             "Jordan Lee", "billing@example.com", "Invoice 1042", "Hi, was invoice 1042 paid? Thanks, Jordan"),
        {"id": "test-a5", "key": "test:a5", "source": "Mail", "title": "[TEST] Package shipped",
         "question": "Your test package shipped. It should arrive Monday.", "watch": "test-w1",
         "to_name": "", "to_addr": "", "subject": "", "context": json.dumps({"text": "Shipped, arriving Monday"}),
         "account": "", "ts": now - 120},
        {"id": "test-a6", "key": "test:a6", "source": "Mail", "title": "[TEST] Subscription renews",
         "question": "Your test subscription renews tomorrow for $9. Should I put a reminder on your list?",
         "to_name": "", "to_addr": "", "subject": "", "context": json.dumps({"text": "Renews tomorrow, $9"}),
         "account": "", "ts": now - 300},
    ]


def watches(now: float) -> list[dict]:
    def w(n, title, source, what, latest, status="active"):
        return {"id": f"test-w{n}", "title": f"[TEST] {title}", "source": source, "what": what,
                "every": "15min", "until": "", "once": True, "status": status, "created": now - n * 3600,
                "last_run": now, "latest": latest, "reported": [], "plan": ""}
    return [
        w(1, "Package shipping", "mail", "a shipping notice for the test package", "Label created"),
        w(2, "Reply from Sam", "mail", "a reply from sam@example.com", "", "paused"),
        w(3, "Light bulbs done", "todo", "Buy light bulbs ticked off", "Still on the list"),
    ]


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    g = ap.add_mutually_exclusive_group(required=True)
    g.add_argument("--seed", action="store_true")
    g.add_argument("--clear", action="store_true")
    ap.add_argument("--state", type=Path, default=STATE, help=argparse.SUPPRESS)
    a = ap.parse_args()
    try:
        st = json.loads(a.state.read_text())
    except (OSError, ValueError):
        st = {}
    st.setdefault("items", [])
    st.setdefault("watches", [])
    st["items"] = [i for i in st["items"] if not str(i.get("id", "")).startswith("test")]
    st["watches"] = [w for w in st["watches"] if not str(w.get("id", "")).startswith("test")]
    if (st.get("chat_shown") or {}).get("id", "").startswith("test"):
        st.pop("chat_shown")
    if a.seed:
        now = time.time()
        st["items"] = items(now) + st["items"]
        st["watches"] += watches(now)
    a.state.parent.mkdir(parents=True, exist_ok=True)
    tmp = a.state.with_suffix(".tmp")
    tmp.write_text(json.dumps(st, indent=1))
    tmp.chmod(0o600)
    tmp.replace(a.state)
    n_i = sum(1 for i in st["items"] if i["id"].startswith("test"))
    n_w = sum(1 for w in st["watches"] if w["id"].startswith("test"))
    print(f"{'seeded' if a.seed else 'cleared'}: {n_i} [TEST] alerts, {n_w} [TEST] watches. Restart the bridge to show it.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
