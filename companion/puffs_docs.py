"""The Puffs folder in Documents, while macOS waits for someone to click Allow (30 Dec: a new build of the menu bar app was asked about,
nobody was at the Mac, and every open() of the bridge hung for good: a stuck thread each time Puffs sent its log).

One try of our own waits for that click. Till it comes, every other open in that folder fails at once (OSError, which all who read or
write there handle already), so talks, alerts and the kit go on. Then what was missed is caught up (on_open)."""
from __future__ import annotations

import os
import sys
import threading
import time
from pathlib import Path

FIRST_S = 3.0        # so long an open waits for the first try to come back
AGAIN_S = 60.0       # it said no: looked at again
EVENTS = ("open", "os.listdir", "os.scandir", "os.mkdir", "os.rename", "os.remove", "os.rmdir")


class Gate:
    def __init__(self, root, log=print, on_open=None, probe=None):
        self.root = str(Path(root).expanduser())
        self.log, self.on_open = log, on_open or (lambda: None)
        self._probe = probe or (lambda: (os.listdir(self.root), os.listdir(os.path.join(self.root, "Logs"))))
        self._mine = threading.local()       # the one try that may wait
        self._first = threading.Event()
        self.open = False
        self.waited = False                  # it wasn't open right away

    def start(self) -> "Gate":
        sys.addaudithook(self._hook)
        threading.Thread(target=self._wait, daemon=True, name="documents").start()
        if not self._first.wait(FIRST_S) or not self.open:
            self.waited = True
            self.log("WARNING documents: macOS doesn't let the bridge into the Puffs folder yet: click Allow on the Mac")
            self._first.set()
        return self

    def _wait(self) -> None:
        self._mine.on = True
        while not self.open:
            try:
                self._probe()
                self.open = True
            except FileNotFoundError:        # a new folder: nothing to be let into yet
                self.open = True
            except OSError:
                self._first.set()
                time.sleep(AGAIN_S)
        self._first.set()
        self._mine.on = False
        if self.waited:
            self.log("documents: the Puffs folder is open")
            try:
                self.on_open()
            except Exception as e:           # never this thread's end without a word
                self.log(f"documents: catching up failed: {e.__class__.__name__}")

    def _hook(self, event: str, args: tuple) -> None:
        if self.open or event not in EVENTS or getattr(self._mine, "on", False):
            return
        for p in args[:2]:
            if isinstance(p, bytes):
                p = os.fsdecode(p)
            if isinstance(p, (str, os.PathLike)) and os.fspath(p).startswith(self.root):
                if not self._first.wait(FIRST_S) or not self.open:
                    raise PermissionError(1, "macOS waits for Allow on the Mac")
                return


GATE: Gate | None = None


def start(root, log=print, on_open=None) -> None:
    global GATE
    if sys.platform == "darwin" and GATE is None:
        GATE = Gate(root, log, on_open).start()


def is_open() -> bool:
    return GATE is None or GATE.open
