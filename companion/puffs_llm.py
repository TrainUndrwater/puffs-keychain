"""One door to the model, Claude or GPT (owner, 21 Dec 2026: "a master toggle").

Every call Puffs makes to Claude asks client() for its client. With Claude chosen that is the Anthropic
client, exactly as before. With GPT chosen it is a stand-in that takes the same call, sends it to OpenAI's
Responses API, and answers in the same shape, so the talk path, tools, time limits, watches and Mac jobs
are one piece of code for both.

  - The choice is made by puffs_model_switch, and only the bridge has it (use()). Default: Claude.
  - GPT needs the owner's three yeses for live voice (notes, cameras, mail), as it now sees the same things.
  - Camera pictures stay with Claude until "gpt_pictures" is on: so far the yes was for descriptions.
  - The key is the live voice one, from the Keychain. Costs go on the same OpenAI month as live voice.
  - Nothing falls back from one company to the other: a failed answer is a failed answer.
"""
from __future__ import annotations

import datetime as dt
import json
import os
import time
import urllib.error
import urllib.request
from pathlib import Path

SOL, LUNA = "gpt-6.2-sol", "gpt-6-luna"
# dollars per million: input, cached input, cache write, output (developers.openai.com, 21 Dec 2026)
PRICES = {SOL: (2.0, 0.10, 2.50, 10.0), LUNA: (0.10, 0.01, 0.125, 0.50)}
SEARCH_USD = 0.01
CONSENT = ("voice_personal", "voice_cameras", "voice_private")
THINKING_ROOM = 2000        # GPT's thinking counts toward its answer's length; Claude's callers don't allow for that

_cfg: dict | None = None
_ledger = None
LOG: Path | None = None                 # the bridge sets it: tests and tools write nothing


class OutOfMoney(Exception):
    """This month's OpenAI limit is used up. No call was made."""


class GPTError(Exception):
    """OpenAI didn't finish an answer."""


def use(cfg: dict | None, ledger=None) -> None:
    """The bridge, at start: its settings (the switch changes cfg["provider"]) and the OpenAI month."""
    global _cfg, _ledger
    _cfg, _ledger = cfg, ledger


def allowed(cfg: dict) -> bool:
    """The owner's three yeses: GPT sees notes, mail and what the cameras saw, or it isn't used at all."""
    return all(cfg.get(k) is True for k in CONSENT)


def ready(cfg: dict) -> bool:
    """May GPT answer? The owner's yeses, a key and a ledger."""
    import puffs_live
    return allowed(cfg) and _ledger is not None and bool(puffs_live.key())


def gpt() -> bool:
    return bool(_cfg) and _cfg.get("provider") == "gpt" and _ledger is not None


def ledger():
    """OpenAI's count of the month (live voice's too), whoever is chosen now. None: there is none, so no GPT."""
    return _ledger


def paying():
    """The month that pays when it isn't Claude's (puffs_budget)."""
    return _ledger if gpt() else None


def client(pictures: bool = False, **kw):
    if gpt() and (not pictures or _cfg.get("gpt_pictures") is True):
        return Client(timeout=kw.get("timeout"))
    import anthropic
    return anthropic.Anthropic(**kw)


class Block(dict):
    """One piece of an answer, in Claude's shape. raw: what OpenAI sent, up to and including it, which has to
    go back word for word in the next round."""
    raw: list = []

    def __getattr__(self, k):
        try:
            return self[k]
        except KeyError:
            raise AttributeError(k) from None


def plain(history: list) -> list:
    """The talk so far as words only, so the other company's model can carry it on. Lookups stay behind."""
    out = []
    for m in history:
        c = m["content"]
        words = c if isinstance(c, str) else " ".join(
            str(_get(b, "text")) for b in c if _get(b, "type") == "text").strip()
        if words and out and out[-1]["role"] == m["role"]:
            out[-1]["content"] += "\n" + words
        elif words:
            out.append({"role": m["role"], "content": words})
    while out and out[-1]["role"] == "user":            # an ask that never got an answer
        out.pop()
    return [{"role": m["role"], "content": m["content"] if m["role"] == "user" else [{"type": "text", "text": m["content"]}]}
            for m in out]


# ------------------------------------------------------------------ Claude's call, as OpenAI wants it

def _get(b, k, default=None):
    return b.get(k, default) if isinstance(b, dict) else getattr(b, k, default)


def _words(content) -> str:
    if isinstance(content, str):
        return content
    return "\n".join(str(_get(b, "text", "")) for b in content or [])


def _input(messages: list) -> list:
    items = []
    for m in messages:
        role, content = m["role"], m["content"]
        if isinstance(content, str):
            items.append({"role": role, "content": content})
            continue
        said = []                                        # words and pictures that belong together
        for b in content:
            t = _get(b, "type")
            if isinstance(b, Block) and b.raw:
                items += b.raw
            elif t == "text":
                said.append({"type": "input_text" if role == "user" else "output_text", "text": _get(b, "text")})
            elif t == "image":
                src = _get(b, "source")
                said.append({"type": "input_image", "image_url": f"data:{src['media_type']};base64,{src['data']}"})
            elif t == "tool_use":
                items.append({"type": "function_call", "call_id": _get(b, "id"), "name": _get(b, "name"),
                              "arguments": json.dumps(_get(b, "input"))})
            elif t == "tool_result":
                items.append({"type": "function_call_output", "call_id": _get(b, "tool_use_id"),
                              "output": ("This failed: " if _get(b, "is_error") else "") + _words(_get(b, "content"))})
        if said:
            items.append({"role": role, "content": said})
    return items


def _all_required(schema: dict) -> bool:
    if schema.get("type") == "object" or "properties" in schema:
        props = schema.get("properties") or {}
        return schema.get("additionalProperties") is False and set(schema.get("required") or ()) == set(props) and \
            all(_all_required(p) for p in props.values())
    return _all_required(schema["items"]) if isinstance(schema.get("items"), dict) else True


def request(**kw) -> dict:
    model = LUNA if "haiku" in str(kw["model"]) else SOL
    out = kw.get("output_config") or {}
    effort = out.get("effort") or "low"
    if model == LUNA and (kw.get("thinking") or {}).get("type") == "disabled":
        effort = "none"                                  # Sol refuses "none"
    body = {"model": model, "input": _input(kw["messages"]), "store": False, "reasoning": {"effort": effort},
            "max_output_tokens": kw["max_tokens"] + (0 if effort == "none" else THINKING_ROOM)}
    if kw.get("system"):
        body["instructions"] = _words(kw["system"])
    fmt = out.get("format") or {}
    if fmt.get("type") == "json_schema":
        body["text"] = {"format": {"type": "json_schema", "name": "answer", "schema": fmt["schema"],
                                   "strict": _all_required(fmt["schema"])}}
    tools = []
    for d in kw.get("tools") or []:
        if str(d.get("type") or "").startswith("web_search"):
            tools.append({"type": "web_search", **({"user_location": d["user_location"]} if d.get("user_location") else {})})
            if d.get("max_uses"):
                body["max_tool_calls"] = d["max_uses"]   # counts OpenAI's own tools only
        elif "input_schema" in d:
            tools.append({"type": "function", "name": d["name"], "description": d.get("description", ""),
                          "parameters": d["input_schema"], "strict": False})
    if tools:
        body["tools"] = tools
        if (kw.get("tool_choice") or {}).get("type") == "none":
            body["tool_choice"] = "none"
    return body


# ------------------------------------------------------------------ OpenAI's answer, as Claude would give it

def cost(model: str, usage: dict, searches: int = 0) -> float:
    d = usage.get("input_tokens_details") or {}
    cached, wrote = d.get("cached_tokens") or 0, d.get("cache_write_tokens") or 0
    fresh = max(0, (usage.get("input_tokens") or 0) - cached - wrote)
    return sum(n * p for n, p in zip((fresh, cached, wrote, usage.get("output_tokens") or 0),
                                     PRICES.get(model) or PRICES[SOL])) / 1e6 + searches * SEARCH_USD


class Answer:
    """usage is left out on purpose: puffs_budget.note() would put it on Claude's month."""
    usage = None

    def __init__(self, r: dict, model: str):
        self.model, status = model, r.get("status")
        if status not in ("completed", "incomplete"):
            raise GPTError(f"OpenAI answered {status or 'nothing'}")
        self.content, waiting, refused, calls = [], [], False, 0
        for o in r.get("output") or []:
            waiting.append(o)
            t, b = o.get("type"), None
            if t == "message":
                parts = o.get("content") or []
                refused = refused or any(p.get("type") == "refusal" for p in parts)
                b = Block(type="text", text="".join(p.get("text", "") for p in parts if p.get("type") == "output_text"))
            elif t == "web_search_call":
                b = Block(type="server_tool_use", name="web_search", id=o.get("id", ""), input={})
            elif t == "function_call" and status == "completed":         # half an answer never acts
                try:
                    args = json.loads(o.get("arguments") or "{}")
                except ValueError:
                    args = None
                if not isinstance(args, dict):
                    raise GPTError("a tool call that made no sense")
                b, calls = Block(type="tool_use", id=o["call_id"], name=o["name"], input=args), calls + 1
            if b is not None:
                b.raw, waiting = waiting, []
                self.content.append(b)
        why = (r.get("incomplete_details") or {}).get("reason")
        self.stop_reason = ("refusal" if refused or why == "content_filter" else "max_tokens" if status == "incomplete"
                            else "tool_use" if calls else "end_turn")
        if status == "incomplete":                       # never sent back half done
            for b in self.content:
                b.raw = []


def _bill(model: str, r: dict, sent=None) -> None:
    u, searches = r.get("usage") or {}, sum(o.get("type") == "web_search_call" for o in r.get("output") or [])
    usd = cost(model, u, searches)
    _ledger.spend(usd)
    _log({"model": model, **getattr(sent, "trace", {}),
          "whole_ms": round((time.monotonic() - getattr(sent, "sent", time.monotonic())) * 1000), "answer": r.get("status"),
          "in": u.get("input_tokens"), "cached": (u.get("input_tokens_details") or {}).get("cached_tokens"),
          "out": u.get("output_tokens"), "searches": searches, "usd": round(usd, 5)})


def _log(one: dict) -> None:
    """One line a request, outside live calls: ids, times, limits, tokens and cost. Never a word that was said."""
    if LOG is None:
        return
    try:
        LOG.parent.mkdir(parents=True, exist_ok=True)
        if LOG.exists() and LOG.stat().st_size > 2_000_000:
            LOG.replace(LOG.with_suffix(".old.jsonl"))
        with os.fdopen(os.open(LOG, os.O_CREAT | os.O_WRONLY | os.O_APPEND, 0o600), "w") as f:
            f.write(json.dumps({"at": dt.datetime.now().astimezone().isoformat(timespec="seconds"), **one}) + "\n")
    except OSError:
        pass                         # an answer never fails for its log line


def _open(body: dict, timeout: float):
    import puffs_live
    key = puffs_live.key()
    if not key:
        raise GPTError("there's no OpenAI key on the Mac")
    req = urllib.request.Request("https://" + puffs_live.HOST + "/v1/responses", data=json.dumps(body).encode(), method="POST",
                                 headers={"Authorization": "Bearer " + key, "Content-Type": "application/json"})
    t0 = time.monotonic()
    try:
        r = urllib.request.build_opener(puffs_live._NoRedirect()).open(req, timeout=timeout)
    except urllib.error.HTTPError as e:
        e, code = puffs_live.refused(e)
        _log({"model": body["model"], **puffs_live.trace(e.headers, e.code, t0, code)})
        raise e from None
    except OSError as e:
        _log({"model": body["model"], **puffs_live.trace(None, 0, t0, type(e).__name__)})
        raise
    r.sent, r.trace = t0, puffs_live.trace(r.headers, r.status, t0)
    return r


class Stream:
    """client.beta.messages.stream(...): the few events the talk path listens for."""

    def __init__(self, body: dict, timeout: float):
        self.body, self.timeout, self.done, self.r = body, timeout, None, None

    def __enter__(self):
        self.r = _open({**self.body, "stream": True}, self.timeout)
        return self

    def __exit__(self, *_):
        self.r.close()
        if self.done is None:        # given up on part way: OpenAI still bills it and never said how much
            _ledger.spend(cost(self.body["model"], {"input_tokens": len(json.dumps(self.body)) // 4, "output_tokens": 500}))

    def __iter__(self):
        for line in self.r:
            if not line.startswith(b"data:"):
                continue
            data = line[5:].strip()
            if data == b"[DONE]":
                return
            ev = json.loads(data)
            t = ev.get("type")
            if t == "response.output_text.delta":
                yield Block(type="content_block_delta", delta=Block(type="text_delta", text=ev.get("delta", "")))
            elif t == "response.output_item.added":
                o = ev.get("item") or {}
                kind = {"function_call": "tool_use", "web_search_call": "server_tool_use"}.get(o.get("type"))
                if kind:
                    yield Block(type="content_block_start",
                                content_block=Block(type=kind, name=o.get("name") or "web_search"))
            elif t in ("response.completed", "response.incomplete", "response.failed"):
                self.done = ev.get("response") or {}
                _bill(self.body["model"], self.done, self.r)
                return
            elif t == "error":
                from puffs_live import slug
                _log({"model": self.body["model"], **getattr(self.r, "trace", {}),
                      "error": slug(ev.get("code")) or "stream_error"})
                raise GPTError("OpenAI stopped part way")

    def get_final_message(self) -> Answer:
        if self.done is None:
            raise GPTError("OpenAI stopped part way")
        return Answer(self.done, self.body["model"])


class Client:
    def __init__(self, timeout: float | None = None):
        self.timeout = timeout or 120.0
        self.messages = self
        self.beta = self

    def _ready(self, kw: dict) -> tuple[dict, float]:
        if not _ledger.has_money("asks"):
            raise OutOfMoney("this month's OpenAI limit is used up")
        return request(**kw), kw.get("timeout") or self.timeout

    def create(self, **kw) -> Answer:
        body, timeout = self._ready(kw)
        with _open(body, timeout) as r:
            got = json.loads(r.read())
        _bill(body["model"], got, r)
        return Answer(got, body["model"])

    def stream(self, **kw) -> Stream:
        return Stream(*self._ready(kw))
