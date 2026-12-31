#!/usr/bin/env python3
"""Force's rule on this Mac (companion/puffs_forcefit.py). Usage: puffs_force_rule.py status | back | fit
fit: the rule worked out again now, from every press kept here.
back: the rule before this one again; Puffs gets it with its next log post."""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "companion"))
import puffs_forcefit as F  # noqa: E402


def say(r) -> str:
    return "none" if not r else f"{r['climb'] / 10:g}% and {r['shift'] / 10:g} px, right on landing {r.get('now') or 'off'}"


def main(argv: list[str]) -> int:
    if argv == ["back"]:
        r = F.back()
        print(f"back to {say(r)}; Puffs gets it with its next log post" if r else "there is no rule before this one")
        return 0 if r else 1
    if argv == ["fit"]:
        F.refit()
        argv = ["status"]
    if argv != ["status"]:
        print(__doc__)
        return 2
    s = F.state()
    ps = [p for p in map(F.parse, F._lines(F.FOLDER)) if p]
    print(f"now {say(s['rule'])}{'' if s['sent'] else ' (not yet on Puffs)'}; before {say(s['before'])}; "
          f"{sum(p['what'] in F.MARKED for p in ps)} marked presses of {len(ps)}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
