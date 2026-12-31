"""Force's rule fitted again as presses come in (puffs_forcefit.py): made-up runs, and the first 23 marked ones."""
import json
import pathlib
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "companion"))
import puffs_forcefit as F  # noqa: E402


def line(reads, what="push", where="teach", at=1, click=-1, pop=-1):
    out, b = [], (0, 0, 0, 0)
    for r in reads:
        out.append(",".join(str(x - y) for x, y in zip(r, b)))
        b = r
    return f"v1 {at} abc1234 {where} {what} {reads[-1][0] or 1} {click} {pop} {len(reads)} " + " ".join(out)


def press(climb=0.0, shift=0.0, base=2000, seed=0):
    """Rests, then at 600 ms climbs by that share and shifts that far within 0.1 s."""
    return [(t, int(min(base, base * (t + 20) / 120) * (1 + climb * min(max(t - 600, 0) / 100, 1))) + seed, 200 + round(shift * min(max(t - 600, 0) / 100, 1)), 200)
            for t in range(0, 1200, 16)]


def marked():
    """Recorded presses, kept off GitHub: with no file the tests that need them are skipped."""
    f, out = ROOT / "tests" / "host" / "force_presses_29dec.txt", []
    if not f.exists():
        raise unittest.SkipTest("the recorded presses aren't here")
    for part in f.read_text().split("press ")[1:]:
        kind, _, reads = part.partition("\n")
        out.append((kind, [tuple(map(int, r.split())) for r in reads.splitlines()]))
    return out


class Fit(unittest.TestCase):
    def setUp(self):
        self.d = tempfile.TemporaryDirectory()
        self.addCleanup(self.d.cleanup)
        self.f = pathlib.Path(self.d.name)
        self.said = []

    def take(self, lines, over=True):
        return F.take("\n".join(lines) + "\n", over, self.said.append, self.f)

    def base(self, n=8):
        return [line(press(0.3, 12, seed=i), at=i) for i in range(n)] + [line(press(0.02, 1, seed=i), "hold", at=i) for i in range(n)]

    def test_as_on_puffs(self):            # the same signs as touch_sig_logic.c, on every press there is
        main = r'''#include "touch_sig_logic.h"
#include <stdio.h>
#include <stdlib.h>
int main(int n, char **v) { tr_rule_set((tr_rule_t){ 80, 60, n > 1 ? atoi(v[1]) : 0 }); int ms, t; float x, y; tr_press_t p = { 0 }; while (scanf("%d %d %f %f", &ms, &t, &x, &y) == 4) { tr_feed(&p, ms, t, x, y); if (p.r[(p.n - 1) % TR_KEEP].mean) printf("%d %d %.2f\n", ms, p.climb, p.shift * 10); } return p.fired; }'''
        c = self.f / "t.c"
        c.write_text(main)
        fw = ROOT / "firmware" / "main"
        subprocess.run(["cc", "-I", fw, c, fw / "touch_sig_logic.c", "-lm", "-o", self.f / "t"], check=True)
        for kind, reads in marked():
            r = subprocess.run([self.f / "t"], input="\n".join(" ".join(map(str, x)) for x in reads), capture_output=True, text=True)
            c_signs = [(int(a), float(b)) for _, a, b in (x.split() for x in r.stdout.splitlines())]
            mine = F.signs(reads)
            self.assertEqual(bool(r.returncode), F.pops(mine, 80, 60), kind)
            for now in (1700, 2000, 2400):
                r = subprocess.run([self.f / "t", str(now)], input="\n".join(" ".join(map(str, x)) for x in reads), capture_output=True, text=True)
                self.assertEqual(bool(r.returncode), F.pops(mine, 80, 60) or F.first(reads) >= now, (kind, now))
            for a, b in zip(c_signs, mine):
                self.assertTrue(a[0] == b[0] and abs(a[1] - b[1]) < 0.1, (kind, a, b))

    def test_the_first_round_keeps_the_rule(self):
        ps = [F.parse(line(r, k)) for k, r in marked() if k in F.MARKED]
        r = F.fit(ps, F.START)
        self.assertEqual((r["old_hits"], r["old_false"], r["pushes"], r["others"], r["better"]), (10, 0, 10, 13, False))

    def test_a_good_run_improves(self):     # softer pushes than the rule takes, holds still quiet
        self.take(self.base())
        self.assertEqual(F.state(self.f)["rule"], F.START)
        r = self.take([line(press(0.18, 4.6, seed=50 + i), at=50 + i) for i in range(6)])
        self.assertTrue(r["better"] and r["false"] == 0 and r["hits"] > r["old_hits"], r)
        s = F.state(self.f)
        self.assertTrue(F.ok(s["rule"]) and s["rule"]["shift"] < 60 and not s["sent"] and s["before"] == F.START, s)
        self.assertTrue(self.said[-2].endswith("changed"), self.said)
        want = b"ok force %d %d 0" % (s["rule"]["climb"], s["rule"]["shift"])
        self.assertLess(len(want), 31)      # Puffs' answer buffer
        self.assertEqual(F.answer("nothing", self.f), want)
        self.assertEqual(F.answer("force rule: took 80 60, was 80 60\n", self.f), want)   # not that one
        self.assertIsNone(F.answer("x force rule: took %d %d, was 80 60\n" % (s["rule"]["climb"], s["rule"]["shift"]), self.f))
        self.assertIsNone(F.answer("nothing", self.f))
        self.assertEqual(F.back(self.f), F.START)
        self.assertEqual(F.answer("nothing", self.f), b"ok force 80 60 0")

    def test_a_level_that_was_decided_stays(self):   # 30 Dec 6:05 PM: 2400 by hand; a fit would switch it off, for the firm holds
        rule = {**F.START, "now": 2400}
        (self.f / "rule.json").write_text(json.dumps({"rule": rule, "before": None, "sent": True, "fitted": 0, "firm": True}))
        self.take(self.base() + [line(press(0.18, 4.6, seed=50 + i), at=50 + i) for i in range(6)])
        self.assertEqual(F.state(self.f)["rule"]["now"], 2400)
        self.assertTrue(F.state(self.f)["firm"] and "as decided" in self.said[-1], self.said)

    def test_a_sloppy_run_is_refused(self):  # pushes that are no pushes, holds that are pushes
        self.take(self.base())
        r = self.take([line(press(0.03, 1, seed=60 + i), at=60 + i) for i in range(6)] + [line(press(0.3, 12, seed=70 + i), "hold", at=70 + i) for i in range(6)])
        self.assertFalse(r["better"], r)
        self.assertEqual((F.state(self.f)["rule"], F.state(self.f)["sent"]), (F.START, True))
        self.assertTrue(self.said[-2].endswith("kept"))

    def test_a_half_run_is_kept_and_adds_up(self):
        self.take(self.base(3))
        self.assertIsNone(self.take(self.base(3)))                 # nothing new: the same lines again
        self.assertIsNone(self.take(self.base(4), over=False))     # two more, no run ended
        self.assertEqual(len(F._lines(self.f)), 8)
        self.assertIsNotNone(self.take(self.base(6), over=False))  # six more by now
        self.assertEqual(len(F._lines(self.f)), 12)

    def test_pushes_right_on_landing(self):
        def low(base, n, what, at, seed=0):
            return [line(press(0.02, 1, base=base + 40 * i, seed=seed), what, at=at + i) for i in range(n)]
        self.take(self.base())
        self.take(low(3100, 4, "now", 100))                       # four: not enough to say
        self.assertEqual((F.state(self.f)["rule"]["now"], self.said[-1].endswith("off")), (0, True))
        r = self.take(low(3300, 2, "now", 110) + low(1900, 4, "tap", 120))
        s = F.state(self.f)
        self.assertTrue(r["landing"]["good"] and 2050 < s["rule"]["now"] < 3100 and (s["rule"]["climb"], s["rule"]["shift"]) == (80, 60), (r, s))
        self.assertEqual(F.answer("nothing", self.f), b"ok force 80 60 %d" % s["rule"]["now"])
        self.assertIsNotNone(F.answer("force rule: took 80 60, was 80 60", self.f))          # a build that knows only two
        self.assertIsNone(F.answer("force rule: took 80 60 %d, was 80 60 0" % s["rule"]["now"], self.f))
        self.take(low(3100, 8, "hold", 130, 7))                     # light ones just as high: it's off again
        self.assertEqual(F.state(self.f)["rule"]["now"], 0)

    def test_landing_pushes_like_holds_stay_off(self):
        self.take(self.base())
        self.take([line(press(0.02, 1, base=2000 + 30 * i), "now", at=200 + i) for i in range(6)])
        self.assertEqual(F.state(self.f)["rule"], F.START)

    def test_a_step_that_asked_for_a_push_is_its_label(self):   # 29 Dec 7:18 PM: pushes made in Teach with no click
        self.take(self.base())
        lines = [line(press(0.3, 12, seed=i), "unmarked", at=700 + i) for i in range(2)] + [line(press(0.3, 12, seed=5), "unmarked", "practice", at=702)]
        (self.f / "labels.json").write_text(json.dumps({"700": "push", "702": "push", "x": 1}) .replace('"x"', '"9"'))
        self.take(lines, True)
        self.assertEqual(F.state(self.f)["fitted"], 17)            # only the one it names, and only Teach's
        self.assertIn("teach, 2 new presses: 1 push, 1 unmarked", " ".join(self.said))
        (self.f / "labels.json").write_text("{half")
        self.assertEqual(F._labels(self.f), {})

    def test_the_climbs_own_finds_arent_counted_twice(self):
        at = lambda base, what, n, share=0.02, px=1: [dict(what=what, reads=F.parse(line(press(share, px, base=base + i), "now"))["reads"]) for i in range(n)]  # noqa: E731
        rest = at(1500, "tap", 5)
        r = F.fit_now(at(3000, "now", 3) + at(3000, "push", 2) + at(2000, "push", 1, .3, 12) + rest, dict(F.START))   # Practice's "push": the climb missed it
        self.assertEqual((r["asked"], r["hits"], r["false"], r["good"]), (5, 5, 0, True))
        self.assertGreaterEqual(r["now"], 1.2 * 1500)               # well clear of the highest that wasn't one
        self.assertEqual(F.fit_now(at(3000, "now", 4) + rest, dict(F.START))["now"], 0)              # four more: not worth it yet
        self.assertEqual(F.fit_now(at(3000, "now", 6) + rest + at(2600, "hold", 1), dict(F.START))["now"], 0)   # one heavy hold: too close

    def test_refit(self):
        self.take(self.base())
        self.assertIsNone(self.take([]))
        self.assertIsNotNone(F.refit(self.said.append, self.f))

    def test_unmarked_never_counts(self):
        self.take(self.base())
        self.assertIsNone(self.take([line(press(0.18, 4.6, seed=i), w, "practice", at=90 + i) for i, w in enumerate(["free", "again", "unmarked"] * 4)]))
        self.assertEqual((len(F._lines(self.f)), F.state(self.f)["fitted"]), (28, 16))
        self.assertIn("practice, 12 new presses: 4 free, 4 again, 4 unmarked; 0 of 12 held ones pop, 12 climbed enough and didn't shift with it", self.said[-1])
        self.take([line(press(0.3, 12), w, "home", at=95) for w in F.HOME])
        self.assertEqual((F.state(self.f)["fitted"], F.parse(line(press(0.3, 12), "push", "home"))), (16, None))
        before = F.state(self.f)["rule"]
        r = self.take([line(press(0.02, 1, seed=99), "hold", at=99)])     # the next fit says what they'd do, and that's all
        self.assertEqual((r["free"], r["free_pop"], r["better"], F.state(self.f)["rule"]), (4, 0, False, before))

    def test_bad_lines_and_a_bad_file(self):
        good = line(press(0.3, 12))
        for bad in ("", "press 3", good[:-9], good + " 1,2,3,4", good.replace(" push ", " shove "), good.replace("v1", "v2"), good.replace(" 16,", " -16,", 1), good.replace(" 0,", " 0,99999", 1)):
            self.assertIsNone(F.parse(bad), bad[:60])
        self.assertIsNotNone(F.parse(good))
        for rule in ({"climb": 0, "shift": 60}, {"climb": 80, "shift": 900}, {"climb": 80.5, "shift": 60}, {"climb": "80", "shift": 60}, {"climb": 80, "shift": 60, "now": 700}, [], None):
            (self.f / "rule.json").write_text(json.dumps({"rule": rule, "before": None, "sent": False, "fitted": 0}))
            self.assertEqual(F.state(self.f)["rule"], F.START)
            self.assertIsNone(F.answer("nothing", self.f), rule)
        (self.f / "rule.json").write_text("{half")
        self.assertIsNone(F.answer("nothing", self.f))

    def test_the_round_with_maps(self):     # Teach of 30 Dec: kept, told, and it never moves the rule by itself
        said = []
        text = "\n".join(line(press(0.3, 12, seed=k), what, "round", at=k) for k, what in enumerate(("push", "firmpush", "now", "hold", "tap", "slide", "again") * 6))
        self.assertIsNone(F.take(text, True, said.append, self.f))
        self.assertEqual((len(F._lines(self.f)), F.state(self.f)["rule"]), (42, F.START))
        self.assertIn("Teach, 42 new presses: 6 push, 6 firmpush, 6 now, 6 hold, 6 tap, 6 slide, 6 again", said[0])
        card = {"maps.at": b"1\n", "map-00001.bin": b"m1 5 abc1234 home opened 900 850 2 2 2 1\n" + bytes([1, 44, 0, 9, 0, 8, 255, 255, 0, 6]) + bytes([1, 60, 0, 1, 0, 2, 0, 3, 0, 4]) + b"m1 6 cut"}
        asked = []

        def get(name, to):
            asked.append(name)
            if name not in card:
                e = OSError("gone"); e.code = 404
                raise e
            to.write_bytes(card[name])
        self.assertEqual(F.take_maps(lambda n: card.get(n, b"").decode(), get, self.f), 1)
        self.assertEqual(F.take_maps(lambda n: card.get(n, b"").decode(), get, self.f), 1)
        self.assertEqual(asked, ["map-00000.bin", "map-00001.bin", "map-00001.bin"])   # the newest again: it grows
        self.assertEqual(F.take_maps(lambda n: "", get, self.f), 0)
        (p,) = F.maps(self.f / "maps" / "map-00001.bin")
        self.assertEqual((p["what"], p["pop"], p["reads"]), ("opened", 850, [(11265, [9, 8, -1, 6]), (15361, [1, 2, 3, 4])]))

    def test_when_it_looks(self):
        self.assertEqual([F.news(x) for x in ("force teach: left, 5 of 23 done", "force teach: 5 of 23, hold: took", "force try: over, 3 pops", "tick")],
                         [(True, True), (False, False), (True, False), (False, False)])
        b = (ROOT / "companion" / "puffs_bridge.py").read_text()
        self.assertIn('return self._reply(200, puffs_forcefit.answer(lines) or b"ok")', b)
        self.assertIn('if (!strncmp(out, "ok force ", 9)) tsig_rule_take(out + 9);', (ROOT / "firmware" / "main" / "main.c").read_text())

    def test_a_missed_push_is_told_by_the_next_one(self):   # 30 Dec: a rest that ends with nothing has no label of its own
        def home(at, what, ms=900, x=200):
            return {"at": at, "where": "home", "what": what, "ms": ms, "reads": [(290, 1900, x, 200)] * 5}
        a, b = home(100, "none"), home(102, "opened")
        self.assertEqual(F.missed([a, b]), [a])
        self.assertEqual(F.missed([a, home(104, "opened")]), [])          # 3 s later
        self.assertEqual(F.missed([a, home(102, "opened", x=300)]), [])   # elsewhere
        self.assertEqual(F.missed([a, home(102, "none")]), [])


if __name__ == "__main__":
    unittest.main()
