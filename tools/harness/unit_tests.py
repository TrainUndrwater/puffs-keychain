"""Runs Puffs' own test files against an exact commit, one file at a time, and writes down what each did.

The commit is copied out with `git archive`, so nobody's working tree is read or touched. It can be stopped and
started again: files already done for that commit are skipped, unless --again names them.
A test that can't run on this computer (a missing tool or package) is "couldn't run", never "passed".
"""
import argparse
import concurrent.futures as cf
import json
import os
import re
import subprocess
import sys
import tarfile
import time
from pathlib import Path

CANT = re.compile(r"ModuleNotFoundError: No module named '(?!tests|companion)[^']+'|No such file or directory: '(?:cc|clang|gcc|ffmpeg|node|swiftc?)'"
                  r"|command not found|Library not loaded")


LIMITS = {"test_silent": 400}        # seconds, for the files that need more than --limit: this one plays out whole days of made-up starts


def history(repo, d):
    """Lets the copy look up the project's older commits, read only (28 Dec: test_ota_tool_safe asks which came first)."""
    p = subprocess.run(["git", "-C", str(repo), "rev-parse", "--path-format=absolute", "--git-common-dir"], capture_output=True, text=True)
    if p.returncode == 0 and (d / ".git/objects/info").is_dir():
        (d / ".git/objects/info/alternates").write_text(p.stdout.strip() + "/objects\n")


def export(repo, commit, into):
    """-> the folder holding exactly that commit."""
    d = Path(into) / commit
    if (d / ".done").exists():
        history(repo, d)
        return d
    d.mkdir(parents=True, exist_ok=True)
    p = subprocess.Popen(["git", "-C", str(repo), "archive", commit], stdout=subprocess.PIPE)
    with tarfile.open(fileobj=p.stdout, mode="r|") as t:
        t.extractall(d)
    if p.wait():
        raise SystemExit(f"git archive {commit} failed")
    # some tests ask git which files are in the project, so the copy is a small git folder of its own
    for c in (["init", "-q"], ["add", "-A", "-f"], ["-c", "user.name=harness", "-c", "user.email=noreply@localhost", "commit", "-qm", commit]):
        subprocess.run(["git", "-c", "core.hooksPath=/dev/null", *c], cwd=d, check=True, stdout=subprocess.DEVNULL)
    history(repo, d)
    parts = Path(repo) / "firmware/managed_components"     # downloaded parts aren't in git; the drawing tests need them
    if parts.is_dir() and not (d / "firmware/managed_components").exists():
        (d / "firmware/managed_components").symlink_to(parts)
    (d / ".done").write_text(commit)
    return d


def outcome(code, out):
    """-> (state, tests run, a short reason). The count comes from the runner's own last lines."""
    m = re.findall(r"^Ran (\d+) tests? in ", out, re.M)
    n = int(m[-1]) if m else 0
    if code == 0 and n:
        s = re.search(r"skipped=(\d+)", out.splitlines()[-1] if out.splitlines() else "")
        if s and int(s[1]) >= n:
            return "couldn't run", n, "every test in it was skipped"
        return "passed", n, ""
    if code == 0:
        return "couldn't run", 0, "the file ran no tests"
    if CANT.search(out):
        return "couldn't run", n, CANT.search(out)[0][:120]
    why = re.findall(r"^(?:FAIL|ERROR): (\S+)", out, re.M)
    return "failed", n, ", ".join(why[:4]) or "stopped with an error"


def run_one(kind, tree, name, py, limit):
    # -I keeps the caller's own Python settings and folders out, as the check before every install does
    cmd = [py, "-I", "-m", "unittest", "discover", "-s", "tests/host", "-p", name + ".py"] if kind == "host" else \
          [py, "-m", "unittest", "tests." + name]
    env = {k: os.environ[k] for k in ("PATH", "HOME", "TMPDIR", "LANG") if k in os.environ}
    env["PYTHONDONTWRITEBYTECODE"] = "1"
    limit = max(limit, LIMITS.get(name, 0))
    t = time.time()
    try:
        p = subprocess.run(cmd, cwd=tree if kind == "host" else tree / "companion", env=env, text=True, errors="replace",
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=limit)
        state, n, why = outcome(p.returncode, p.stdout.rstrip())
        text = p.stdout[-6000:]
    except subprocess.TimeoutExpired:
        state, n, why, text = "failed", 0, f"still running after {limit} s", ""
    return {"kind": kind, "name": name, "state": state, "tests": n, "why": why, "secs": round(time.time() - t, 1)}, text


def main(argv=None):
    a = argparse.ArgumentParser()
    a.add_argument("--repo", required=True)
    a.add_argument("--host", required=True, help="the commit on Puffs")
    a.add_argument("--mac", required=True, help="the commit the Mac's bridge runs")
    a.add_argument("--work", required=True, help="scratch folder for the copies and the notes")
    a.add_argument("--python", default=sys.executable)
    a.add_argument("--mac-python", default="", help="the bridge's own Python (its tests need its packages)")
    a.add_argument("--limit", type=int, default=150, help="seconds for one file (LIMITS names those that get more)")
    a.add_argument("--budget", type=int, default=0, help="stop starting new files after this many seconds")
    a.add_argument("--jobs", type=int, default=4)
    a.add_argument("--again", nargs="*", default=[])
    o = a.parse_args(argv)
    t0, work = time.time(), Path(o.work)
    trees = {"host": export(o.repo, o.host, work), "mac": export(o.repo, o.mac, work)}
    book = work / f"tests-{o.host}-{o.mac}.json"
    done = json.loads(book.read_text()) if book.exists() else {}
    todo = [("host", p.stem) for p in sorted((trees["host"] / "tests/host").glob("test_*.py"))] + \
           [("mac", p.stem) for p in sorted((trees["mac"] / "companion/tests").glob("test_*.py"))]
    left = [k for k in todo if "/".join(k) not in done or k[1] in o.again]
    logs = work / "test-output"
    logs.mkdir(exist_ok=True)

    def job(k):
        if o.budget and time.time() - t0 > o.budget:
            return None
        first = o.mac_python or o.python if k[0] == "mac" else o.python
        got = run_one(k[0], trees[k[0]], k[1], first, o.limit)
        if got[0]["state"] == "couldn't run" and first != o.python:   # one bridge test needs the voice helper's packages
            got = run_one(k[0], trees[k[0]], k[1], o.python, o.limit)
        return got
    with cf.ThreadPoolExecutor(o.jobs) as ex:
        for got in ex.map(job, left):
            if got:
                r, text = got
                done[f"{r['kind']}/{r['name']}"] = r
                if r["state"] != "passed":
                    (logs / f"{r['kind']}-{r['name']}.txt").write_text(text)
                book.write_text(json.dumps(done, indent=1))
    count = {}
    for r in done.values():
        count[r["state"]] = count.get(r["state"], 0) + 1
    print(json.dumps({"files": len(todo), "done": len(done), **count, "tests": sum(r["tests"] for r in done.values()), "book": str(book)}))
    for r in done.values():
        if r["state"] != "passed":
            print(r["state"], r["kind"], r["name"], r["why"])
    return 0 if len(done) == len(todo) else 3      # 3 = more to do, run it again


if __name__ == "__main__":
    sys.exit(main())
