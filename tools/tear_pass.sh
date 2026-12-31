#!/usr/bin/env bash
# tear_pass.sh: a silent pass over the main screens for the tear meter (CONFIG_PUFFS_TEAR_METER; 27 Dec, redone 28 Dec).
# Each movement logs "tear: <screen> <movement> N frames, F fps, T% at risk, W% waited, us/row R, rows K" to battery.log,
# under its usual fps line; the end prints them. The panel's scan takes ~35.8 us a row: us/row near or over that, on a
# tall area, can't stay ahead of it.
#
#   tools/tear_pass.sh --list          the steps and the time, nothing sent
#   tools/tear_pass.sh [--rounds 1|2]  run it (SHOW="<sender>" in place of tools/show_one.py, for a test)
#
# It stops for good at the first step Puffs refuses for the owner (a touch, button, dock or call in the last 2 min:
# owner_guard) or doesn't answer, and when a real alert came up (alert_guard.py); nothing is sent after that, not even home. A step under way plays out (4.6 s at most;
# the face, the preview and the camera player just keep playing).
# Left out on purpose:
#   Music      no remote touches there (they reach the speakers)
#   palpick    saves the face it lands on; Faces is closed by a pull down instead
#   strokes on Voice notes   "fpsswipe up" starts on its red record button (193..273, 362..442)
#   haptics    its page keeps the speaker awake and holds sliders
#   "home" as a close   it hides a screen at once: a pull from the top band (y 40) slides it, as a finger does
# Where the strokes start: x 10, left of everything that takes a tap (the drawer's icons from 49, Settings' cards from
# 33, bubbles and alert cards from 40, home's Sonos button from 45), so even on the wrong screen none starts on a
# button. The rest: Gallery's tiles run edge to edge (a scroll never opens one; a tap would only open a drawing), its
# full view (sideways), and 233,460 (Alerts' bottom strip, the camera player's picture, 58 px under its words).
set -u
cd "$(dirname "$0")/.."
LOG="${LOG:-$HOME/Documents/Puffs/Logs/puffs-battery.log}"
SHOW="${SHOW:-python3 tools/show_one.py}"
PULL="stroke 10 40 10 430 300"
ROUNDS=2
LIST=0
while [ $# -gt 0 ]; do
  case "$1" in
    --list) LIST=1 ;;
    --rounds) ROUNDS="${2:-}"; shift ;;
    *) sed -n '2,28p' "$0"; exit 2 ;;
  esac
  shift
done
case "$ROUNDS" in 1|2) ;; *) echo "--rounds is 1 or 2"; exit 2 ;; esac

STEPS=(
  # cmd|seconds to wait after it|steps to skip if Puffs has nothing to show for it (none given: the pass stops)
  # First what a pass cut short never reached (28 Dec), then the rest.
  "awake|0.5"
  "home|1"
  "pals|17"                          # pals slide up, then a whole loop of the preview
  "awake|0.3"                        # counts as a touch, saves nothing: Puffs dozed off in Faces before the 5th glide (28 Dec)
  "palswipe 1|1.3"                   # pals glide, silent, nothing picked
  "awake|0.3"
  "palswipe 1|1.3"
  "awake|0.3"
  "palswipe 1|1.3"
  "awake|0.3"
  "palswipe -1|1.3"
  "awake|0.3"
  "palswipe -1|1.3"
  "awake|0.3"
  "palswipe -1|1.3"
  "awake|0.3"
  "$PULL|2.2"                        # pals slide down
  "home|1"
  "notes|2.5"                        # panel slide Notes open
  "$PULL|2.2"                        # panel slide Notes close
  "home|1"
  "camplayer|9|1"                    # camera player open, camera clip (no clip kept: skipped)
  "stroke 233 460 233 60 260|2.5"    # camera player close
  "home|2"
  "chat|2.5"                         # messages sheet open
  "chatscroll|4.6"                   # messages chatscroll
  "chatcard|0.5"                     # the newest weather card in view, if there is one
  "chatscroll|4.6"                   # messages chatscroll over a card
  "stroke 10 140 10 390 300|2"       # messages scroll
  "$PULL|2.2"                        # messages sheet close
  "home|1"
  "home|13"                          # face loop: this loop ends, the next is measured
  "awake|13"
  "apps|2.2"                         # drawer sheet open
  "stroke 10 380 10 120 300|2"       # drawer scroll
  "stroke 10 120 10 380 300|2"       # back to its top
  "$PULL|2.2"                        # drawer close
  "home|1"
  "settings|2.5"                     # panel slide Settings open
  "stroke 10 380 10 100 300|2"       # settings scroll
  "stroke 10 100 10 380 300|2"
  "$PULL|2.2"                        # panel slide Settings close
  "home|1"
  "stroke 10 8 10 420 320|2.5"       # now pull
  "stroke 10 300 10 120 260|2"       # alerts scroll
  "stroke 233 460 233 60 260|2.5"    # alerts close
  "home|1"
  "gallery|2.5"                      # panel slide Gallery open
  "stroke 10 380 10 100 300|2"       # gallery scroll
  "stroke 10 100 10 380 300|2"
  "gallery open|5|3"                 # gallery grow (none drawn yet: on to the close)
  "stroke 380 233 90 233 220|2.5"    # gallery page, to the older one
  "stroke 90 233 380 233 220|2.5"    # gallery page, back
  "gallery close|1.5"
  "$PULL|2.2"                        # panel slide Gallery close
  "home|1"
)

if [ "$LIST" = 1 ]; then
  for s in "${STEPS[@]}"; do IFS='|' read -r cmd wait skip <<< "$s"; echo "$cmd  (wait $wait s)"; done
  printf '%s\n' "${STEPS[@]}" | awk -F'|' -v r="$ROUNDS" '{t += $2} END {printf "%d steps, about %.0f s a round, %d rounds\n", NR, t + NR * 0.3, r}'
  exit 0
fi

# never at night: the camera player and the buzzes belong to the day (28 Dec)
hm="${NOW_HM:-$(date +%H%M)}"
if [ "$((10#$hm))" -ge 2130 ] || [ "$((10#$hm))" -lt 700 ]; then echo "not between 9:30 PM and 7 AM: nothing sent"; exit 7; fi

start=$(date '+%Y-%m-%d %H:%M:%S')
for ((round = 1; round <= ROUNDS; round++)); do
  echo "round $round of $ROUNDS"
  skip_n=0
  for s in "${STEPS[@]}"; do
    IFS='|' read -r cmd wait skip <<< "$s"
    if [ "$skip_n" -gt 0 ]; then skip_n=$((skip_n - 1)); continue; fi
    rc=0
    $SHOW "$cmd" >/dev/null || rc=$?
    case "$rc" in
      0) sleep "$wait" ;;
      5) [ -n "$skip" ] || { echo "stopped: \"$cmd\" was refused"; exit 1; }
         echo "  ($cmd: nothing to show, skipped)"; skip_n=$skip ;;
      3) echo "stopped: the owner is using Puffs (at \"$cmd\")"; exit 3 ;;
      6) echo "stopped: a real alert came up; nothing sent, not even home (at \"$cmd\")"; exit 6 ;;
      *) echo "stopped: no answer, or the sender failed (at \"$cmd\")"; exit 4 ;;
    esac
  done
done
[ -n "${NO_LOG_WAIT:-}" ] && exit 0
echo "tear lines since $start (they arrive with the next battery.log push, 2 min at most):"
sleep 130
awk -v s="$start" '$1" "$2 >= s && /tear: |pals (slide|glide)|gallery: (page|grow)|pals: TE/' "$LOG"
