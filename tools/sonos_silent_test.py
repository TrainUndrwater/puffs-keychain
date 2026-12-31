#!/usr/bin/env python3
"""Ask Puffs for one silent test of a music request (firmware/main/sonos_test.c).

It mutes the rooms, asks for music as a request after a talk does, proves that it plays, stops it and puts everything back. Without
--go it only shows what it would send, and asks nobody anything. The rooms are named here, never kept in the repository:

  tools/sonos_silent_test.py --rooms loft --names "Room A" --query "..."                     # shows it
  tools/sonos_silent_test.py --rooms ... --names "Room A|Room B" --first "Room B" --query "..." --go
  tools/sonos_silent_test.py --results                                                          # how the runs went, and the skips

It ends 0 when music played and all is back, 1 when it didn't, 3 when the run was skipped, 2 when nothing could be sent."""
import argparse
import collections
import json
import sys
import time
import urllib.error
import urllib.request
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import puffs_host  # noqa: E402
import puffs_sign  # noqa: E402  (signed requests: the token itself is never sent)

CONFIG = Path.home() / ".config/puffs"
RESULTS = CONFIG / "sonos-test.jsonl"
RECORD = CONFIG / "sonos-test.txt"
WAIT_S = 15 * 60
KEYS = ("id", "rooms", "names", "first", "said", "query", "lead", "head", "late", "probe", "only")


def message(a, now=None) -> str:
    d = {"id": time.strftime("%m%d-%H%M%S", time.localtime(now)), "rooms": a.rooms, "names": a.names, "first": a.first, "said": a.said or f"play {a.query} in {a.rooms}",
         "query": a.query, "lead": a.lead, "head": a.head, "late": int(a.late), "probe": int(a.probe), "only": 1 if a.only else None}
    for k, v in d.items():
        if v is not None and ("\n" in str(v) or "\r" in str(v)):
            raise ValueError(f"{k}: one line only")
    return "".join(f"{k}={d[k]}\n" for k in KEYS if d[k] not in (None, ""))


def results(path: Path) -> list[dict]:
    out = []
    try:
        for line in path.read_text().splitlines():
            try:
                out.append(json.loads(line))
            except ValueError:
                pass
    except OSError:
        pass
    return out


def arrived(tid: str) -> bool:
    """Has Puffs told this Mac about that run: its record, or its end?"""
    try:
        if RECORD.read_text().split("\n", 1)[0].split(" ")[2] == tid:
            return True
    except (OSError, IndexError):
        pass
    return any(r.get("id") == tid for r in results(RESULTS))


def skipped(r: dict) -> bool:
    return bool(r.get("skipped")) or str(r.get("how", "")).startswith("not run: ")


def summary(rs: list[dict]) -> str:
    runs = [r for r in rs if not skipped(r)]
    good = [r for r in runs if r.get("ok")]
    why = collections.Counter(r["how"] for r in rs if not r.get("ok"))
    lines = [f"{len(runs)} runs, {len(good)} played; {len(rs) - len(runs)} skipped"]
    lines += [f"  {n} x {w}" for w, n in why.most_common()]
    loose = [r["id"] for r in runs if r.get("complete") is False or r.get("restored", {}).get("rooms_left") or r.get("restored", {}).get("groups_and_queues") is False]
    if loose:
        lines.append("  not all put back: " + ", ".join(loose))
    return "\n".join(lines)


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--rooms", help="where, as it is said to Puffs")
    ap.add_argument("--names", help="exactly these rooms may be used, as Sonos names them: A|B|C. Another one, and nothing is ordered")
    ap.add_argument("--first", help="of these, the ones Puffs asks about first: A|B. The mute check never joins them")
    ap.add_argument("--query", help="the music, as it is searched for: the same each time")
    ap.add_argument("--said", help="the whole sentence (default: made from the two)")
    ap.add_argument("--lead", help="this room leads (default: Puffs picks, as always)")
    ap.add_argument("--head", type=int, help="ms that the other rooms get before the search (default: as always)")
    ap.add_argument("--late", action="store_true", help="the other rooms join after the order")
    ap.add_argument("--probe", action="store_true", help="first find out if joining lifts a mute, with two other rooms and nothing loaded")
    ap.add_argument("--only", action="store_true", help="others may listen elsewhere: only these rooms have to be quiet, and none of them may be grouped with another one")
    ap.add_argument("--go", action="store_true", help="really send it")
    ap.add_argument("--host", help="default: puffs.local, or where the bridge last saw it")
    ap.add_argument("--results", action="store_true", help="only show how the runs went")
    a = ap.parse_args(argv)
    if a.results:
        print(summary(results(RESULTS)))
        return 0
    if not (a.rooms and a.names and a.query):
        ap.error("--rooms, --names and --query are needed")
    text = message(a)
    if not a.go:
        print(text + "\nNothing was sent (--go sends it).")
        return 0
    token = json.loads((CONFIG / "config.json").read_text())["token"]
    base = f"http://{a.host}" if a.host else puffs_host.keychain_base()
    try:
        with urllib.request.urlopen(puffs_sign.request(base + "/api/musictest", token, text.encode(), "POST"), timeout=25) as r:   # (puffs.local alone may take 5 s)
            said = json.loads(r.read())
    except (OSError, ValueError) as e:                 # no answer isn't "it didn't arrive": never sent again, only looked for
        print(f"No answer from Puffs ({e.__class__.__name__}). Looking for the run on this Mac, nothing is sent again.")
        tid = text.split("\n", 1)[0][3:]
        for _ in range(60):
            if arrived(tid):
                said = {"ok": True}
                break
            time.sleep(3)
        else:
            print("Not seen in 3 minutes. Not known whether it began: look at Puffs' log before another one.")
            return 2
    if not said.get("ok"):
        print(f"Not run: {said.get('why')}")
        with RESULTS.open("a") as f:                   # counted with the others
            f.write(json.dumps({"id": text.split("\n", 1)[0][3:], "ok": False, "skipped": True, "how": f"not run: {said.get('why')}"}) + "\n")
        return 3
    tid = text.split("\n", 1)[0][3:]
    print(f"{tid} began.")
    by = time.time() + WAIT_S
    while time.time() < by:
        r = next((r for r in results(RESULTS) if r.get("id") == tid), None)
        if r:
            print(json.dumps(r, indent=2))
            return 0 if r.get("ok") else 3 if skipped(r) else 1
        time.sleep(3)
    print("No result after 15 minutes: look at the Mac's log for \"sonos test\", and at the speakers.")
    return 1


if __name__ == "__main__":
    sys.exit(main())
