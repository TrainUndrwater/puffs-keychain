"""Long jobs on the Mac (roadmap 6): asks that need minutes of work.

You ask the keychain for something you'd normally sit down at the Mac for
("put together a brief on Acme before Thursday", "compare three kids' bikes",
"summarise today's Puffs chats into a note"). Puffs says one line and carries
on; the Mac works on it in the background with Claude and a read-only set of
tools: your notes, lists, drafts, mail, calendar and web search. It never sends,
buys, deletes or runs anything. The result is one new note in the folder
Puffs writes to (Claude/From Puffs, or the Puffs vault), and a "Ready" item
in Watching with a two or three line summary.

While a job runs it shows in Watching under "Keeping an eye on" as "Working
on it"; tapping it and choosing Stop (or saying "cancel that job") stops it.
Each job has a time limit (job_minutes, 20 by default) and is logged in
Puffs/Log.md.
"""
from __future__ import annotations

import datetime as dt
import json
import re
import threading
import time
from pathlib import Path

STATE_PATH = Path("~/.config/puffs/jobs.json").expanduser()
MAX_RUNNING = 2
MAX_STEPS = 40          # tool rounds per job
READ_ONLY = ("vault_search", "vault_read", "list_read", "draft_read", "calendar", "mail_search", "mail_read")

JOB_STYLE = (
    "You are Puffs, the user's helper, working on a longer task at their Mac while they're out. "
    "Nobody is waiting on the line: take the time to do it well. Use the tools to read their notes, "
    "lists, drafts, email and calendar, and search the web when the task needs outside facts (cite sources "
    "as links). You can only read: never claim to have sent, bought, booked or deleted anything. "
    "If the task asks for something you can't do (sending, buying), do the preparation and say what's "
    "left for them. Your final answer is saved for you as a new note in their vault, so don't ask "
    "them to save or paste anything. When you're done, answer with JSON only: "
    '{"title": "a short note title", "summary": "two or three short plain sentences for a tiny round '
    'screen: what you found or made", "note": "the full result in Markdown"}.'
)
RESULT_SCHEMA = {
    "type": "object",
    "properties": {"title": {"type": "string"}, "summary": {"type": "string"}, "note": {"type": "string"}},
    "required": ["title", "summary", "note"],
    "additionalProperties": False,
}


def _short(s: str, n: int = 220) -> str:
    """Two or three sentences for the round screen, cut at a sentence end."""
    s = " ".join(s.split())
    if len(s) <= n:
        return s
    cut = max(s.rfind(p, 0, n) for p in (". ", "! ", "? "))
    return s[:cut + 1] if cut > 40 else s[:n - 3].rsplit(" ", 1)[0] + "..."


def _slug(s: str) -> str:
    s = re.sub(r"\s*\b\d{4}-\d{2}-\d{2}\b\s*", " ", s)   # the file name starts with the date already
    return re.sub(r"[^A-Za-z0-9 ,'&()-]+", "", s).strip()[:60] or "Puffs job"


class LongJobs:
    def __init__(self, cfg: dict, tools, log=print, activity=lambda what, result: None,
                 client_factory=None, state_path: Path = STATE_PATH):
        self.cfg = cfg
        self.tools = tools                  # puffs_tools.Tools: only its read-only tools are used
        self.log = log
        self.activity = activity            # one line in Puffs/Log.md
        self.client_factory = client_factory or self._client
        self.state_path = state_path
        self.lock = threading.Lock()
        self.limit_s = float(cfg.get("job_minutes") or 20) * 60
        self.state = {"next": 1, "jobs": []}
        try:
            self.state.update(json.loads(state_path.read_text()))
        except (OSError, ValueError):
            pass
        for j in self.state["jobs"]:        # the bridge restarted mid-job: that run is gone
            if j["status"] == "running":
                j.update(status="failed", summary="Stopped when the Mac's bridge restarted. Ask again?",
                         ended=time.time())
        self.notes: list[str] = []          # chat notes for the next answer ("Ready on the Mac: ...")
        self._cancel: dict[str, threading.Event] = {}
        self._save()

    @staticmethod
    def _client():
        import anthropic
        return anthropic.Anthropic()

    def _save(self) -> None:
        self.state["jobs"] = self.state["jobs"][-30:]
        try:
            self.state_path.parent.mkdir(parents=True, exist_ok=True)
            tmp = self.state_path.with_suffix(".tmp")
            tmp.write_text(json.dumps(self.state, indent=1))
            tmp.replace(self.state_path)
        except OSError as e:
            self.log(f"jobs: couldn't save state: {e}")

    def _job(self, jid: str) -> dict | None:
        return next((j for j in self.state["jobs"] if j["id"] == jid), None)

    # ---------------------------------------------------------------- start / stop
    def start(self, title: str, task: str) -> dict:
        title, task = " ".join(title.split())[:60], task.strip()[:4000]
        if not title or not task:
            raise ValueError("a job needs a title and a task")
        with self.lock:
            running = [j for j in self.state["jobs"] if j["status"] == "running"]
            if len(running) >= MAX_RUNNING:
                raise ValueError(f"already working on {MAX_RUNNING} jobs; one has to finish first")
            budget = getattr(self, "budget", None)   # the day's ceiling (puffs_budget; audit, 18 Dec)
            if budget is not None and not budget.take("jobs"):
                raise ValueError(f"that's all the Mac jobs for today ({budget.limits['jobs']}); "
                                 "tell the user it can start another tomorrow")
            jid = f"j{self.state['next']}"
            self.state["next"] += 1
            job = {"id": jid, "title": title, "task": task, "status": "running", "started": time.time(),
                   "ended": 0, "summary": "", "path": "", "seen": False}
            self.state["jobs"].append(job)
            self._cancel[jid] = threading.Event()
            self._save()
        self.activity(f"Mac job started: {title}", "working")
        self.log(f"job {jid} started: {title}")
        threading.Thread(target=self._run, args=(jid,), name=f"job-{jid}", daemon=True).start()
        return job

    def cancel(self, which: str = "") -> dict | None:
        """Stops a running job: by id, by words from its title, or the latest."""
        which = (which or "").strip().lower()
        with self.lock:
            running = [j for j in self.state["jobs"] if j["status"] == "running"]
            pick = next((j for j in running if j["id"] == which), None)
            if not pick and which and which not in ("that", "it", "this", "the job", "that job", "last"):
                words = set(re.findall(r"[a-z0-9]+", which)) - {"the", "a", "job", "on", "about", "my"}
                scored = [(len(words & set(re.findall(r"[a-z0-9]+", j["title"].lower()))), j) for j in running]
                scored = [s for s in scored if s[0] > 0]
                pick = max(scored, key=lambda s: s[0])[1] if scored else None
            elif not pick and running:
                pick = running[-1]
            if not pick:
                return None
            pick.update(status="cancelled", ended=time.time(), summary="Stopped.", seen=True)
            ev = self._cancel.get(pick["id"])
            self._save()
        if ev:
            ev.set()
        self.activity(f"Mac job cancelled: {pick['title']}", "stopped")
        self.log(f"job {pick['id']} cancelled")
        return pick

    def dismiss(self, jid: str) -> bool:
        with self.lock:
            j = self._job(jid)
            if not j or j["status"] == "running":
                return False
            j["seen"] = True
            self._save()
            return True

    # ---------------------------------------------------------------- the work
    def _run(self, jid: str) -> None:
        job = self._job(jid)
        stop = self._cancel[jid]
        deadline = job["started"] + self.limit_s
        try:
            result = self._work(job, stop, deadline)
        except Exception as e:   # keep the bridge alive whatever happens
            result = None
            err = f"{e.__class__.__name__}: {e}"
            self.log(f"job {jid} failed: {err}")
        with self.lock:
            if job["status"] != "running":   # cancelled meanwhile
                return
            if result is None:
                job.update(status="failed", ended=time.time(),
                           summary=("Ran out of time before it was done." if time.time() > deadline
                                    else "Something went wrong on the Mac. Ask again?"))
            else:
                path = self._write_note(job, result)
                job.update(status="ready", ended=time.time(), path=path,
                           summary=_short(result["summary"]))
            self.notes.append(f"Ready on the Mac: {job['title']}" if job["status"] == "ready"
                              else f"Mac job didn't finish: {job['title']}")
            self._save()
        mins = (job["ended"] - job["started"]) / 60
        self.activity(f"Mac job {job['status']}: {job['title']}" + (f" ({job['path']})" if job["path"] else ""),
                      f"{mins:.0f} min")
        self.log(f"job {jid} {job['status']} after {mins:.1f} min" + (f": {job['path']}" if job["path"] else ""))

    def _defs(self) -> list[dict]:
        defs = [d for d in self.tools.definitions()
                if d.get("name") in READ_ONLY or d.get("type", "").startswith("web_search")]
        for d in defs:   # a job may search more than a quick voice answer
            if d.get("type", "").startswith("web_search"):
                d["max_uses"] = max(int(d.get("max_uses") or 0), 15)
        return defs

    def _work(self, job: dict, stop: threading.Event, deadline: float) -> dict | None:
        client = self.client_factory()
        today = dt.datetime.now().astimezone().strftime("%A %-d %B %Y, %-I:%M %p")
        system = JOB_STYLE + f"\n\nNow: {today}."
        extra = self.tools.context() if hasattr(self.tools, "context") else ""
        if extra:
            system += "\n\n" + extra
        messages = [{"role": "user", "content": f"Task: {job['task']}"}]
        defs = self._defs()
        for step in range(MAX_STEPS):
            if stop.is_set() or time.time() > deadline:
                return None
            last = step == MAX_STEPS - 1 or deadline - time.time() < 90
            kwargs = dict(model=self.cfg["api_model"], max_tokens=16000, system=system, messages=messages,
                          output_config={"effort": "medium", "format": {"type": "json_schema", "schema": RESULT_SCHEMA}},
                          betas=["server-side-fallback-2026-07-01"], fallbacks="default")
            if defs:
                kwargs["tools"] = defs
                if last:
                    kwargs["tool_choice"] = {"type": "none"}   # out of time or rounds: write it up now
            msg = client.beta.messages.create(**kwargs)
            import puffs_budget
            puffs_budget.note(msg)
            if msg.stop_reason == "refusal":
                return None
            messages.append({"role": "assistant", "content": [b for b in msg.content
                                                              if getattr(b, "type", "") not in ("thinking", "redacted_thinking")] or
                             [{"type": "text", "text": "(working)"}]})
            if msg.stop_reason == "pause_turn":
                continue
            calls = [b for b in msg.content if b.type == "tool_use"]
            if msg.stop_reason == "tool_use" and calls:
                results = []
                for c in calls:
                    if c.name not in READ_ONLY:   # belt and braces: only the read-only tools run
                        out, err = "That tool isn't available for jobs.", True
                    else:
                        out, err = self.tools.run(c.name, c.input)
                    results.append({"type": "tool_result", "tool_use_id": c.id, "content": out, "is_error": err})
                messages.append({"role": "user", "content": results})
                continue
            text = "".join(b.text for b in msg.content if b.type == "text").strip()
            try:
                out = json.loads(text)
            except ValueError:
                out = {"title": job["title"], "summary": text[:240], "note": text}
            if not str(out.get("note", "")).strip():
                return None
            return {k: str(out.get(k) or "") for k in ("title", "summary", "note")}
        return None

    def _write_note(self, job: dict, result: dict) -> str:
        files = self.tools.actions or self.tools.vault
        name = f"{dt.date.today().isoformat()} {_slug(result['title'] or job['title'])}"
        rel = f"{name}.md"
        for n in range(2, 50):
            try:
                files.read(rel)
            except Exception:
                break
            rel = f"{name} ({n}).md"
        body = (f"---\nsource: puffs-keychain\ntype: puffs-job\nasked: \"{job['task'][:200].replace(chr(34), chr(39))}\"\n"
                f"tags: [puffs]\n---\n# {result['title'] or job['title']}\n\n"
                f"> {result['summary']}\n\n{re.sub(r'^#\s+[^\n]*\n+', '', result['note'].strip())}\n")
        files.write(rel, body)
        return rel

    # ---------------------------------------------------------------- for the keychain
    def take_notes(self) -> list[str]:
        with self.lock:
            out, self.notes = self.notes, []
            return out

    def watching(self) -> tuple[list[dict], list[dict]]:
        """(items, watches) to merge into GET /watch: finished jobs wait as a
        "Ready" card; running ones show under "Keeping an eye on"."""
        now = time.time()
        items, watches = [], []
        with self.lock:
            for j in self.state["jobs"]:
                if j["status"] == "running":
                    m = int((now - j["started"]) / 60)
                    watches.append({"id": j["id"], "title": j["title"],
                                    "line": f"Working on it - {m} min" if m else "Working on it",
                                    "status": "Still working on it. Tap Stop to cancel."})
                elif not j["seen"] and now - j["ended"] < 3 * 86400:
                    ok = j["status"] == "ready"
                    items.append({"id": j["id"], "title": ("Ready: " if ok else "Not done: ") + j["title"],
                                  "source": "Mac", "to": "", "kind": "hit",
                                  "question": j["summary"] + (" The full note is on your Mac." if ok else ""),
                                  "age_min": int((now - j["ended"]) / 60)})
        return items, watches

    def say(self, jid: str) -> str:
        """The short spoken line for a job's card (never the summary itself)."""
        j = self._job(jid)
        if not j:
            return ""
        if j["status"] == "running":
            return "Still working on that one."
        return "It's ready. The full note is on your Mac." if j["status"] == "ready" else "That one didn't finish."

    def for_brain(self) -> str:
        with self.lock:
            run = [j for j in self.state["jobs"] if j["status"] == "running"]
            done = [j for j in self.state["jobs"][-5:] if j["status"] != "running"]
        lines = []
        if run:
            lines.append("Mac jobs running now: " + "; ".join(f"{j['title']} ({j['id']})" for j in run) + ".")
        if done:
            lines.append("Recent Mac jobs: " + "; ".join(f"{j['title']}: {j['status']}"
                                                         + (f", note {j['path']}" if j["path"] else "") for j in done) + ".")
        return "\n".join(lines)
