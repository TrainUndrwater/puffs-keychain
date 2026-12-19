#!/bin/zsh
# The Puffs bridge as a background service of yours (a LaunchAgent, no sudo):
# it starts when you log in, comes back if it stops, keeps the Mac from idle
# sleep while it runs (caffeinate -i -s: on power only; the lid still sleeps
# it), and runs at normal priority, not App Nap's (ProcessType Interactive).
#
#   tools/bridge.sh install    switch over: stops a bridge started by hand, then runs it as a service
#   tools/bridge.sh status     running? since when, and is it answering
#   tools/bridge.sh restart    after a code or config change
#   tools/bridge.sh stop|start
#   tools/bridge.sh logs       follow ~/Library/Logs/puffs-bridge.log
#   tools/bridge.sh uninstall  back to starting it by hand
#
# The voice servers (Kokoro, Chatterbox) are started by the bridge itself and
# keep running between restarts. Prints no config or secrets.
#
# Since 18 Dec the Puffs menu bar app (mac/build.sh) can run the bridge instead:
# it disables this LaunchAgent on first open. install turns it back on (quit
# the app and remove it from Login Items first, or it takes over again).
set -u
LABEL="is.puffs.bridge"
COMPANION="${0:A:h:h}/companion"
PY="$COMPANION/.venv/bin/python"
PLIST="$HOME/Library/LaunchAgents/$LABEL.plist"
LOG="$HOME/Library/Logs/puffs-bridge.log"
ERR="$HOME/Library/Logs/puffs-bridge.err.log"
DOMAIN="gui/$UID"

# Started through osascript (owner, 11 Dec 8:59): macOS never applies the Local
# Network switch to a LaunchAgent's own Python, so the bridge couldn't reach the
# speakers or the keychain ("No route to host"). A child of osascript isn't checked.
# exec keeps one process chain, so launchd's KeepAlive and stop still work.
plist() {
  cat <<P
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>Label</key><string>$LABEL</string>
  <key>ProgramArguments</key>
  <array>
    <string>/usr/bin/osascript</string><string>-e</string>
    <string>do shell script "cd '$COMPANION' &amp;&amp; exec /usr/bin/caffeinate -i -s '$PY' puffs_bridge.py &gt;&gt; '$ERR' 2&gt;&amp;1"</string>
  </array>
  <key>WorkingDirectory</key><string>$COMPANION</string>
  <key>EnvironmentVariables</key>
  <dict><key>PATH</key><string>/opt/homebrew/bin:/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin</string></dict>
  <key>RunAtLoad</key><true/>
  <key>KeepAlive</key><dict><key>SuccessfulExit</key><false/></dict>
  <key>ThrottleInterval</key><integer>10</integer>
  <key>ProcessType</key><string>Interactive</string>
  <key>StandardOutPath</key><string>$ERR</string>
  <key>StandardErrorPath</key><string>$ERR</string>
</dict>
</plist>
P
}

health() { curl -s -m 3 http://127.0.0.1:8765/health 2>/dev/null; }

wait_up() {
  for i in {1..60}; do
    h=$(health); [[ -n "$h" ]] && { echo "bridge is up: $h"; return 0; }
    sleep 0.5
  done
  echo "bridge hasn't answered after 30 s; see $LOG and $ERR" >&2; return 1
}

stop_manual() {   # a bridge started by hand (not by launchd) from this repo
  for pid in $(pgrep -U "$UID" -f 'puffs_bridge\.py$'); do
    [[ "$(ps -o ppid= -p $pid | tr -d ' ')" == 1 ]] && launchctl print "$DOMAIN/$LABEL" >/dev/null 2>&1 && continue
    cwd=$(lsof -a -p "$pid" -d cwd -Fn 2>/dev/null | sed -n 's/^n//p')
    [[ "$cwd" == "$COMPANION" ]] || continue
    echo "stopping the bridge started by hand (pid $pid)"
    kill -TERM "$pid"; for i in {1..20}; do kill -0 "$pid" 2>/dev/null || break; sleep 0.5; done
    kill -0 "$pid" 2>/dev/null && kill -KILL "$pid"
  done
}

case "${1:-status}" in
  install)
    [[ -x "$PY" ]] || { echo "no $PY" >&2; exit 1; }
    mkdir -p "${PLIST:h}"
    plist > "$PLIST"
    plutil -lint "$PLIST" >/dev/null || exit 1
    launchctl bootout "$DOMAIN/$LABEL" 2>/dev/null
    launchctl enable "$DOMAIN/$LABEL"   # the menu bar app disables it when it takes over
    stop_manual
    launchctl bootstrap "$DOMAIN" "$PLIST" && wait_up ;;
  uninstall)
    launchctl bootout "$DOMAIN/$LABEL" 2>/dev/null; rm -f "$PLIST"; echo "service removed; start the bridge by hand again" ;;
  start)   launchctl kickstart "$DOMAIN/$LABEL" && wait_up ;;
  stop)    launchctl kill TERM "$DOMAIN/$LABEL"; echo "stopped (it comes back at login; uninstall to stop for good)" ;;
  restart) launchctl kickstart -k "$DOMAIN/$LABEL" && sleep 1 && wait_up ;;
  status)
    if launchctl print "$DOMAIN/$LABEL" >/dev/null 2>&1; then
      launchctl print "$DOMAIN/$LABEL" | grep -E "^\s+(state|pid|last exit code) =" | sed 's/^\s*/service: /'
    else
      echo "service: not installed (tools/bridge.sh install)"
    fi
    h=$(health); echo "health: ${h:-not answering on port 8765}" ;;
  logs) tail -f "$LOG" ;;
  *) echo "usage: tools/bridge.sh install|status|start|stop|restart|logs|uninstall" >&2; exit 2 ;;
esac
