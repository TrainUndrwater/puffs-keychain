"""A daily ceiling on the things that cost money (audit, 18 Dec 2026).

Every ask, Mac job and web-watch check is a paid Claude API call. Each had its own limit
per use, but nothing counted the day: a held talk button, a pile of web watches, or someone
on the Wi-Fi could run the bill up. This counts them per calendar day in
~/.config/puffs/daily-use.json (kept across restarts) and says no past the limit, the way
the cameras' 150 looks a day already work. The hard stop for money is still the monthly
spend limit in the Anthropic Console; this is the seat belt on the Mac.

OpenAI's is one limit for this Mac and the keychain together (31 Dec): each counts what it pays itself, and tells the other.

config.json:  "daily_limits": {"asks": 400, "web_checks": 8}    (0 = no limit)
              "monthly_usd": 15                                             (0 = no limit)

The month in dollars (21 Dec: $15 for Claude and for OpenAI each; it was $5): every
answer from Claude reports the tokens it used; note() turns that into dollars with the
price list below and adds it to the month. At the limit, asks stop until the 1st. Web
watches stop earlier (SHARE_FOR_EXTRAS of it), so talking keeps the rest. It is an
estimate from a price list in this file, so the Console limit stays the real stop.
"""
from __future__ import annotations

import json
import os
import re
import threading
import time
from pathlib import Path

DEFAULT_LIMITS = {"asks": 400, "web_checks": 8}
DEFAULT_MONTHLY_USD = 15.0
SHARE_FOR_EXTRAS = 0.6   # web watches and mail sorting stop at 60% of the month's money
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
        self.puffs_own, self.puffs_month, self.puffs_usd = False, "", 0.0   # what the keychain pays OpenAI itself (heard)
        self.limits = {**DEFAULT_LIMITS, **{k: int(v) for k, v in (limits or {}).items() if k in DEFAULT_LIMITS}}
        self.path = Path(path or USE_FILE).expanduser()
        self.now, self.log = now, log
        self.lock = threading.Lock()
        self.day, self.used, self.told = "", {}, set()
        try:
            got = json.loads(self.path.read_text())
            self.day, self.used = str(got.get("day", "")), {k: int(v) for k, v in (got.get("used") or {}).items()}
            self.month, self.usd = str(got.get("month", "")), float(got.get("usd", 0))
            p = got.get("puffs")
            if isinstance(p, dict):
                self.puffs_own, self.puffs_month, self.puffs_usd = p.get("own") is True, str(p.get("month", "")), float(p.get("usd", 0))
        except (OSError, ValueError, TypeError, AttributeError):
            pass

    def _today(self) -> str:
        return time.strftime("%Y-%m-%d", time.localtime(self.now()))

    def _roll(self) -> None:
        if self.day != self._today():
            self.day, self.used, self.told = self._today(), {}, set()
        if self.month != self._today()[:7]:
            self.month, self.usd = self._today()[:7], 0.0

    def heard(self, p: str | None) -> dict | None:
        """The keychain's own sum, as each check-in says it ("202612.1234567", millionths of a dollar; firmware month_logic.h):
        one limit for both (31 Dec). Its whole sum each time, so one said twice is the same; it never goes down in a month, and
        another month's is no use. "0.0": it counts its own, and wants to know what was heard of it. None: an older keychain, whose
        drawings and searches are booked here from its log lines. The answer: {month, mac, puffs}, this side's sum and that one's."""
        m = re.fullmatch(r"(\d{1,6})\.(\d{1,10})", p or "")
        with self.lock:
            self._roll()
            was = (self.puffs_own, self.puffs_month, self.puffs_usd)
            self.puffs_own = bool(m)
            if m and f"{m[1][:4]}-{m[1][4:]}" == self.month:
                self.puffs_usd = max(int(m[2]) / 1e6, self.puffs_usd if self.puffs_month == self.month else 0.0)
                self.puffs_month = self.month
            if was != (self.puffs_own, self.puffs_month, self.puffs_usd):
                self._save()
                self.log("this month's OpenAI count: " + (f"${self.usd:.2f} here, ${self._puffs():.2f} by the keychain itself" if m else
                         "an older keychain, its drawings are booked here"))
            return {"month": int(self.month.replace("-", "")), "mac": round(self.usd * 1e6), "puffs": round(self._puffs() * 1e6)} if m else None

    def _puffs(self) -> float:
        return self.puffs_usd if self.puffs_month == self.month else 0.0

    def _all(self) -> float:
        return self.usd + self._puffs()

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
            if self.monthly_usd > 0 and self._all() + usd > self.monthly_usd:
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
            return round(self._all(), 4)     # the keychain's own with it

    def has_money(self, kind: str) -> bool:
        """Money check only, nothing counted: for calls that have no daily cap (the mail sort)."""
        with self.lock:
            self._roll()
            ok = self._money_left(kind)
            if not ok and "$" + kind not in self.told:
                self.told.add("$" + kind)
                self.log(f"monthly limit: about ${self._all():.2f} of ${self.monthly_usd:.2f} used, so no more "
                         f"{kind} until the 1st. Raise monthly_usd in config.json to change it")
            return ok

    def _money_left(self, kind: str) -> bool:
        import puffs_llm
        other = puffs_llm.paying()           # GPT is chosen: its month decides, the day's counts stay here
        if other is not None and other is not self:
            return other._money_left(kind)
        if self.monthly_usd <= 0:
            return True
        return self._all() < self.monthly_usd * (1.0 if kind == "asks" else SHARE_FOR_EXTRAS)

    def take(self, kind: str) -> bool:
        """Counts one use. False (and nothing counted) once today's limit for it is reached."""
        with self.lock:
            self._roll()
            limit = self.limits.get(kind, 0)
            if not self._money_left(kind):
                if "$" + kind not in self.told:
                    self.told.add("$" + kind)
                    self.log(f"monthly limit: about ${self._all():.2f} of ${self.monthly_usd:.2f} used, so no more "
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
                json.dump({"day": self.day, "used": self.used, "month": self.month, "usd": round(self.usd, 6),
                           **({"puffs": {"own": self.puffs_own, "month": self.puffs_month, "usd": round(self.puffs_usd, 6)}}
                              if self.puffs_own or self.puffs_month else {})}, f)
            tmp.replace(self.path)
        except OSError:
            pass   # counting in memory still works
