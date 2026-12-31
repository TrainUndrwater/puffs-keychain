#!/usr/bin/env python3
"""
Stop secrets and personal details from reaching git.

    python3 tools/check_secrets.py            # scan staged changes (pre-commit)
    python3 tools/check_secrets.py --push     # scan commits about to be pushed
    python3 tools/check_secrets.py --all      # scan every commit in history

Install the hooks once per clone:   git config core.hooksPath .githooks

It looks for API keys, Wi-Fi passwords and tokens that are not the example
placeholders, private keys, personal email addresses, Mac home folder paths,
and files that should never be committed (secrets.cfg, sdkconfig, recordings).
If gitleaks is installed, it runs that too. To allow a line on purpose, add
the comment  puffs-allow-secret  to it.
"""
from __future__ import annotations

import re
from pathlib import Path
import shutil
import subprocess
import sys

PLACEHOLDERS = {
    "", "your-2.4GHz-wifi-name", "your-wifi-password", "change-me",
    "http://your-mac-name.local:8765", "http://my-mac.local:8765", "puffs",
}

PATTERNS = [
    ("Anthropic API key", re.compile(r"sk-ant-[A-Za-z0-9_\-]{10,}")),
    ("OpenAI-style key", re.compile(r"\bsk-[A-Za-z0-9]{32,}")),
    ("GitHub token", re.compile(r"\b(ghp|gho|ghu|ghs|ghr)_[A-Za-z0-9]{30,}|github_pat_[A-Za-z0-9_]{40,}")),
    ("AWS key", re.compile(r"\bAKIA[0-9A-Z]{16}\b")),
    ("Google OAuth client secret", re.compile(r"\bGOCSPX-[A-Za-z0-9_\-]{10,}")),
    ("Google access token", re.compile(r"\bya29\.[A-Za-z0-9_\-]{20,}")),
    ("Google refresh token", re.compile(r"\b1//0[A-Za-z0-9_\-]{30,}")),
    ("Slack token", re.compile(r"\bxox[abprs]-[A-Za-z0-9-]{10,}")),
    ("Mapbox token", re.compile(r"\b[ps]k\.[A-Za-z0-9_\-]{20,}\.[A-Za-z0-9_\-]{10,}")),
    ("private key", re.compile(r"-----BEGIN [A-Z ]*PRIVATE KEY-----")),
    ("API key assignment", re.compile(r"(?i)(anthropic_api_key|api[_-]?key|secret|password|token|x-puffs-token)\s*[=:]\s*['\"]?([A-Za-z0-9_\-]{16,})")),
    ("Mac home folder", re.compile(r"/Users/(?!Shared\b|you\b|me\b|<)[A-Za-z0-9._-]+")),
    ("email address", re.compile(r"[A-Za-z0-9._%+-]+@(?!anthropic\.com|example\.(com|org)|users\.noreply\.github\.com)[A-Za-z0-9.-]+\.[A-Za-z]{2,}")),
]


def is_placeholder(v: str) -> bool:
    v = v.strip()
    return (v in PLACEHOLDERS or "<" in v or v.lower().startswith(("your", "paste", "my-"))
            or "example" in v or "change-me" in v
            or re.fullmatch(r"\{[A-Za-z_][A-Za-z0-9_]*\}", v) is not None)   # a template field like {token}


# CONFIG_PUFFS_* values that must stay placeholders in tracked files
CONFIG_SECRET = re.compile(r'CONFIG_PUFFS_(WIFI2?_SSID|WIFI2?_PASSWORD|SYNC_TOKEN|AWAY_KEY|BRIDGE_URL(?:_AWAY)?)\s*=\s*"([^"]*)"')
JSON_TOKEN = re.compile(r'"token"\s*:\s*"([^"]*)"')

BLOCKED_FILES = [
    (re.compile(r"(^|/)secrets\.cfg$"), "Wi-Fi and token file"),
    (re.compile(r"(^|/)sdkconfig(\.old)?$"), "generated config (contains your Wi-Fi password)"),
    (re.compile(r"(^|/)\.env(\..+)?$"), "environment file"),
    (re.compile(r"(^|/)config\.json$"), "companion config (contains your token)"),
    (re.compile(r"(^|/)(gmail-[^/]*|client_secret[^/]*)\.json$"), "Gmail sign-in or OAuth client file"),
    (re.compile(r"\.(wav|wav\.part|m4a|mp3)$"), "audio recording"),
    (re.compile(r"\.(pem|key|p12)$"), "key file"),
    (re.compile(r"(^|/)firmware/build/"), "build output (contains your secrets)"),
]
# third-party code we vendor as-is; it has author emails in headers
SKIP_CONTENT = re.compile(r"^firmware/components/XPowersLib/")
ALLOW = "puffs-allow-secret"


def git(*args: str) -> str:
    return subprocess.run(["git", *args], capture_output=True, text=True, errors="replace", check=True).stdout   # binary diffs (pictures) are not UTF-8


def scan_diff(diff: str, label: str) -> list[str]:
    problems, path = [], ""
    for line in diff.splitlines():
        if line.startswith("+++ "):
            path = line[6:] if line.startswith("+++ b/") else ""
            for rx, why in BLOCKED_FILES:
                if path and rx.search(path) and not path.endswith(".example"):
                    problems.append(f"{label}{path}: {why} should never be committed")
            continue
        if not line.startswith("+") or line.startswith("+++") or not path:
            continue
        if SKIP_CONTENT.search(path) or ALLOW in line:
            continue
        text = line[1:]
        for name, rx in PATTERNS:
            m = rx.search(text)
            if m and not (name == "API key assignment" and is_placeholder(m.group(2))):
                problems.append(f"{label}{path}: possible {name} (line not shown, so a real secret isn't echoed)")
        for m in CONFIG_SECRET.finditer(text):
            if not is_placeholder(m.group(2)):
                problems.append(f"{label}{path}: real CONFIG_PUFFS_{m.group(1)} value; keep it in config/secrets.cfg")
        for m in JSON_TOKEN.finditer(text):
            if len(m.group(1)) >= 8 and " " not in m.group(1) and not is_placeholder(m.group(1)):
                problems.append(f"{label}{path}: real token in JSON; keep it in ~/.config/puffs/config.json")
    return problems


def commits_to_push() -> list[str]:
    # pre-push gets "<local ref> <local sha> <remote ref> <remote sha>" lines on stdin
    shas = []
    for line in sys.stdin.read().splitlines():
        parts = line.split()
        if len(parts) != 4 or set(parts[1]) == {"0"}:
            continue
        rng = parts[1] if set(parts[3]) == {"0"} else f"{parts[3]}..{parts[1]}"
        shas += git("rev-list", rng, "--not", "--remotes").split()
    return shas


PRIVATE_WORDS = Path("~/.config/puffs/private-words.txt").expanduser()   # one word or phrase a line, never in git


def private_words() -> list[str]:
    """Words swept from the public history (places, names): kept on the Mac only, checked like secrets."""
    try:
        return [w.strip().lower() for w in PRIVATE_WORDS.read_text().splitlines() if w.strip() and not w.startswith("#")]
    except OSError:
        return []


def private_word_problems(text: str, where: str) -> list[str]:
    words = private_words()
    out = []
    for line in text.splitlines():
        if line.startswith("+") and not line.startswith("+++"):
            low = line.lower()
            out += [f"{where}a private word (from {PRIVATE_WORDS.name}) in an added line" for w in words
                    if re.search(r"\b" + re.escape(w) + r"\b", low)]
    return out[:1]


def is_private_avatar(path: str) -> bool:
    """Face art stays on the Mac: the folder's own .gitignore is the only file of it in git."""
    return path.startswith("avatar/") and path != "avatar/.gitignore"


def main(argv: list[str]) -> int:
    problems: list[str] = []
    if "--all" in argv or "--push" in argv:
        shas = git("rev-list", "--all").split() if "--all" in argv else commits_to_push()
        for sha in shas:
            problems += scan_diff(git("show", "--format=", "--unified=0", sha), f"{sha[:8]} ")
            problems += private_word_problems(git("show", "--format=", "--unified=0", sha), f"{sha[:8]} ")
            msg = git("show", "-s", "--format=%B", sha).lower()
            if any(re.search(r"\b" + re.escape(w) + r"\b", msg) for w in private_words()):
                problems.append(f"{sha[:8]} a private word in the commit message")
            author = git("show", "-s", "--format=%ae %ce", sha)
            for name, rx in PATTERNS:
                if name == "email address" and rx.search(author):
                    problems.append(f"{sha[:8]} author/committer email would be public: {author.strip()}")
    else:
        problems += scan_diff(git("diff", "--cached", "--unified=0"), "")
        problems += private_word_problems(git("diff", "--cached", "--unified=0"), "")

    # face art never goes into git: anything in avatar/, tracked or staged
    for path in git("ls-files", "--cached", "--", "avatar").splitlines():
        if is_private_avatar(path):
            problems.append(f"face art would be in git: {path}")

    if shutil.which("gitleaks"):
        mode = ["protect", "--staged"] if not ({"--all", "--push"} & set(argv)) else ["detect"]
        if subprocess.run(["gitleaks", *mode, "--no-banner", "--redact"]).returncode != 0:
            problems.append("gitleaks found something (see above)")

    if problems:
        print("Blocked: this looks like secret or personal information.\n", file=sys.stderr)
        for p in dict.fromkeys(problems):
            print("  " + p, file=sys.stderr)
        print(f"\nRemove it, or add the comment '{ALLOW}' to a line that is safe.", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
