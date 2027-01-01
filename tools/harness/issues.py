"""The issue log: one entry per bug that is going wrong, from the run that found it until it stays away.

new        found, not sent to General Firmware yet
sent       General Firmware has it and is looking
waiting    known, and its fix waits (the note says for what)
closed     it came up again on a newer build, on for 6 hours or more, in two runs, and gave no trouble

A bug that comes back after that opens again as "new", with how many times it has come back. A bug that got worse
(a kind of trouble not seen before) is also "new" again, so it gets sent again. "Not tested" never closes anything.
So is a crash at a place in the program not told before, even when it reads the same.
A bug marked "every" in bugs.json (Tell Puffs) is sent again each time it happens.
"""
import json
from pathlib import Path

ELSEWHERE = "It stopped at a place in the program not seen before (the evidence has where)"
CLEAN_RUNS = 2
CLEAN_HOURS = 6     # hours a build must have been on before a quiet run counts: five minutes prove nothing (25 Dec)


def kind(what):
    """The sentence without its numbers, so "for 30 min" and "for 74 min" are the same trouble."""
    return "".join(c for c in what if not c.isdigit())


def load(out):
    f = Path(out) / "issues.json"
    return json.loads(f.read_text()) if f.exists() else {}


def save(out, log):
    (Path(out) / "issues.json").write_text(json.dumps(log, indent=1))


def update(log, res):
    """The log after one run's results."""
    for b in res["bugs"]:
        i, marks = log.get(b["id"]), set(b.get("marks", []))
        other = marks - set(i["marks"]) if i and "marks" in i else set()      # no marks kept yet: what the log holds now was told before
        if b["state"] == "problem" or b.get("fresh") or other:
            saw = [r["what"] for r in b["recent"]] if b["hits"] else []
            saw += [w for w in b.get("fresh", []) if w not in saw]      # on a version already replaced: not hidden by the one on Puffs now
            saw += [f"Test fails: {t}" for t in b["tests"]["failed"]]
            kinds = sorted({kind(w) for w in saw})
            saw += [ELSEWHERE] if other else []
            if not i or i["status"] == "closed":
                i = log[b["id"]] = {"id": b["id"], "title": b["title"], "opened": res["at"], "came_back": i["came_back"] + 1 if i else 0,
                                    "status": "new", "sent": "", "kinds": []}
            elif other or set(kinds) - set(i["kinds"]) or (b.get("every") and saw and b["last"] > i["last"]):
                i["status"] = "new"
            i.update(last=b["last"] if b["hits"] or b.get("fresh") else res["at"], build=res["build"], times=b["hits"], saw=saw,
                     kinds=sorted(set(i["kinds"]) | set(kinds)), clean=0)
        elif i and i["status"] != "closed" and b["state"] in ("quiet", "fine") and res["build"] != i["build"] and res["hours"] >= CLEAN_HOURS:
            i["clean"] += 1
            if i["clean"] >= CLEAN_RUNS:
                i.update(status="closed", closed=res["at"])
        if marks and b["id"] in log:
            log[b["id"]]["marks"] = sorted(marks | set(log[b["id"]].get("marks", [])))
    return log


def mark_sent(log, ids, at, note="", waiting=False):
    for x in ids:
        log[x].update(status="waiting" if waiting else "sent", sent=log[x]["sent"] or at)
        if note:
            log[x]["note"] = note
    return log
