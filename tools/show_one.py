#!/usr/bin/env python3
"""Send one /api/show command to the keychain, for tear_pass.sh. The exit code says how it went:
0 taken, 5 refused (400: unknown screen, nothing to show), 3 the owner is using Puffs, 6 an alert just came up
(alert_guard.py: nothing was sent), 4 no answer or any other failure (Python's own exit 1, a crash here, counts as a failure too: tear_pass.sh stops at it).
The token comes from the companion config; never printed.
Usage: tools/show_one.py "<command>" [--host puffs.local]"""
import http.client, json, os, sys, urllib.error, urllib.request
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))


def code_for(status):
    return 0 if status == 200 else 3 if status in (401, 403) else 5 if status == 400 else 4


def main(argv):
    import puffs_sign
    import puffs_host  # noqa: E402  (the saved address first)
    host = None
    if "--host" in argv:
        i = argv.index("--host")
        host = argv[i + 1]
        del argv[i:i + 2]
    if len(argv) != 2:
        print(__doc__)
        return 2
    import alert_guard
    why = alert_guard.hold()
    if why:
        print(why, file=sys.stderr)
        return 6
    host = host or puffs_host.keychain_host()
    cfg = json.loads(Path("~/.config/puffs/config.json").expanduser().read_text())
    token = os.environ.get("PUFFS_TOKEN") or cfg.get("token", "")
    req = puffs_sign.request(f"http://{host}/api/show", token, argv[1].encode(), "POST")
    try:
        with urllib.request.urlopen(req, timeout=10) as r:
            return code_for(r.status)
    except urllib.error.HTTPError as e:
        return code_for(e.code)
    except (OSError, http.client.HTTPException):
        return 4


if __name__ == "__main__":
    sys.exit(main(sys.argv))
