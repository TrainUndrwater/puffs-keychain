#!/bin/zsh
# Restarts the Puffs bridge, and nothing else.
#
# Stops only a process of yours whose command is exactly "... puffs_bridge.py"
# (no arguments, so a --test bridge is left alone) running from this repo's
# companion folder, then starts the bridge again the same way, detached, and
# waits for "bridge listening" in ~/Library/Logs/puffs-bridge.log.
#
# Takes no arguments on purpose: it is the one command a Claude Code allow rule
# names, so it must not be steerable. Prints no config or secrets.
set -u
if (( $# )); then echo "restart_bridge.sh takes no arguments" >&2; exit 2; fi

COMPANION="${0:A:h:h}/companion"
PY="$COMPANION/.venv/bin/python"
LOG="$HOME/Library/Logs/puffs-bridge.log"
[[ -x "$PY" && -f "$COMPANION/puffs_bridge.py" ]] || { echo "bridge files not found in $COMPANION" >&2; exit 1; }

pids=()
for pid in $(pgrep -U "$UID" -f 'puffs_bridge\.py$'); do
  cwd=$(lsof -a -p "$pid" -d cwd -Fn 2>/dev/null | sed -n 's/^n//p')
  [[ "$cwd" == "$COMPANION" ]] && pids+=$pid
done

if (( ${#pids} )); then
  echo "stopping bridge (pid ${pids[*]})"
  kill -TERM "${pids[@]}" 2>/dev/null
  for i in {1..20}; do
    alive=0; for p in "${pids[@]}"; do kill -0 "$p" 2>/dev/null && alive=1; done
    (( alive )) || break; sleep 0.5
  done
  for p in "${pids[@]}"; do kill -0 "$p" 2>/dev/null && kill -KILL "$p"; done
else
  echo "no bridge was running"
fi

before=$(wc -l < "$LOG" 2>/dev/null || echo 0)
cd "$COMPANION" || exit 1
nohup "$PY" puffs_bridge.py >/dev/null 2>&1 </dev/null &!

for i in {1..60}; do
  if tail -n +$((before + 1)) "$LOG" 2>/dev/null | grep -q "bridge listening"; then
    echo "bridge restarted: $(tail -n +$((before + 1)) "$LOG" | grep 'bridge listening' | tail -1)"
    exit 0
  fi
  sleep 0.5
done
echo "bridge started but hasn't said it's listening after 30 s; see $LOG" >&2
exit 1
