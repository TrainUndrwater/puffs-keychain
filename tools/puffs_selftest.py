#!/usr/bin/env python3
"""Silent checks of what a spoken request does. Nothing is drawn, saved, sent or played.

    tools/puffs_selftest.py --stub                  free: the real lookup code with a scripted model (preflash runs it)
    tools/puffs_selftest.py [--cases a,b] [--times N]
                                                    paid: the bridge runs the real model on fixed cases (signed, this Mac
                                                    only; at most $0.50 a run and a day, in the live voice meter;
                                                    refused while a call is on)
Cases: companion/puffs_selftest.py CASES."""
import argparse
import json
import os
import sys
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
sys.path.insert(0, str(ROOT / "companion"))


def stub() -> int:
    """Each case through puffs_selftest.run with the real lookup code and a model that answers as scripted:
    the drawing cases with NOTHING, so only the rule can draw them."""
    import tempfile
    import puffs_live
    import puffs_selftest as st

    def scripted(case):
        if case == "draw_again":                       # "draw it again": the model's to work out, never the rule's
            return [{"type": "function_call", "name": "draw", "arguments": json.dumps({"subject": "a heron, flying"}),
                     "call_id": "c"}]
        name = st.CASES[case][1][0]
        if name in ("draw", "none"):
            return []                                  # completed, no tool, no words
        return [{"type": "function_call", "name": name, "arguments": "{}", "call_id": "c"}]

    class Tools:
        def definitions(self):
            return [{"name": n, "description": "", "input_schema": {}} for n in ("draw", "remember", "list_add", "music")]

    class Ledger:
        monthly_usd = 0

        def spend(self, usd):
            pass

    order = []

    def lookup_for(cfg, key, facts, tools):
        case = order.pop(0)
        replies = [scripted(case), [{"type": "message", "content": [{"type": "output_text", "text": "Done."}]}], []]
        return puffs_live.gpt_lookup(cfg, key, facts, tools,
                                     post=lambda k, b: {"status": "completed", "output": replies.pop(0), "usage": {}})
    cases = list(st.CASES)
    order.extend(cases)
    with tempfile.TemporaryDirectory() as d:
        res = st.run({"voice_personal": True}, Tools(), Ledger(), cases, 1, key="stub", day_file=Path(d) / "day.json",
                     lookup_for=lookup_for)
    bad = [r for r in res["results"] if not r["ok"]]
    for r in res["results"]:
        print(f"{'ok  ' if r['ok'] else 'FAIL'} {r['case']}: {r['got']}{' (by rule)' if r['by_rule'] else ''}")
    print(f"selftest --stub: {len(res['results']) - len(bad)} of {len(res['results'])} passed")
    return 1 if bad or res["stopped"] else 0


def dictation(cases: str, eagerness: str) -> int:
    """Silent dictation timings (companion/puffs_selftest_dictation.py): times and counts only, never words."""
    import puffs_sign
    cfg = json.loads(Path("~/.config/puffs/config.json").expanduser().read_text())
    token = os.environ.get("PUFFS_TOKEN") or cfg.get("token", "")
    url = f"http://127.0.0.1:{cfg.get('bridge_port', 8765)}/api/selftest?cases={cases}&dictation={eagerness}"
    with urllib.request.urlopen(puffs_sign.request(url, token, b"", "POST"), timeout=900) as r:
        res = json.loads(r.read())
    print(json.dumps(res, indent=1))
    return 0 if res["results"] and not res["stopped"] else 1


def live(cases: str, times: int) -> int:
    import puffs_sign
    cfg = json.loads(Path("~/.config/puffs/config.json").expanduser().read_text())
    token = os.environ.get("PUFFS_TOKEN") or cfg.get("token", "")
    url = f"http://127.0.0.1:{cfg.get('bridge_port', 8765)}/api/selftest?cases={cases}&times={times}"
    with urllib.request.urlopen(puffs_sign.request(url, token, b"", "POST"), timeout=900) as r:
        res = json.loads(r.read())
    per: dict = {}
    for r in res["results"]:
        p = per.setdefault(r["case"], {"ok": 0, "n": 0, "rule": 0, "got": {}})
        p["ok"] += r["ok"]
        p["n"] += 1
        p["rule"] += r["by_rule"]
        p["got"][r["got"]] = p["got"].get(r["got"], 0) + 1
    for c, p in per.items():
        print(f"{c}: {p['ok']}/{p['n']} passed" + (f", {p['rule']} by the rule" if p["rule"] else "") + "; " +
              ", ".join(f"{g} x{n}" for g, n in p["got"].items()))
    print(f"cost ${res['usd']:.3f}" + (f"; stopped: {res['stopped']}" if res["stopped"] else ""))
    return 0 if res["results"] and all(r["ok"] for r in res["results"]) else 1


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--stub", action="store_true")
    ap.add_argument("--cases", default="")
    ap.add_argument("--times", type=int, default=1)
    ap.add_argument("--dictation", default="", help="low|medium|high: silent dictation timings at that eagerness")
    a = ap.parse_args()
    sys.exit(stub() if a.stub else dictation(a.cases, a.dictation) if a.dictation else live(a.cases, a.times))
