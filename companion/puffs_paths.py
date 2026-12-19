"""Where the bridge may touch your files, enforced in code (owner, 18 Dec 7:20 AM).

macOS can only grant the bridge all of Documents or none of it. The owner
grants it, on the condition that the code (not Claude's judgement) keeps the
bridge inside the folders it's meant to use. So, once at startup, the bridge
installs a Python audit hook: every open, listing, rename, delete or mkdir
anywhere in this process is checked, and anything inside a protected place
(Documents, Desktop, Downloads, iCloud Drive) that isn't one of the allowed
folders below is refused with PermissionError. Paths are resolved first, so
"..", symlinks, aliases and a different letter case can't step around it. It can't be switched off
once installed (audit hooks are permanent for the process).

Allowed: the Puffs vault folder only (~/Documents/Puffs; owner, 18 Dec 7:27
AM: "only ever access the puffs folder within documents"). actions_dir,
read_vaults and email_style_file work only when they're inside it; anything
pointing elsewhere in Documents is refused, and said so at startup.

Other programs the bridge starts (the voice servers, macOS `say`, Shortcuts,
ffmpeg): a path in a protected place can't be handed to them as an argument
or working folder, but what they do by themselves isn't covered, nor is the
optional "claude-code" brain, which has its own permissions. The default
"api" brain's tools all run in this process.
"""
from __future__ import annotations

import os
import sys
import unicodedata
from pathlib import Path

PROTECTED = ("~/Documents", "~/Desktop", "~/Downloads", "~/Library/Mobile Documents",
             # audit, 18 Dec: other places a helper for notes has no business in
             "~/Library/CloudStorage", "~/Library/Mail", "~/Library/Messages", "~/.ssh")

# audit events that name a path: event -> which arguments are paths
EVENTS = {
    "open": (0,), "os.listdir": (0,), "os.scandir": (0,), "os.remove": (0,), "os.rmdir": (0,),
    "os.mkdir": (0,), "os.rename": (0, 1), "os.replace": (0, 1), "os.symlink": (0, 1), "os.link": (0, 1),
    "os.chmod": (0,), "os.chown": (0,), "os.truncate": (0,), "os.utime": (0,), "os.chdir": (0,),
    "shutil.copyfile": (0, 1), "shutil.copytree": (0, 1), "shutil.move": (0, 1), "shutil.rmtree": (0,),
    "os.listxattr": (0,), "os.getxattr": (0,), "os.setxattr": (0,), "os.removexattr": (0,),
}


def _real(p) -> str:
    """The path with links and ".." resolved, then letter case and accent form folded: the Mac's
    disk treats ~/documents and ~/Documents as one folder, so the lock must too (audit, 18 Dec:
    a lowercase path walked past it)."""
    real = os.path.realpath(os.path.expanduser(os.fsdecode(p)))
    return unicodedata.normalize("NFC", real).casefold()


def _under(path: str, root: str) -> bool:
    return path == root or path.startswith(root.rstrip(os.sep) + os.sep)


def allowed_paths(cfg: dict) -> tuple[list[str], list[str]]:
    """(allowed folders, allowed single files): the Puffs vault, nothing else."""
    root = Path(cfg.get("vault") or "~/Documents/Puffs").expanduser() / (cfg.get("folder") or "")
    return [_real(root)], []


def outside(cfg: dict, protected=PROTECTED) -> list[str]:
    """Configured paths the lock will refuse (they point outside the Puffs folder)."""
    dirs, _ = allowed_paths(cfg)
    g = Guard(dirs, [], protected)
    wanted = [cfg.get("actions_dir") or "", (cfg.get("email_style_file") or "").strip()]
    wanted += [v.get("path", "") for v in cfg.get("read_vaults") or [] if isinstance(v, dict)]
    return [w for w in wanted if w and Path(w).expanduser().is_absolute() and not g.allows(Path(w).expanduser())]


class Guard:
    def __init__(self, dirs: list[str], files: list[str], protected=PROTECTED):
        self.dirs, self.files = [_real(d) for d in dirs], {_real(f) for f in files}   # compared resolved, like the paths
        self.protected = [_real(p) for p in protected]

    def allows(self, path) -> bool:
        if isinstance(path, int):   # an already open file descriptor: its path was checked when opened
            return True
        try:
            real = _real(path)
        except (TypeError, ValueError):
            return True   # not a path (e.g. a pipe name or None)
        if not any(_under(real, p) for p in self.protected):
            return True
        if real in self.files or any(_under(real, d) for d in self.dirs):
            return True
        # the parents of an allowed folder may be looked up on the way (stat, not listed or opened)
        return False

    def hook(self, event: str, args) -> None:
        if event == "subprocess.Popen":
            # another program handed a path in a protected place (audit, 18 Dec): refused like an open.
            # Only whole arguments that are paths; a shell line (one string) isn't taken apart.
            argv = args[1] if len(args) > 1 and isinstance(args[1], (list, tuple)) else []
            for a in list(argv)[1:] + ([args[2]] if len(args) > 2 and args[2] else []):
                if isinstance(a, (str, bytes, os.PathLike)) and os.fsdecode(a)[:1] in ("/", "~") \
                        and not self.allows(a):
                    raise PermissionError(f"Puffs may not hand {os.fsdecode(a)} to another program: it's "
                                          "outside the folders it's allowed (see companion/puffs_paths.py)")
            return
        idx = EVENTS.get(event)
        if not idx:
            return
        for i in idx:
            if i < len(args) and args[i] is not None and not self.allows(args[i]):
                raise PermissionError(f"Puffs may not use {os.fsdecode(args[i])}: it's outside the folders "
                                      "it's allowed (see companion/puffs_paths.py)")


def install(cfg: dict, log=print) -> Guard:
    """Once, at startup, before any tool runs."""
    dirs, files = allowed_paths(cfg)
    g = Guard(dirs, files)
    sys.addaudithook(g.hook)
    home = os.path.expanduser("~")
    shown = [p.replace(home, "~", 1) for p in dirs + files]
    log("files: only " + ", ".join(shown) + " inside Documents/Desktop/Downloads/iCloud (enforced)")
    for w in outside(cfg):
        log(f"files: {w} is outside the Puffs folder, so the bridge can't use it")
    if cfg.get("brain") == "claude-code":
        log("files: the claude-code brain runs as its own program; this limit doesn't cover it")
    return g
