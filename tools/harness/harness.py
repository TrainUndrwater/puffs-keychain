#!/usr/bin/env python3
"""The bug-finding harness: looks for every bug that has bitten us before, and says what it saw. It fixes nothing.

    tools/harness/harness.py look --mac COMMIT     read Puffs' log, run the test files, write the results
    tools/harness/harness.py puffs [--rounds N]    the silent run on Puffs (only docked, unused, outside quiet hours)
    tools/harness/harness.py issues                what is waiting to go to General Firmware
    tools/harness/harness.py sent ID [ID ...] [--waiting] [--note TEXT]   General Firmware has these
    tools/harness/harness.py report --mac COMMIT   put the results together again without running anything

Results: ~/Documents/Puffs/Dev/harness/results.json (what the page shows), issues.json (the issue log) and
history.jsonl (one line a run).
They hold no names, no messages, no camera or drawing descriptions: only the fixed sentences in this folder and counts.
"""
import argparse
import datetime as dt
import json
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(HERE))
import issues  # noqa: E402
import logwatch  # noqa: E402
import puffs_run  # noqa: E402
import tellpuffs  # noqa: E402
import trends  # noqa: E402
import unit_tests  # noqa: E402
import voicenotes  # noqa: E402
import watch  # noqa: E402

OUT = Path("~/Documents/Puffs/Dev/harness").expanduser()
# not in Documents (iCloud moved the copies off the Mac) nor in ~/.cache (the bridge may write there, and test_bridge_sandbox objects)
WORK = ROOT / "build/harness-work"
STATES = ("problem", "quiet", "fine", "untested")   # quiet = went wrong on an earlier build, came up on this one, no trouble


def plural(n, one, many=None):
    return f"{n:,} {one if n == 1 else many or one + 's'}"


LATE_DAYS = 2       # how long after it happened a line can still reach the Mac and count as new


def sighting(bug, h):
    return f"{bug['id']} {h[0]} {issues.kind(h[2])}"


def judge(bug, logs, build, book, puffs, since="", known=None):
    """One bug -> its row. Nothing seen is "untested", never "fine"."""
    hits = sorted(h for c in bug["logs"] for h in logs[c].hits)
    here = [h for h in hits if h[1] == build]
    late = (dt.datetime.strptime(since, "%Y-%m-%d %H:%M") - dt.timedelta(days=LATE_DAYS)).strftime("%Y-%m-%d %H:%M") if since else ""
    fresh = [h for h in hits if since and h[1] != build and         # on a version already replaced, and no run told it before
             (h[0] > since if known is None else h[0] > late and sighting(bug, h) not in known)]
    seen = sum(logs[c].seen.get(build, 0) for c in bug["logs"])
    tests = [book.get(f"{k}/{n}") for k in ("host", "mac") for n in bug.get(k, [])]
    failed = [t for t in tests if t and t["state"] == "failed"]
    passed = sum(1 for t in tests if t and t["state"] == "passed")
    steps = (puffs or {}).get("steps", {})
    state = "problem" if here or failed else "untested" if not seen else "quiet" if hits else "fine"
    recent = []
    for h in reversed(here or hits):                    # the same sentence once, with how often
        row = next((r for r in recent if r["what"] == h[2]), None)
        if row:
            row["times"] += 1
        else:
            recent.append({"at": h[0], "build": h[1], "what": h[2], "times": 1})
    return {"id": bug["id"], "group": bug["group"], "title": bug["title"], "felt": bug["felt"], "dates": bug["dates"], "state": state,
            "hits": len(here), "earlier": len(hits) - len(here), "seen": seen, "recent": recent[:5], "fresh": sorted({h[2] for h in fresh}),
            "marks": sorted({k for c in bug["logs"] for k in logs[c].marks}), "last": hits[-1][0] if hits else "", "numbers": [logs[c].numbers[build] for c in bug["logs"] if build in logs[c].numbers],
            "tests": {"passed": passed, "failed": [t["name"] for t in failed], "total": len(tests)},
            "gap": bug.get("gap", ""), "every": bug.get("every", False), "puffs": [dict(steps[s], id=s) for s in bug.get("puffs", []) if s in steps]}


def report(out, log, mac, book, puffs, now=None, save=True, until=None, mac_side=None, vnotes=None, refused=0):
    now = now or dt.datetime.now()
    data = json.loads((HERE / "bugs.json").read_text())
    logs, info = logwatch.run(log, until=until)
    evs = [e for e in logwatch.parse(log)[0] if not until or e.at <= until]
    kept = trends.merge(trends.load(out), trends.rows(evs))
    about, notes = mac_side or ([], [])
    logs["tell_puffs"] = tellpuffs.check(evs, about, notes, logwatch.Result())
    logs["unheard"] = tellpuffs.any_unheard(evs, logwatch.Result())
    logs["voice_notes"] = voicenotes.check(evs, vnotes, logwatch.Result())
    logs["moments"] = watch.check(evs, logwatch.Result())
    if refused:                                          # a count to look at, not a fault: refusing a real repeat is right
        logs["drawing_twice"].numbers[info["build"]] = f"{plural(refused, 'drawing')} refused as a repeat, in the Mac's log so far"
    logs["trend"] = trends.check(kept, evs, logwatch.Result())
    hist = Path(out) / "history.jsonl"
    since = max((json.loads(ln)["at"] for ln in hist.read_text().splitlines()), default="") if hist.exists() else ""
    told = Path(out) / "sightings.json"                  # what earlier runs saw: the time of the last run can't tell, lines arrive late
    known = json.loads(told.read_text()) if told.exists() else None
    rows = [judge(b, logs, info["build"], book, puffs, since, known) for b in data["bugs"]]
    linked = {f"{k}/{n}" for b in data["bugs"] for k in ("host", "mac") for n in b.get(k, [])}
    files = list(book.values())
    res = {"at": now.strftime("%Y-%m-%d %H:%M"), "build": info["build"], "hours": info["hours"], "mac": mac, "log": {k: info[k] for k in ("lines", "from", "to")},
           "groups": data["groups"], "bugs": rows, "count": {s: sum(r["state"] == s for r in rows) for s in STATES},
           "tests": {"files": len(files), "tests": sum(t["tests"] for t in files), "passed": sum(t["state"] == "passed" for t in files),
                     "failed": [t["name"] for t in files if t["state"] == "failed"],
                     "elsewhere": [t["name"] for t in files if t["state"] == "failed" and f"{t['kind']}/{t['name']}" not in linked],
                     "couldnt": [t["name"] for t in files if t["state"] == "couldn't run"]},
           "puffs": puffs or {"ran": False, "why": "not run yet"}}
    book_of = issues.update(issues.load(out), res)
    for r in rows:
        r.pop("marks")                                   # addresses: for the issue log and the evidence, not for the page
    for r in rows:                                       # a new build is not a cure: open until the issue log closes it
        i = book_of.get(r["id"])
        r["carried"] = bool(i and i["status"] != "closed" and r["state"] != "problem")
        if r["carried"]:
            r["state"] = "problem"
    res["count"] = {s: sum(r["state"] == s for r in rows) for s in STATES}
    res["better"] = [i["id"] for i in book_of.values() if i.get("closed") == res["at"]]
    res["worse"] = [i["id"] for i in book_of.values() if i["status"] == "new"]
    res["issues"] = [{k: v for k, v in i.items() if k != "marks"} for i in book_of.values()]
    res["trends"] = trends.page(kept)
    res["missed"] = missed(hist, now)
    if save:
        issues.save(out, book_of)
        trends.save(out, kept)
        old = (now - dt.timedelta(days=10)).strftime("%Y-%m-%d %H:%M")
        now_known = {sighting(b, h): h[0] for b in data["bugs"] for c in b["logs"] for h in logs[c].hits}
        told.write_text(json.dumps({k: at for k, at in {**(known or {}), **now_known}.items() if at > old}, indent=1))
        evidence(Path(out) / "evidence", evs, logs, data["bugs"], res["worse"], now)
        (Path(out) / "results.json").write_text(json.dumps(res, indent=1))
        with hist.open("a") as f:
            f.write(json.dumps({"at": res["at"], "build": res["build"], "count": res["count"], "states": {r["id"]: r["state"] for r in rows}}) + "\n")
    return res


DAILY_SINCE = dt.date(2026, 12, 26)


def missed(hist, now):
    """The days since the last run before this one with no run at all (it runs every day)."""
    days = [dt.date.fromisoformat(json.loads(ln)["at"][:10]) for ln in hist.read_text().splitlines()] if hist.exists() else []
    days = [d for d in days if d <= now.date()]
    if not days:
        return []
    d, out = max(max(days) + dt.timedelta(days=1), DAILY_SINCE), []
    while d < now.date():
        out.append(d.isoformat())
        d += dt.timedelta(days=1)
    return out


def evidence(folder, evs, logs, bugs, ids, now, around=12):
    """The log lines around each new problem, kept on this Mac: for longer than the log reaches back. Never for the page."""
    for b in bugs:
        hits = [h for c in b["logs"] if c != "trend" for h in logs[c].hits] if b["id"] in ids else []
        if hits:
            at = max(hits)[0]
            i = next((n for n, e in enumerate(evs) if e.at.strftime("%Y-%m-%d %H:%M") == at), 0)
            folder.mkdir(parents=True, exist_ok=True)
            (folder / f"{now:%Y-%m-%d-%H%M}-{b['id']}.txt").write_text(
                "\n".join(f"{e.at} +{e.up}s {e.text}" for e in evs[max(0, i - around):i + 3 * around]) + "\n")


def show(res):
    c = res["count"]
    print(f"{res['at']} on build {res['build']}: {c['problem']} open, {c['quiet']} quiet so far, {c['fine']} fine, {c['untested']} not tested")
    for r in res["bugs"]:
        why = f"last seen {r['last']}, too soon to say on this build" if r["carried"] else f"test failed: {', '.join(r['tests']['failed'])}" if r["tests"]["failed"] else r["recent"][0]["what"] if r["hits"] else \
              f"came up {plural(r['seen'], 'time')}, no trouble" if r["seen"] else r["gap"] or "hasn't come up on this build"
        print(f"  {r['state']:9} {r['title']}: {why}")
    t = res["tests"]
    print(f"tests: {t['tests']} in {t['files']} files, failed: {', '.join(t['failed']) or 'none'}; couldn't run: {', '.join(t['couldnt']) or 'none'}")
    if res["missed"]:
        print(f"no run on: {', '.join(res['missed'])}")
    new = [i["id"] for i in res["issues"] if i["status"] == "new"]
    print("to send to General Firmware: " + (", ".join(new) or "nothing new"))


def main(argv=None):
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("what", choices=["look", "puffs", "report", "issues", "sent"])
    a.add_argument("ids", nargs="*")
    a.add_argument("--waiting", action="store_true", help="known, and its fix waits")
    a.add_argument("--note", default="", help="what General Firmware said, in plain words")
    a.add_argument("--mac", default="", help="the commit the Mac's bridge runs")
    a.add_argument("--repo", default=str(HERE.parents[1]))
    a.add_argument("--log", default="", help="read this one file (default: the daily files of the last 7 days and the current log)")
    a.add_argument("--out", default=str(OUT))
    a.add_argument("--work", default="", help="scratch folder (default: build/harness-work in the project)")
    a.add_argument("--python", default="")
    a.add_argument("--until", default="", help="report as it stood at this time (YYYY-MM-DD HH:MM)")
    a.add_argument("--rounds", type=int, default=2)
    a.add_argument("--budget", type=int, default=0)
    o = a.parse_args(argv)
    out = Path(o.out).expanduser()
    out.mkdir(parents=True, exist_ok=True)
    last = out / "puffs.json"
    if o.what == "puffs":
        r = puffs_run.run(o.rounds)
        last.write_text(json.dumps(r, indent=1))
        print(json.dumps(r, indent=1))
        return 0 if r["ran"] else 2
    if o.what in ("issues", "sent"):
        log = issues.load(out)
        if o.what == "sent":
            unknown = [x for x in o.ids if x not in log]
            if unknown or not o.ids:
                a.error(f"not in the issue log: {', '.join(unknown) or 'name at least one'}")
            issues.save(out, issues.mark_sent(log, o.ids, dt.datetime.now().strftime("%Y-%m-%d %H:%M"), o.note, o.waiting))
        for i in log.values():
            print(f"{i['status']:7} {i['id']}: {i['title']} (since {i['opened']}, last {i['last']} on {i['build']}, {plural(i['times'], 'time')})")
            for w in i["saw"] if i["status"] == "new" else []:
                print(f"          {w}")
        return 0
    if not o.mac:
        a.error("--mac: which commit does the bridge run?")
    log = puffs_run.log_lines(o.log)
    if log is None:
        print("Puffs' log can't be read here")
        return 2
    until = dt.datetime.strptime(o.until, "%Y-%m-%d %H:%M") if o.until else None
    build = logwatch.run(log, until=until)[1]["build"]
    work = Path(o.work) if o.work else WORK
    if o.what == "look":
        venv, own = (Path(o.repo) / f"companion/{v}/bin/python" for v in (".venv-voice", ".venv"))
        code = unit_tests.main(["--repo", o.repo, "--host", build, "--mac", o.mac, "--work", str(work), "--budget", str(o.budget),
                                "--python", o.python or (str(venv) if venv.exists() else sys.executable),
                                "--mac-python", str(own) if own.exists() else ""])
        if code:
            return code
    f = work / f"tests-{build}-{o.mac}.json"
    if not f.exists():
        print(f"no test results for {build} and {o.mac} yet: run look first, or this report says nothing about tests")
    show(report(out, log, o.mac, json.loads(f.read_text()) if f.exists() else {}, json.loads(last.read_text()) if last.exists() else None,
                until, until=until, mac_side=tellpuffs.mac_files(Path(o.log or puffs_run.LOG).parent), vnotes=voicenotes.mac_notes(),
                refused=voicenotes.refused_drawings()))
    return 0


if __name__ == "__main__":
    sys.exit(main())
