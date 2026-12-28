"""Starts the bridge inside bridge.sb (audit fix 2, 18 Dec), and starts its helpers for it.

PuffsBar runs `python -I puffs_launch.py` in place of `python puffs_bridge.py`. This process is
small, standard library only, and stays outside the sandbox: it

  1. builds bridge.sb's params (folders the bridge may use) from config.json, which the
     sandboxed bridge can read but not change, and starts the bridge under /usr/bin/sandbox-exec;
  2. answers the bridge on one inherited socket: "start kokoro / chatterbox / camhelper" (inside
     voice.sb / camhelper.sb; macOS can't nest sandboxes, see puffs_helpers.py), "is it still
     running", "stop it", and opens Puffs Calendar or a claude:// link (Launch Services is shut
     to the bridge: an app opened that way would run outside its sandbox), and renews the
     ChatGPT sign-in (the bridge can't write the Keychain): one fixed command, no arguments,
     whose answer goes straight to the bridge's pipe and is never seen or logged here; and runs
     the two daily jobs (26 Dec, puffs_daily.py): the bridge names one, nothing else;
  3. passes TERM/INT/HUP on to the bridge and exits with the bridge's exit code.

"bridge_sandbox": false in config.json, or a missing bridge.sb or sandbox-exec, starts the
bridge the old way (unsandboxed, helpers started by the bridge), with a log line saying so.
"""
from __future__ import annotations

import datetime as dt
import json
import os
import re
import signal
import socket
import subprocess
import sys
import tempfile
import threading
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import puffs_daily  # noqa: E402  (standard library only)
import puffs_helpers  # noqa: E402  (standard library only)

PROFILE = HERE / "bridge.sb"
CONFIG = Path("~/.config/puffs/config.json").expanduser()
LOG_FILE = Path("~/Library/Logs/puffs-bridge.log").expanduser()
CAL_APP = HERE / "calendar" / "bin" / "Puffs Calendar.app"
CONTACTS_APP = HERE / "contacts" / "bin" / "Puffs Contacts.app"
MAPS_APP = HERE / "maps" / "bin" / "Puffs Maps.app"   # the place card's map (puffs_place.py)


def log(msg: str) -> None:
    line = f"[{dt.datetime.now():%Y-%m-%d %H:%M:%S}] launch: {msg}"
    print(line, flush=True)
    try:
        with open(LOG_FILE, "a", encoding="utf-8") as f:
            f.write(line + "\n")
    except OSError:
        pass


def load_config(path: Path = CONFIG) -> dict:
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return {}


def _real(p) -> Path:
    return Path(os.path.realpath(Path(p).expanduser()))


def params(cfg: dict, python: str | None = None) -> dict[str, Path]:
    """bridge.sb's params: every folder resolved (the sandbox sees real paths)."""
    python = python or sys.executable
    home = _real("~")
    vault = cfg.get("vault") or "~/Documents/Puffs"
    venv = _real(Path(python).parent.parent)
    if not (venv / "pyvenv.cfg").is_file():   # never a folder that isn't a venv (it could be the home folder)
        venv = _real(HERE / ".venv")
    out = {
        "HOME": home,
        "CODE": HERE,
        "BUILD": HERE.parent / "BUILD",
        "VENV": venv,
        "VENV_FACES": _real(HERE / ".venv-faces"),
        "VENV_TTS": _real(HERE / ".venv-tts"),
        "VENV_VOICE": _real(HERE / ".venv-voice"),
        "CONFIG": _real(CONFIG.parent),
        "VAULT": _real(vault),
        "AUDIO": _real(cfg.get("audio_dir") or "~/Puffs/audio"),
        "MODELS": _real(Path(cfg.get("model") or "~/Puffs/models/x").expanduser().parent),
        "CACHE": _real("~/.cache/puffs"),
        "ANTHROPIC": _real("~/.config/anthropic"),   # the Claude sign-in (ant auth login), 18 Dec
        "FACEMODELS": _real("~/.insightface/models"),
        "KEYCHAINS": _real("~/Library/Keychains"),
        "LOGPREFIX": Path(str(_real("~/Library/Logs")) + "/puffs-"),
    }
    for k, v in out.items():   # a setting that names the home folder itself (or above it) opens nothing
        if k != "HOME" and (v == home or home.is_relative_to(v)):
            log(f"{k} = {v} would open the whole home folder: left out of the sandbox")
            out[k] = Path("/nonexistent-puffs") / k
    return out


def sandbox_reason(cfg: dict) -> str:
    """Why the bridge runs without its sandbox ('' = it runs inside it)."""
    if cfg.get("bridge_sandbox", True) is False:
        return '"bridge_sandbox": false in config.json'
    if sys.platform != "darwin":
        return "not a Mac"
    if not Path(puffs_helpers.SANDBOX_EXEC).is_file():
        return f"{puffs_helpers.SANDBOX_EXEC} is missing"
    if not PROFILE.is_file():
        return f"{PROFILE.name} is missing"
    return ""


def bridge_argv(cfg: dict, args: list[str], python: str | None = None) -> list[str]:
    python = python or sys.executable
    sb = [puffs_helpers.SANDBOX_EXEC, "-f", str(PROFILE)] + \
        [a for k, v in params(cfg, python).items() for a in ("-D", f"{k}={v}")]
    return sb + [python, "puffs_bridge.py"] + list(args)


# ------------------------------------------------------------------ the bridge's requests

class Server:
    def __init__(self, sock: socket.socket, cfg: dict):
        self.sock, self.cfg = sock, cfg
        self.children: dict[int, subprocess.Popen] = {}
        self.renewing: subprocess.Popen | None = None
        self.jobs = puffs_daily.Jobs()

    def serve(self) -> None:
        while True:
            try:
                data, fds, _, _ = socket.recv_fds(self.sock, 8192, 3)
            except OSError:
                return
            if not data:
                return
            try:
                out = self.handle(json.loads(data), fds)
            except Exception as e:   # anything wrong in a request is the bridge's answer, never a crash
                out = {"error": str(e)[:300]}
            finally:
                for fd in fds:
                    try:
                        os.close(fd)
                    except OSError:
                        pass
            try:
                self.sock.send(json.dumps(out).encode())
            except OSError:
                return

    def handle(self, req: dict, fds: list[int]) -> dict:
        op = req.get("op")
        for pid, p in list(self.children.items()):   # reap finished helpers
            if p.poll() is not None and op not in ("poll",):
                self.children.pop(pid, None)
        if op == "start":
            name = req.get("name")
            if name not in puffs_helpers.NAMES:
                raise ValueError(f"no helper called {name!r}")
            if len(fds) != 3:
                raise ValueError("start needs stdin, stdout and stderr")
            argv = puffs_helpers.helper_argv(name, [str(a) for a in req.get("args") or []], self.cfg)
            if argv is None:
                raise OSError(f"{name}: no sandbox for it, not started")
            p = subprocess.Popen(argv, cwd=str(HERE), env=puffs_helpers.helper_env(),
                                 stdin=fds[0], stdout=fds[1], stderr=fds[2])
            self.children[p.pid] = p
            log(f"started {name} (pid {p.pid}) in its own sandbox")
            return {"pid": p.pid}
        if op in ("poll", "kill"):
            p = self.children.get(req.get("pid"))
            if p is None:
                return {"rc": -1}   # not one of ours, or already reaped
            if op == "kill":
                p.kill()
                return {"ok": True}
            rc = p.poll()
            if rc is not None:
                self.children.pop(p.pid, None)
            return {"rc": rc}
        if op == "open":
            return self.open(req)
        if op == "chatgpt_token":
            if len(fds) != 1:
                raise ValueError("chatgpt_token needs one pipe")
            if self.renewing is not None:
                try:
                    self.renewing.wait(timeout=0.3)   # it has answered and is just closing
                except subprocess.TimeoutExpired:
                    raise OSError("the ChatGPT sign-in is already being renewed") from None
            # its own session: stopping the bridge never stops a renewal before it is saved
            self.renewing = subprocess.Popen(self.TOKEN_ARGV, cwd=str(HERE), env=puffs_helpers.helper_env(),
                                             stdin=subprocess.DEVNULL, stdout=fds[0], stderr=subprocess.DEVNULL,
                                             start_new_session=True)
            log("renewing the ChatGPT sign-in")
            return {"ok": True}
        if op == "daily":   # only a name: the commands, the repo and the once-a-day stamps are all fixed here
            if len(fds) != 1:
                raise ValueError("daily needs one pipe")
            name = req.get("name")
            self.jobs.claim(name if isinstance(name, str) else "")
            w = os.dup(fds[0])   # serve() closes the request's fds; the answer goes down this copy when it's done

            def job():
                try:
                    line = self.jobs.run(name)
                    log(f"daily {name} done")
                    os.write(w, line.encode()[:1000])
                except OSError:
                    pass
                finally:
                    os.close(w)
            threading.Thread(target=job, daemon=True, name=f"daily-{name}").start()
            return {"ok": True}
        raise ValueError(f"unknown request {op!r}")

    TOKEN_ARGV = [sys.executable, "-I", str(HERE / "puffs_chatgpt_auth.py"), "token-for-bridge"]
    CLAUDE_URL = re.compile(r"^claude://claude\.ai/new\?q=[A-Za-z0-9%._~-]{0,12000}$")
    CAL_OUT = re.compile(r"^puffs-cal-[A-Za-z0-9_]{1,40}\.txt$")
    CON_OUT = re.compile(r"^puffs-con-[A-Za-z0-9_]{1,40}\.txt$")
    MAP_OUT = re.compile(r"^puffs-map-[A-Za-z0-9_]{1,40}\.txt$")

    def open(self, req: dict) -> dict:
        what = req.get("what")
        if what == "url":
            url = str(req.get("url") or "")
            if not self.CLAUDE_URL.match(url):
                raise ValueError("only a claude://claude.ai/new?q= link may be opened")
            subprocess.run(["/usr/bin/open", url], check=True, timeout=10, capture_output=True)
            return {"ok": True}
        if what == "calendar":
            days = int(req.get("days") or 1)
            out = Path(str(req.get("out") or ""))
            tmp = Path(os.path.realpath(tempfile.gettempdir()))
            real = Path(os.path.realpath(out))
            if not (real.parent == tmp and self.CAL_OUT.match(real.name) and real.is_file() and not out.is_symlink()):
                raise ValueError("the calendar's answer file must be a puffs-cal-*.txt the bridge made in the temp folder")
            if not CAL_APP.exists():
                raise OSError("Puffs Calendar isn't built")
            subprocess.run(["/usr/bin/open", "-g", "-n", "-a", str(CAL_APP), "--stdout", str(real),
                            "--stderr", "/dev/null", "--args", str(max(1, min(days, 31)))],
                           capture_output=True, timeout=5)
            return {"ok": True}
        if what == "contacts":
            query = str(req.get("query") or "")
            out = Path(str(req.get("out") or ""))
            tmp = Path(os.path.realpath(tempfile.gettempdir()))
            real = Path(os.path.realpath(out))
            if not (real.parent == tmp and self.CON_OUT.match(real.name) and real.is_file() and not out.is_symlink()):
                raise ValueError("the contacts' answer file must be a puffs-con-*.txt the bridge made in the temp folder")
            if not query.strip() or len(query) > 100 or not query.isprintable() or query.startswith("-"):
                raise ValueError("a name to look up, in plain words")
            if not CONTACTS_APP.exists():
                raise OSError("Puffs Contacts isn't built")
            subprocess.run(["/usr/bin/open", "-g", "-n", "-a", str(CONTACTS_APP), "--stdout", str(real),
                            "--stderr", "/dev/null", "--args", query], capture_output=True, timeout=5)
            return {"ok": True}
        if what == "maps":   # the place card's map: MapKit can't load its tiles inside the bridge's sandbox
            ask = str(req.get("ask") or "")
            out = Path(str(req.get("out") or ""))
            tmp = Path(os.path.realpath(tempfile.gettempdir()))
            real = Path(os.path.realpath(out))
            if not (real.parent == tmp and self.MAP_OUT.match(real.name) and real.is_file() and not out.is_symlink()):
                raise ValueError("the map's answer file must be a puffs-map-*.txt the bridge made in the temp folder")
            if not puffs_helpers.maps_ask_ok(ask, str(real)):
                raise ValueError("not a map ask")
            if not MAPS_APP.exists():
                raise OSError("Puffs Maps isn't built")
            subprocess.run(["/usr/bin/open", "-g", "-n", "-a", str(MAPS_APP), "--stdout", str(real),
                            "--stderr", "/dev/null", "--args", ask], capture_output=True, timeout=5)
            return {"ok": True}
        raise ValueError(f"can't open {what!r}")


def main(argv: list[str] | None = None) -> int:
    global LOG_FILE
    args = list(sys.argv[1:] if argv is None else argv)
    if "--test" in args:   # the test bridge keeps its own log
        LOG_FILE = LOG_FILE.with_name("puffs-bridge-test.log")
    cfg = load_config()
    why = sandbox_reason(cfg)
    if why:
        log(f"the bridge runs WITHOUT its sandbox ({why}); helpers keep theirs")
        os.chdir(HERE)
        os.execv(sys.executable, [sys.executable, "puffs_bridge.py"] + args)
    mine, theirs = socket.socketpair(socket.AF_UNIX, socket.SOCK_DGRAM)
    env = {**os.environ, puffs_helpers.SPAWN_FD: str(theirs.fileno()), "PYTHONDONTWRITEBYTECODE": "1"}
    proc = subprocess.Popen(bridge_argv(cfg, args), cwd=str(HERE), env=env, pass_fds=[theirs.fileno()])
    theirs.close()
    log(f"bridge started inside {PROFILE.name} (pid {proc.pid}); its helpers start here, in their own sandboxes")
    for sig in (signal.SIGTERM, signal.SIGINT, signal.SIGHUP):
        signal.signal(sig, lambda s, _f: proc.send_signal(s))
    threading.Thread(target=Server(mine, cfg).serve, daemon=True).start()
    while True:
        try:
            rc = proc.wait()
            break
        except InterruptedError:
            continue
    log(f"bridge exited ({rc})")
    return rc if rc >= 0 else 128 - rc


if __name__ == "__main__":
    sys.exit(main())
