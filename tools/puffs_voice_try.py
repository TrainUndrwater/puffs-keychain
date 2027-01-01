#!/usr/bin/env python3
"""A made-up talk with the real live voice, silently: how the prompts in puffs_live.py really sound.

    tools/puffs_voice_try.py --out FOLDER --dry                 free: a scripted stand-in for OpenAI
    tools/puffs_voice_try.py --out FOLDER [--before COMMIT]     paid: run by the owner (it reads the live voice key
                                                                as the bridge does, and never shows it)

Speech is made with `say -o` and fed to the call; Puffs' sound goes to files. Nothing is ever played. Tools: only the
calendar is read for real (web search is OpenAI's own); every other tool only records what it was asked. Nothing goes
to Puffs, its history, memories or notes. --before: the prompts of that commit first, one run, to compare.
FOLDER gets talk.json (words, tools, times; it can hold calendar details: never commit it) and the sound.
The spend goes on the month's count, read afresh each time; the bridge keeps its own copy in memory, so a call made
on Puffs before the bridge's next restart can write over it."""
import argparse
import json
import re
import subprocess
import sys
import threading
import time
import types
import wave
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "companion"))
import puffs_ahead  # noqa: E402
import puffs_budget  # noqa: E402
import puffs_forecast  # noqa: E402
import puffs_live as live  # noqa: E402
import puffs_live_memory as memory  # noqa: E402
import puffs_place  # noqa: E402
import puffs_tools  # noqa: E402

INSTALLED = Path("~/Library/Application Support/Puffs/current/companion").expanduser()
TALKS = {   # name: (runs, what is said)
    "demo": (3, ["I need to post a parcel. What's my afternoon look like?",
                 "Ooh, like what?"]),
    "goodnight": (1, ["Thanks, good night."]),
    "sum": (1, ["What's seven times eight?"]),
    "sad": (1, ["I'm sad, my tower fell down."]),
    "weather": (1, ["What's the weather tomorrow?"]),
}
READS = {"calendar", "find_about", "vault_search", "vault_read", "list_read", "mail_search", "mail_read", "contacts", "voice_notes",
         "draft_read"}
TALK_USD = 0.20          # set aside for one talk before it starts
MAP_S = 2.5              # what the place card's map takes on this Mac


class Count(puffs_budget.Daily):
    """The month's count, read from the file again before each addition: the bridge writes the same one."""

    one = threading.Lock()

    def spend(self, usd):
        with self.one:
            self._add(usd)

    def _add(self, usd):
        self.run = getattr(self, "run", 0.0) + max(0.0, usd)
        fresh = puffs_budget.Daily(path=self.path, monthly_usd=self.monthly_usd)
        fresh.spend(usd)
        self.usd = fresh.usd


class Stand:
    """The bridge's tools as the model sees them. calendar: real. The rest records and answers as if done."""

    def __init__(self, cfg, calls, dry):
        self.real, self.calls, self.dry = puffs_tools.Tools(cfg), calls, dry

    def definitions(self):
        return self.real.definitions()

    def lists_for_brain(self):
        return ""

    def memories(self):
        return []

    def run(self, name, args):
        t0 = time.monotonic()
        if name == "calendar" and not self.dry:
            said, bad = self.real.run(name, args)
        elif name == "show_place":
            time.sleep(0 if self.dry else MAP_S)
            said, bad = puffs_place.SHOWN.format(drive=""), False
        elif name in READS:
            said, bad = "Nothing found.", False
        else:
            said, bad = "Done.", False
        self.calls.append({"tool": name, "args": args, "s": round(time.monotonic() - t0, 2)})
        return said, bad


def speech(words, folder):
    p = folder / f"say-{threading.get_ident()}.wav"
    subprocess.run(["say", "-o", str(p), "--data-format=LEI16@16000", words], check=True)   # to a file: no sound
    with wave.open(str(p)) as w:
        pcm = w.readframes(w.getnframes())
    p.unlink()
    n = live.RATE // 50 * 2
    while len(pcm) > n and not live._loud(pcm[-n:]):     # its last word is where the wait starts
        pcm = pcm[:-n]
    return pcm


class Scripted:
    """OpenAI's side for --dry: one hand-over a turn, then the backend's words back."""

    def __init__(self):
        self.q, self.go, self.heard = [], threading.Event(), 0

    def push(self, **ev):
        self.q.append(ev)
        self.go.set()

    def send(self, m):
        if m["type"] == "session.start":
            self.push(type="session.started")
        elif m["type"] == "session.close":
            self.push(type="session.closed", usage={"seconds": 1})
        elif m["type"] == "session.commentary.append":
            import base64
            self.push(type="session.output_transcript.delta", delta=m["content"])
            self.push(type="session.output_audio.delta", delta=base64.b64encode(b"\x00\x20" * live.RATE).decode())
        elif "audio" in m["type"]:
            loud = any(live.base64.b64decode(m.get("audio") or m.get("delta") or ""))
            if self.heard and not loud:
                self.push(type="session.input_transcript.delta", delta="(what was said)")
                self.push(type="session.delegation.created", delegation={"id": f"d{time.monotonic_ns()}"})
            self.heard = loud

    def recv(self):
        while not self.q:
            self.go.wait(1)
            self.go.clear()
        return self.q.pop(0)

    def close(self):
        pass


def scripted_post(key, body):
    if any(isinstance(i, dict) and i.get("type") == "function_call_output" for i in body["input"]):
        out = [{"type": "message", "content": [{"type": "output_text", "text": "A made-up answer."}]}]
    else:
        out = [{"type": "function_call", "name": "show_place", "arguments": "{}", "call_id": "c"}]
    return {"status": "completed", "output": out, "usage": {}}


def talk(name, lines, cfg, key, count, facts, folder, tag, dry):
    calls, rounds, sound, state = [], [], bytearray(), {"first": None, "last": 0.0, "until": 0.0, "answer": None, "back": None}
    tools = memory.CallTools(Stand(cfg, calls, dry), memory.About({}, ""), cfg, lambda **k: None)

    def post(k, body):
        t0 = time.monotonic()
        r = scripted_post(k, body) if dry else live.openai_post(k, body)
        out = r.get("output") or []
        rounds.append({"s": round(time.monotonic() - t0, 2), "searches": sum(o.get("type") == "web_search_call" for o in out)})
        return r
    early = []                           # the place looked up ahead (puffs_ahead), as in a real call
    ahead = puffs_ahead.Ahead(key, count, post=scripted_post if dry else None, log=lambda *a: None)
    ahead.note = early.append
    look = live.gpt_lookup(cfg, key, facts, tools, post=post, ahead=ahead)

    def lookup(said):
        try:
            answer, usd = look(said)
        finally:
            state["back"] = time.monotonic()
        backend.append(answer)
        return answer, usd

    def heard(pcm):
        now = time.monotonic()
        sound.extend(pcm)
        state["until"] = max(now, state["until"]) + len(pcm) / 2 / live.RATE    # when it would have been played
        if live._loud(pcm):
            state["first"] = state["first"] or now
            state["last"] = state["until"]
            if state["back"] and not state["answer"]:
                state["answer"] = now
    backend = []
    s = live.LiveSession(key, count, lookup, heard, voice=live.voice(), log=lambda *a: None,
                         connect=(lambda: ws) if dry else None)
    ws = Scripted() if dry else None
    ahead.alive = lambda: not (s.ending or s.done.is_set())
    if dry:
        ws.send({"type": ""})
    s.start()
    end = time.monotonic() + 15
    while not s.started and not s.done.is_set() and time.monotonic() < end:
        time.sleep(0.05)
    tick, silence, turns = 0.02, bytes(live.RATE // 50 * 2), []

    def feed(pcm):
        at = time.monotonic()
        for i in range(0, len(pcm), len(silence)):
            s.hear(pcm[i:i + len(silence)])
            at += tick
            time.sleep(max(0, at - time.monotonic()))
    feed(silence * 25)
    for line in lines:
        if s.done.is_set():
            break
        n, c, r = len(s.said), len(calls), len(rounds)
        state.update(first=None, last=0.0, answer=None, back=None)
        backend.clear()
        sound.clear()
        feed(speech(line, folder))
        t0 = time.monotonic()
        while time.monotonic() - t0 < 45 and not s.done.is_set():
            feed(silence)
            now = time.monotonic()
            said_it = state["first"] and (not state["back"] or state["answer"])
            if said_it and not s.looking and now > state["last"] + (0.5 if dry else 3):   # quiet: the turn is over
                break
        since = lambda t: round(t - t0, 2) if t else None  # noqa: E731
        with s.lock:
            words = " ".join(w for who, w in s.said[n:] if who == "puffs").strip()
        loud = [i for i in range(0, len(sound), len(silence)) if live._loud(bytes(sound[i:i + len(silence)]))]
        turns.append({"you": line, "puffs": words, "backend": list(backend), "tools": calls[c:], "rounds": rounds[r:],
                      "first_sound_s": since(state["first"]), "answer_s": since(state["answer"]),
                      "spoken_s": round(len(loud) * tick, 1)})
        with wave.open(str(folder / f"{tag}-{len(turns)}.wav"), "wb") as w:
            w.setnchannels(1), w.setsampwidth(2), w.setframerate(live.RATE)
            w.writeframes(bytes(sound))
    s.stop()
    s.done.wait(16)
    return {"talk": name, "run": tag, "checks": checks(name, turns, early), "ahead": early, "turns": turns, "ended": s.reason, "usd": round(s.numbers()["usd"] + sum(x["usd"] for x in early), 4)}


def checks(name, turns, ahead=()):
    """What a script can tell; the reasons themselves are for a person to check against the place's own site."""
    if not turns:
        return {}
    said, called = turns[-1]["puffs"].lower(), [c["tool"] for t in turns for c in t["tools"]]
    out = {"no generic offer": not re.search(r"anything else|let me know", " ".join(t["puffs"] for t in turns), re.I)}
    if name == "demo":
        shown = [c["args"] for c in turns[-1]["tools"] if c["tool"] == "show_place"]
        place = str((shown[-1] if shown else {}).get("name") or "").lower()
        core = [w for w in re.findall(r"[a-z]{4,}", place)]
        out.update({"one place shown": len(shown) == 1, "the place is said": any(w in said for w in core),
                    "found by search": sum(r["searches"] for t in turns for r in t["rounds"]) > 0 or "web_search" in str(ahead),
                    "the first answer didn't search": not any(r["searches"] for r in turns[0]["rounds"]),
                    "nothing done unasked": set(called) <= READS | {"show_place"}, "15 s spoken at most": turns[-1]["spoken_s"] <= 15})
    elif name in ("goodnight", "sad"):
        out.update({"no place": "show_place" not in called, "no question or offer": "have you thought" not in said and "want me to" not in said})
    return out


def old_prompts(commit):
    src = subprocess.run(["git", "-C", str(ROOT), "show", f"{commit}:companion/puffs_live.py"], check=True,
                         capture_output=True, text=True).stdout
    m = types.ModuleType("before")
    m.__file__ = live.__file__
    sys.modules["before"] = m
    exec(compile(src, "before", "exec"), m.__dict__)
    return m.STYLE, m.LOOKUP


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", required=True, type=Path)
    ap.add_argument("--before")
    ap.add_argument("--talks", default=",".join(TALKS))
    ap.add_argument("--most", type=float, default=1.0, help="dollars, at most")
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    a.out.mkdir(parents=True, exist_ok=True)
    if a.dry:
        cfg, key, count = {"voice_personal": True, "voice_private": True, "vault": str(a.out), "mail_accounts": []}, "stub", \
            Count(path=a.out / "dry-use.json", monthly_usd=0)
        facts = lambda: ""  # noqa: E731
    else:
        cfg = json.loads(Path("~/.config/puffs/config.json").expanduser().read_text())
        usd = cfg.get("voice_monthly_usd")
        key, count = live.key(), Count(path=live.VOICE_USE_FILE, monthly_usd=live.DEFAULT_MONTHLY_USD if usd is None else usd)
        if not key:
            print("There's no live voice key on this Mac.")
            return 1
        puffs_tools.CAL_APP = INSTALLED / "calendar" / "bin" / "Puffs Calendar.app"
        sky = puffs_forecast.fetch() or {}
        facts = lambda: f" Local weather (Open-Meteo): {sky['claude']}" if sky.get("claude") else ""  # noqa: E731
        print(f"voice_personal {cfg.get('voice_personal') is True}, voice_private {cfg.get('voice_private') is True}, "
              f"search location {'set' if cfg.get('location') else 'missing'}, weather {'yes' if sky else 'no'}")
    new = (live.STYLE, live.LOOKUP)
    plan = [("before", "demo", old_prompts(a.before))] if a.before else []
    plan += [(f"{n}-{i + 1}", n, new) for n in a.talks.split(",") for i in range(TALKS[n][0])]
    done, going, gate = [], [0], threading.Lock()

    def one(job):
        tag, name, _ = job
        with gate:           # what is still running may cost its whole share
            held = (going[0] + 1) * TALK_USD
            if getattr(count, "run", 0.0) + held > a.most or \
                    count.monthly_usd and count.spent() + held > count.monthly_usd:
                print(f"{tag} not run: the money set aside is used up")
                return
            going[0] += 1
        try:
            got = talk(name, TALKS[name][1], cfg, key, count, facts, a.out, tag, a.dry)
        except Exception as e:   # noqa: BLE001 - one failed talk is a result; the type only
            got = {"talk": name, "run": tag, "turns": [], "ended": f"failed ({type(e).__name__})", "usd": 0.0}
        with gate:
            going[0] -= 1
            done.append(got)
            (a.out / "talk.json").write_text(json.dumps({"usd": round(getattr(count, "run", 0.0), 4), "talks": done}, indent=1))
            print(f"{tag}: {len(got['turns'])} turns, ${got['usd']:.3f} {got['ended']}"
                  + "".join(f"\n    NOT: {k}" for k, ok in got.get("checks", {}).items() if not ok), flush=True)
    # the old prompts by themselves (the prompts are the module's), then the rest three at a time
    for jobs in ([j for j in plan if j[2] is not new], [j for j in plan if j[2] is new]):
        if jobs:
            live.STYLE, live.LOOKUP = jobs[0][2]
            with ThreadPoolExecutor(3) as pool:
                list(pool.map(one, jobs))
    print(f"spent ${getattr(count, 'run', 0.0):.3f}; written to {a.out / 'talk.json'}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
