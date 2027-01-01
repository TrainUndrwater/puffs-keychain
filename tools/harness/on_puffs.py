#!/usr/bin/env python3
"""What the voice needs ready on Puffs itself, the Mac off: reads Puffs' own lines in battery.log. Read only; the lines hold numbers,
never a title, a town or a place.

  python3 tools/harness/on_puffs.py [battery.log]

The days around today, once a day, six hours on and after a change (firmware/main/mycal.c):
  calendar: 30 days read, 84 titles, worth noticing: 1, a last day: 1, 5210 ms, internal RAM 63 KB, PSRAM 1400 KB
In a talk by itself, how many facts went with the calendar's answer (firmware/main/mailcal.c):
  mail: calendar, 6 of 6 answered, 9 events, 0 not placed, 1 noticed, last 207, 2900 ms
A place's card, once its words are said (firmware/main/live.c place_after_tick):
  live place: its card after the words, under its line
Your first words, said while a talk connects (firmware/main/live_logic.c live_early):
  live early: 1640 ms said while connecting, 0 ms lost, buffer 250 KB, 900 ms before it left out, backlog 1840 ms as it came up, gone after 5200 ms
A place ready before anyone asks (firmware/main/ready_place.c), and that it went with the calendar's answer ("1 noticed and its place"):
  place ahead: looked up here, ready, status 200, 1 tries, 1 today, $0.043, 21000 ms, internal RAM 60 KB, PSRAM 900 KB
Exit 1: a line is missing, or the memory was under the floor (20 KB internal, 150 KB PSRAM)."""
import re
import sys
from pathlib import Path

LOG = Path("~/Documents/Puffs/Logs/puffs-battery.log").expanduser()
DAYS = re.compile(r"calendar: (\d+) days read, (\d+) titles( and more)?, worth noticing: (\d+), a last day: (\d+), (\d+) ms, internal RAM (\d+) KB, PSRAM (\d+) KB")
SAID = re.compile(r"mail: calendar, (\d+) of (\d+) answered, \d+ events, \d+ not placed, (\d+) noticed")


def report(text: str) -> tuple[list[str], bool]:
    out, ok = [], True
    m = list(DAYS.finditer(text))
    if not m:
        out.append("days: never read"); ok = False
    else:
        n, titles, more, facts, last, ms, ram, ps = m[-1].groups()
        low = int(ram) < 20 or int(ps) < 150
        out.append(f"days: read {len(m)} times, last {n} days, {titles} titles, {facts} worth noticing ({last} a last day), {int(ms) / 1000:.1f} s, {ram}/{ps} KB free{': LOW' if low else ''}")
        if more:
            out.append("days: more titles than fit, so first and last days aren't told"); ok = False
        ok = ok and not low
    failed = text.count("calendar: its days not read")
    if failed:
        out.append(f"days: {failed} tries failed")
    s = list(SAID.finditer(text))
    out.append(f"talks: {len(s)} calendar answers on Puffs, {sum(int(x[3]) > 0 for x in s)} with something noticed")
    cards = re.findall(r"live place: its card after the words, (under its line|they spoke first)", text)
    out.append(f"place cards: {len(cards)} after the words, {cards.count('they spoke first')} as they spoke")
    e = []
    for m in re.finditer(r"live early: (\d+) ms said while connecting, (\d+) ms lost, buffer \d+ KB, (\d+) ms before it left out, backlog (\d+) ms as it came up, gone after (\d+) ms", text):
        up = re.findall(r"live call: .* up (\d+) sound", text[max(0, m.start() - 1500):m.start()])
        if not up or up[-1] != "0":                                # (hung up before its link was there: nothing went out)
            e.append(tuple(map(int, m.groups())))
    if e:
        out.append(f"first words: {len(e)} talks, backlog up to {max(x[3] for x in e)} ms, made up within {max(x[4] for x in e)} ms, {sum(x[1] for x in e)} ms lost")
        ok = ok and not any(x[1] for x in e)
    a = re.findall(r"place ahead: (looked up here|from the Mac), (ready|none fits|not yet), status \d+, \d+ tries, (\d+) today, \$(\d+\.\d+), \d+ ms, internal RAM (\d+) KB, PSRAM (\d+) KB", text)
    if a:
        here = [x for x in a if x[0] == "looked up here"]
        low = any(int(x[4]) < 20 or int(x[5]) < 150 for x in a)
        out.append(f"place ahead: {sum(x[1] == 'ready' for x in a)} ready ({sum(x[1] == 'ready' and x not in here for x in a)} from the Mac), {len(here)} searches, "
                   f"${sum(float(x[3]) for x in here):.3f}, told in {len(re.findall('noticed and its place', text))} talks{': LOW' if low else ''}")
        ok = ok and not low and all(int(x[2]) <= 2 for x in here)
    return out, ok


if __name__ == "__main__":
    lines, good = report(Path(sys.argv[1] if len(sys.argv) > 1 else LOG).read_text(errors="replace"))
    print("\n".join(lines))
    sys.exit(0 if good else 1)
