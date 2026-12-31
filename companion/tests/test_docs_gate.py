"""macOS waits for a click on Allow: nothing but the bridge's own one try hangs, and what was missed is caught up."""
import pathlib
import subprocess
import sys
import unittest

COMP = pathlib.Path(__file__).resolve().parents[1]
RUN = r"""
import sys, threading, time, pathlib, tempfile, os
sys.path.insert(0, sys.argv[1])
import puffs_docs as D
D.FIRST_S, D.AGAIN_S = 0.2, 0.05
root = pathlib.Path(tempfile.mkdtemp()) / "Puffs"
(root / "Logs").mkdir(parents=True)
f = root / "Logs/a.log"; f.write_text("old")
allow, caught, said = threading.Event(), [], []
n = [0]
def probe():
    n[0] += 1
    if sys.argv[2] == "waits": allow.wait()
    if sys.argv[2] == "denied" and not allow.is_set(): raise PermissionError(1, "no")
g = D.Gate(root, said.append, lambda: caught.append(f.read_text()), probe).start()
if sys.argv[2] == "fine":
    assert g.open and f.read_text() == "old" and not caught and not said; print("ok"); sys.exit()
t = time.time()
for do in (f.read_text, lambda: f.open("a"), lambda: f.write_text("x"), lambda: os.listdir(root), lambda: list(root.iterdir()), lambda: (root / "n").mkdir(),
           lambda: os.open(f, os.O_RDONLY), f.unlink, lambda: f.replace(root / "b")):
    for _ in range(50):
        try: do(); assert 0, "went through"
        except PermissionError: pass
assert time.time() - t < 1 and threading.active_count() <= 2
pathlib.Path(tempfile.mkdtemp(), "elsewhere").write_text("fine")
allow.set()
for _ in range(100):
    if caught: break
    time.sleep(0.02)
assert caught == ["old"] and f.read_text() == "old" and g.open, caught
assert "click Allow" in said[0] and "is open" in said[1]
print("ok")
"""


class DocsGate(unittest.TestCase):
    def test_nothing_hangs(self):
        for how in ("fine", "waits", "denied"):
            r = subprocess.run([sys.executable, "-c", RUN, str(COMP), how], capture_output=True, text=True, timeout=30)
            self.assertEqual(r.stdout.strip(), "ok", (how, r.stderr[-600:]))

    def test_the_bridge_has_it(self):
        b = (COMP / "puffs_bridge.py").read_text()
        self.assertLess(b.index("puffs_docs.start("), b.index('Path(cfg["vault"]).mkdir('))   # before anything opens a file there
        w = (COMP / "puffs_watch.py").read_text()
        self.assertIn("puffs_docs.is_open()", w)                 # a to-do list that can't be read isn't an empty one


if __name__ == "__main__":
    unittest.main()
