"""A daily ceiling on the things that cost money (audit, 18 Dec 2026).

Every ask, Mac job and web-watch check is a paid Claude API call. Each had its own limit
per use, but nothing counted the day: a held talk button, a pile of web watches, or someone
on the Wi-Fi could run the bill up. This counts them per calendar day in
~/.config/puffs/daily-use.json (kept across restarts) and says no past the limit, the way
the cameras' 150 looks a day already work. The hard stop for money is still the monthly
spend limit in the Anthropic Console; this is the seat belt on the Mac.

config.json:  "daily_limits": {"asks": 400, "jobs": 2, "web_checks": 8}    (0 = no limit)
              "monthly_usd": 5                                              (0 = no limit)

The month in dollars (owner, 18 Dec: "I don't want to spend more than $5 a month"): every
answer from Claude reports the tokens it used; note() turns that into dollars with the
price list below and adds it to the month. At the limit, asks stop until the 1st. Mac jobs
and web watches stop earlier (SHARE_FOR_EXTRAS of it), so talking keeps the rest. It is an
estimate from a price list in this file, so the Console limit stays the real stop.
"""
from __future__ import annotations

import json
import os
import threading
import time
from pathlib import Path

DEFAULT_LIMITS = {"asks": 400, "jobs": 2, "web_checks": 8}
DEFAULT_MONTHLY_USD = 5.0
SHARE_FOR_EXTRAS = 0.6   # Mac jobs and web watches stop at 60% of the month's money
# Dollars per million tokens: (input, output, cache read). Writing to the cache is billed at
# 1.25x input. Checked 18 Dec 2026; a model not listed is billed here as the dearest one.
PRICES = {"claude-opus-5-5": (4.0, 20.0, 0.20), "claude-sonnet-5-5": (2.0, 10.0, 0.10),
          "claude-haiku-5-5": (0.10, 0.50, 0.01)}
WEB_SEARCH_USD = 0.01    # per search Claude runs (estimate)
ACTIVE = None            # the bridge's one Daily, so every caller of Claude can note() its use


def cost_usd(model: str, usage) -> float:
    """What one answer cost, from its usage block (an object or a dict)."""
    def g(name):
        v = usage.get(name) if isinstance(usage, dict) else getattr(usage, name, None)
        return v or 0
    inp, out, read = PRICES.get(model) or max(PRICES.values())
    tools = g("server_tool_use")
    searches = (tools.get("web_search_requests") if isinstance(tools, dict)
                else getattr(tools, "web_search_requests", 0)) if tools else 0
    return (g("input_tokens") * inp + g("output_tokens") * out + g("cache_read_input_tokens") * read +
            g("cache_creation_input_tokens") * inp * 1.25) / 1e6 + (searches or 0) * WEB_SEARCH_USD


def note(resp, model: str | None = None) -> None:
    """Call with every answer from Claude. Never raises: counting must not break an answer."""
    try:
        if ACTIVE is not None and getattr(resp, "usage", None) is not None:
            ACTIVE.spend(cost_usd(model or getattr(resp, "model", "") or "", resp.usage))
    except Exception:   # noqa: BLE001
        pass
USE_FILE = Path("~/.config/puffs/daily-use.json")
OPENAI_USE_FILE = Path("~/.config/puffs/openai-use.json")
DONE_FOR_TODAY = "That's my limit for today, so I'll be back tomorrow. You can raise it on the Mac."


class Daily:
    def __init__(self, limits: dict | None = None, path: Path | str | None = None, now=time.time, log=print,
                 monthly_usd: float | None = None):
        self.monthly_usd = DEFAULT_MONTHLY_USD if monthly_usd is None else max(0.0, float(monthly_usd))
        self.month, self.usd = "", 0.0
        self.limits = {**DEFAULT_LIMITS, **{k: int(v) for k, v in (limits or {}).items() if k in DEFAULT_LIMITS}}
        self.path = Path(path or USE_FILE).expanduser()
        self.now, self.log = now, log
        self.lock = threading.Lock()
        self.day, self.used, self.told = "", {}, set()
        try:
            got = json.loads(self.path.read_text())
            self.day, self.used = str(got.get("day", "")), {k: int(v) for k, v in (got.get("used") or {}).items()}
            self.month, self.usd = str(got.get("month", "")), float(got.get("usd", 0))
        except (OSError, ValueError, TypeError, AttributeError):
            pass

    def _today(self) -> str:
        return time.strftime("%Y-%m-%d", time.localtime(self.now()))

    def _roll(self) -> None:
        if self.day != self._today():
            self.day, self.used, self.told = self._today(), {}, set()
        if self.month != self._today()[:7]:
            self.month, self.usd = self._today()[:7], 0.0

    def spend(self, usd: float) -> None:
        with self.lock:
            self._roll()
            self.usd += max(0.0, usd)
            self._save()

    def reserve(self, usd: float) -> str | None:
        """Reserve the estimated cost of a new OpenAI request before sending it.
        Returns the billing month for settlement, or None if it would exceed the cap.
        An interrupted request without usage keeps the reservation. Actual usage can exceed an estimate.
        """
        if not 0 <= usd < 1000:
            raise ValueError("invalid reservation")
        with self.lock:
            self._roll()
            if self.monthly_usd > 0 and self.usd + usd > self.monthly_usd:
                return None
            self.usd += usd
            self._save()
            return self.month

    def settle(self, month: str, reserved: float, actual: float) -> None:
        if not 0 <= reserved < 1000 or not 0 <= actual < 1000:
            raise ValueError("invalid settlement")
        with self.lock:
            self._roll()
            if self.month != month:
                return
            self.usd = max(0.0, self.usd + actual - reserved)
            self._save()

    def spent(self) -> float:
        with self.lock:
            self._roll()
            return round(self.usd, 4)

    def has_money(self, kind: str) -> bool:
        """Money check only, nothing counted: for calls that have no daily cap (the mail sort)."""
        with self.lock:
            self._roll()
            ok = self._money_left(kind)
            if not ok and "$" + kind not in self.told:
                self.told.add("$" + kind)
                self.log(f"monthly limit: about ${self.usd:.2f} of ${self.monthly_usd:.2f} used, so no more "
                         f"{kind} until the 1st. Raise monthly_usd in config.json to change it")
            return ok

    def _money_left(self, kind: str) -> bool:
        import puffs_llm
        other = puffs_llm.paying()           # GPT is chosen: its month decides, the day's counts stay here
        if other is not None and other is not self:
            return other._money_left(kind)
        if self.monthly_usd <= 0:
            return True
        return self.usd < self.monthly_usd * (1.0 if kind == "asks" else SHARE_FOR_EXTRAS)

    def take(self, kind: str) -> bool:
        """Counts one use. False (and nothing counted) once today's limit for it is reached."""
        with self.lock:
            self._roll()
            limit = self.limits.get(kind, 0)
            if not self._money_left(kind):
                if "$" + kind not in self.told:
                    self.told.add("$" + kind)
                    self.log(f"monthly limit: about ${self.usd:.2f} of ${self.monthly_usd:.2f} used, so no more "
                             f"{kind} until the 1st. Raise monthly_usd in config.json to change it")
                return False
            if limit > 0 and self.used.get(kind, 0) >= limit:
                if kind not in self.told:   # said once a day, not on every refusal
                    self.told.add(kind)
                    self.log(f"daily limit reached: {kind} ({limit} today). Raise daily_limits in config.json if "
                             "that's too low; it starts again at midnight")
                return False
            self.used[kind] = self.used.get(kind, 0) + 1
            self._save()
            return True

    def left(self, kind: str) -> int | None:
        with self.lock:
            self._roll()
            limit = self.limits.get(kind, 0)
            return None if limit <= 0 else max(0, limit - self.used.get(kind, 0))

    def _save(self) -> None:
        try:
            self.path.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
            tmp = self.path.with_suffix(".tmp")
            fd = os.open(tmp, os.O_CREAT | os.O_WRONLY | os.O_TRUNC, 0o600)
            with os.fdopen(fd, "w") as f:
                json.dump({"day": self.day, "used": self.used, "month": self.month, "usd": round(self.usd, 6)}, f)
            tmp.replace(self.path)
        except OSError:
            pass   # counting in memory still works
