"""The bridge's helpers (the voice servers and the camera helper): how each one starts, inside
its own sandbox, and who starts it. Standard library only: puffs_launch.py imports it outside
the bridge's sandbox.

Why a launcher starts them (audit fix 2, 18 Dec): macOS won't let a process that is already
inside a sandbox apply another one (`sandbox-exec` inside `sandbox-exec` fails with
"sandbox_apply: Operation not permitted"). So once the bridge runs inside bridge.sb it can't put
a helper inside voice.sb or camhelper.sb itself, and a helper started from inside the bridge
would only get the bridge's looser sandbox (the network open, the vault and ~/.config/puffs
readable). Instead the bridge asks puffs_launch.py, its unsandboxed parent, over one inherited
socket: "start kokoro / chatterbox / camhelper". The launcher builds the command itself from
this file (the bridge can't name a program, a profile or a folder, only one of the three
helpers and the chatterbox options, which are checked), and can only stop what it started.

Without the launcher (tests, `python puffs_bridge.py` by hand, other systems) popen() starts
the helper directly, as before.
"""
from __future__ import annotations

import array
import json
import os
import re
import socket
import subprocess
import sys
import threading
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
SPAWN_FD = "PUFFS_SPAWN_FD"   # set by puffs_launch.py in the sandboxed bridge's environment
CACHE_DIR = Path("~/.cache/puffs/cameras").expanduser()
SANDBOX_EXEC = "/usr/bin/sandbox-exec"
NAMES = ("kokoro", "chatterbox", "camhelper")


# ------------------------------------------------------------------ how each helper starts

def voice_argv(py: Path, script: Path, models: Path) -> list[str] | None:
    """How a voice server starts: always inside voice.sb on the Mac (owner, 18 Dec: sandbox the
    voices). The sandbox lets it read its own venv, its script, speaker_eq.py, the pinned weights
    and ~/.config/puffs/voices, answer on 127.0.0.1, and nothing else: no other files in the home
    folder, no writes there, no other programs, no internet. None = don't start it."""
    cmd = [str(py), "-I", str(script)]
    if sys.platform != "darwin":
        return cmd
    profile = script.with_name("voice.sb")
    if not (Path(SANDBOX_EXEC).is_file() and profile.is_file()):
        return None
    home, here = Path.home().resolve(), script.resolve().parent
    params = {"HOME": home, "CODE": here, "VENV": py.parent.parent.resolve(),
              "PYHOME": Path(os.path.realpath(py)).parent.parent, "SCRIPT": script.resolve(),
              "EQ": here / "speaker_eq.py", "MODELS": models.resolve(),
              "VOICES": Path("~/.config/puffs/voices").expanduser().resolve()}
    return [SANDBOX_EXEC, "-f", str(profile)] + \
        [a for k, v in params.items() for a in ("-D", f"{k}={v}")] + cmd


def camhelper_argv(python: Path, profile: Path, sandbox: bool) -> list[str]:
    """puffs_camhelper.py in its own Python, inside camhelper.sb on the Mac."""
    python = Path(python).expanduser()
    helper = HERE.joinpath("puffs_camhelper.py").resolve()
    cmd = [str(python), "-I", str(helper)]
    if not sandbox:
        return cmd
    home = Path.home().resolve()
    params = {"HOME": home, "VENV": python.parent.parent.resolve(),
              "PYHOME": Path(os.path.realpath(python)).parent.parent,
              "HELPER": helper, "MODELS": home / ".insightface", "MODELCACHE": home / ".insightface" / "cache",
              "FACES": Path("~/.config/puffs/faces").expanduser().resolve(), "CACHE": CACHE_DIR.resolve()}
    return [SANDBOX_EXEC, "-f", str(profile)] + \
        [a for k, v in params.items() for a in ("-D", f"{k}={v}")] + cmd


_EQ = re.compile(r"^[A-Za-z0-9_-]{1,32}$")


def chatterbox_extra(extra: list) -> list[str]:
    """The only options the bridge may hand Chatterbox: --port, --idle, --eq, --eq-gains."""
    if len(extra) % 2:
        raise ValueError("options come in pairs")
    out: list[str] = []
    for flag, val in zip(extra[::2], extra[1::2]):
        val = str(val)
        if flag == "--port":
            if not val.isdigit() or not 1024 <= int(val) <= 65535:
                raise ValueError("bad port")
        elif flag == "--idle":
            if not val.isdigit() or int(val) > 24 * 60:
                raise ValueError("bad idle minutes")
        elif flag == "--eq":
            if not _EQ.match(val):
                raise ValueError("bad eq name")
        elif flag == "--eq-gains":
            gains = json.loads(val)
            if not isinstance(gains, dict) or len(gains) > 32 or \
                    not all(isinstance(v, (int, float)) and _EQ.match(str(k)) for k, v in gains.items()):
                raise ValueError("bad eq gains")
        else:
            raise ValueError(f"option {flag!r} isn't allowed")
        out += [flag, val]
    return out


def helper_argv(name: str, extra: list | None = None, cfg: dict | None = None) -> list[str] | None:
    """The whole command for one helper, built here from fixed paths (not from the caller)."""
    extra = list(extra or [])
    if name == "kokoro":
        if extra:
            raise ValueError("kokoro takes no options")
        return voice_argv(HERE / ".venv-tts" / "bin" / "python", HERE / "kokoro_server.py",
                          Path("~/.cache/huggingface").expanduser())
    if name == "chatterbox":
        argv = voice_argv(HERE / ".venv-voice" / "bin" / "python", HERE / "chatterbox_server.py",
                          Path("~/Puffs/voice-models").expanduser())
        return None if argv is None else argv + chatterbox_extra(extra)
    if name == "camhelper":
        if extra:
            raise ValueError("the camera helper takes no options")
        cams = (cfg or {}).get("cameras") or {}
        python = cams.get("helper_python") or HERE / ".venv-faces" / "bin" / "python"
        profile = HERE / "camhelper.sb"
        if sys.platform == "darwin" and not (Path(SANDBOX_EXEC).is_file() and profile.is_file()):
            return None
        return camhelper_argv(Path(python), profile, sys.platform == "darwin")
    raise ValueError(f"no helper called {name!r}")


def helper_env() -> dict:
    return {**os.environ, "HF_HUB_OFFLINE": "1"}


# ------------------------------------------------------------------ starting one

class Remote:
    """A helper the launcher started for the bridge: enough of Popen for the bridge's use."""

    def __init__(self, link: "Link", pid: int, stdin=None, stdout=None):
        self.link, self.pid, self.stdin, self.stdout = link, pid, stdin, stdout
        self.returncode = None

    def poll(self):
        if self.returncode is None:
            rc = self.link.ask({"op": "poll", "pid": self.pid}).get("rc")
            self.returncode = rc
        return self.returncode

    def kill(self) -> None:
        self.link.ask({"op": "kill", "pid": self.pid})


class Link:
    """The bridge's end of the launcher socket (one request at a time)."""

    def __init__(self, fd: int):
        self.sock = socket.socket(fileno=fd)
        self.lock = threading.Lock()

    def ask(self, req: dict, fds: list[int] | None = None) -> dict:
        with self.lock:
            data = json.dumps(req).encode()
            if fds:
                socket.send_fds(self.sock, [data], fds)
            else:
                self.sock.send(data)
            out = json.loads(self.sock.recv(4096) or b'{"error": "the launcher is gone"}')
        if out.get("error"):
            raise OSError(f"launcher: {out['error']}")
        return out


_link: Link | None = None


def link() -> Link | None:
    """The launcher socket when the bridge runs inside bridge.sb, else None."""
    global _link
    if _link is None and os.environ.get(SPAWN_FD, "").isdigit():
        _link = Link(int(os.environ[SPAWN_FD]))
    return _link


def popen(name: str, extra: list | None = None, cfg: dict | None = None, pipes: bool = False):
    """Start one helper. pipes=True: stdin/stdout are text pipes (the camera helper's JSON lines),
    else both go to /dev/null. Returns a Popen (direct) or a Remote (through the launcher).
    Raises OSError if it can't start, ValueError for options that aren't allowed."""
    ln = link()
    if ln is None:
        argv = helper_argv(name, extra, cfg)
        if argv is None:
            raise OSError(f"{name}: no sandbox ({SANDBOX_EXEC} or the profile missing)")
        io = subprocess.PIPE if pipes else subprocess.DEVNULL
        return subprocess.Popen(argv, cwd=str(HERE), env=helper_env(), stdin=io, stdout=io,
                                stderr=subprocess.DEVNULL, text=True, bufsize=1 if pipes else -1)
    null = os.open(os.devnull, os.O_RDWR)
    fds, mine = [null], []
    try:
        if pipes:
            in_r, in_w = os.pipe()
            out_r, out_w = os.pipe()
            fds = [in_r, out_w, null]
            mine = [in_w, out_r]
        else:
            fds = [null, null, null]
        pid = ln.ask({"op": "start", "name": name, "args": list(extra or [])}, fds)["pid"]
    except BaseException:
        for fd in mine:
            os.close(fd)
        raise
    finally:
        for fd in set(fds):
            os.close(fd)
    if pipes:
        return Remote(ln, pid, open(mine[0], "w", buffering=1), open(mine[1], "r"))
    return Remote(ln, pid)


# ------------------------------------------------------------------ the daily jobs (26 Dec)

_jobs = None


def daily(name: str, timeout: float = 1900) -> str:
    """Run one daily job ("worktrees" or "backup", puffs_daily.py) and return its result line. From inside the
    bridge's sandbox the launcher runs it: the bridge sends only the name and a pipe, the answer comes down the pipe.
    Raises OSError / ValueError when it's refused (unknown, another one running, already ran in 23 h)."""
    ln = link()
    if ln is None:
        global _jobs
        import puffs_daily
        _jobs = _jobs or puffs_daily.Jobs()
        _jobs.claim(name)
        return _jobs.run(name)
    r, w = os.pipe()
    try:
        ln.ask({"op": "daily", "name": name}, [w])
    except BaseException:
        os.close(r)
        raise
    finally:
        os.close(w)
    with open(r, "rb") as f:   # the launcher closes its end when the job is done
        import select
        out, end = b"", time.monotonic() + timeout
        while time.monotonic() < end and select.select([f], [], [], max(0.0, end - time.monotonic()))[0]:
            chunk = os.read(f.fileno(), 4096)
            if not chunk:
                break
            out += chunk
    return out.decode("utf-8", "replace").strip()[:600] or "(no answer from the launcher)"


# ------------------------------------------------------------------ opening apps and links

def open_url(url: str) -> None:
    """`open <url>`; from inside the bridge's sandbox the launcher does it (only claude:// links)."""
    ln = link()
    if ln is None:
        subprocess.run(["open", url], check=True, timeout=10, capture_output=True)
    else:
        ln.ask({"op": "open", "what": "url", "url": url})


def open_contacts(app: Path, query: str, out: str) -> None:
    """Start Puffs Contacts, its answer going to `out` (a puffs-con-*.txt in the temp folder)."""
    ln = link()
    if ln is None:
        subprocess.run(["open", "-g", "-n", "-a", str(app), "--stdout", out, "--stderr", "/dev/null",
                        "--args", query], capture_output=True, timeout=5)
    else:
        ln.ask({"op": "open", "what": "contacts", "query": query, "out": out})


def open_calendar(app: Path, days: int, out: str) -> None:
    """Start Puffs Calendar, its answer going to `out` (a puffs-cal-*.txt in the temp folder)."""
    ln = link()
    if ln is None:
        subprocess.run(["open", "-g", "-n", "-a", str(app), "--stdout", out, "--stderr", "/dev/null",
                        "--args", str(days)], capture_output=True, timeout=5)
    else:
        ln.ask({"op": "open", "what": "calendar", "days": days, "out": out})


MAP_KEYS = {"name", "address", "lat", "lon", "home", "home_lat", "home_lon", "out", "sizes", "dark", "span_m"}


def maps_ask_ok(ask: str, out: str) -> bool:
    """Puffs Maps' one argument (puffs_maps.swift): a small JSON object with only its own keys, writing next to `out`."""
    try:
        a = json.loads(ask) if isinstance(ask, str) and len(ask) <= 4000 else None
    except ValueError:
        return False
    return isinstance(a, dict) and set(a) <= MAP_KEYS and a.get("out") == str(out)[:-4] and str(out).endswith(".txt")


def open_maps(app: Path, ask: str, out: str) -> None:
    """Start Puffs Maps (the place card's map), its answer going to `out` (a puffs-map-*.txt in the temp folder) and
    its pictures beside it. From inside the bridge's sandbox the launcher does it: there MapKit can't load its tiles."""
    if not maps_ask_ok(ask, out):
        raise ValueError("not a map ask")
    ln = link()
    if ln is None:
        subprocess.run(["open", "-g", "-n", "-a", str(app), "--stdout", out, "--stderr", "/dev/null",
                        "--args", ask], capture_output=True, timeout=5)
    else:
        ln.ask({"op": "open", "what": "maps", "ask": ask, "out": out})
