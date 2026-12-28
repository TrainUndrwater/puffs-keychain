#!/usr/bin/env bash
# tear_pass.sh: two silent passes over every screen for the tear meter build (CONFIG_PUFFS_TEAR_METER, 27 Dec).
# Each movement logs "tear: <screen> <movement> N frames, F fps, T% at risk, W% waited, us/row R" to battery.log
# (with its usual fps line); the summary at the end greps them. Only /api/show commands: no speaker, no mic, no
# network call of the keychain's own, nothing private shown. Perf strokes start on headers or the screen's middle
# column as perf_run.py's do, never across a slider or switch (Music's Volume panel: straight up, a scroll only).
#
#   SHOW="<command that sends one /api/show line>" tools/tear_pass.sh            run it (2 passes)
#   SHOW=... GUARD="<command, non-zero when the owner is using it>" tools/tear_pass.sh   checked before every step
#   SHOW=... FACE=<face name> tools/tear_pass.sh                                  also a "face" show (then "face back")
#   tools/tear_pass.sh --list                                                     the steps only, nothing sent
#
# Needs a real finger (no command moves these): Haptics scroll (its page has sliders), Settings sub-page scrolls,
# the voice note player's scroll, the Alerts pull from home (and its close by a swipe up), the drawer and Messages
# dragged by hand (their open/close by command is a spring, not a drag), a Gallery drag-down close and side swipe,
# Pals glide by finger (palnext/palprev change it at once: "pals change"), a real album art change (a new song).
set -u
LOG="${LOG:-$HOME/Documents/Puffs/Logs/puffs-battery.log}"
LIST=0
[ "${1:-}" = "--list" ] && LIST=1

STEPS=(
  # cmd|seconds to wait after it
  "home|4"              # settled home: "tear: face loop <pal>" a loop
  "wait|6"
  "apps|2"              # drawer sheet open
  "fpsswipe up|1.5"     # drawer scroll
  "fpsswipe down|1.5"
  "home|2"              # drawer sheet close
  "settings|2.5"        # panel slide Settings open
  "fpsswipe up|1.5"     # settings scroll (perf_run's: up/down only, sideways moves a slider)
  "fpsswipe down|1.5"
  "home|2"              # panel slide close
  "haptics|2.5"         # panel slide Haptics open (its scroll needs a finger)
  "home|2"
  "chat|2.5"            # messages sheet open
  "chatscroll|4.6"      # messages chatscroll (4 s)
  "fpsswipe down|1.5"   # messages scroll
  "fpsswipe up|2"       # (up last: from the bottom it closes the sheet)
  "home|2"
  "alertseed 4|1.2"     # made-up alerts only
  "alerts|2.5"
  "alertdrag|4.8"       # alerts card drag (4 s, a made-up card)
  "fpsswipe up|1.5"     # alerts scroll
  "fpsswipe down|1.5"
  "home|2"
  "alertseed 0|1"
  "watchdrag|4"         # watch stack
  "home|2"
  "camplayer|6"         # camera player open, camera clip (the Nest player, silent, marks nothing)
  "home|2.5"
  "music|3"             # panel slide Music open
  "musicpage 1|1.5"     # music page
  "musicpage 2|1.5"
  "fpsswipe up|1.5"     # music recent scroll
  "fpsswipe down|1.5"
  "musicpage 0|1.5"
  "musicsheet 1|1.5"    # speakers sheet open
  "fpsswipe up|1.5"     # speakers scroll
  "fpsswipe down|1.5"
  "musicsheet 0|1.5"
  "music|2"             # (a swipe at a list's end may have slid Music away)
  "musicpage 1|1.5"
  "musicvol 1|1.5"      # music volume page
  "stroke 233 380 233 160 220|1.5"   # music volume scroll: straight up, never a volume
  "musicvol 0|1.5"
  "musicpage 0|1"
  "home|2.5"
  "gallery|2.5"         # panel slide Gallery open
  "gallery open|3"      # gallery grow
  "gallery close|1.5"
  "fpsswipe up|1.5"     # gallery scroll
  "fpsswipe down|1.5"
  "home|2.5"
  "pals|3"              # panel slide Pals open
  "palnext|1.5"         # pals change
  "palprev|1.5"         # (back to the face that was picked)
  "palpick|3"           # picks that same face again: nothing changes
  "home|3"
  "notes|2.5"           # panel slide Notes open
  "fpsswipe up|1.5"     # notes list scroll
  "fpsswipe down|1.5"
  "home|2"
  "talkbar 1|3"         # talk bar over home (made-up voice: no mic, no network)
  "talkbar 0|2"
  "talkdemo|12"         # talk bar, its fold into Messages and the talk bar over Messages
  "talkbar 0|2"
  "home|4"
)

send() {   # one /api/show line; stops the pass if the owner is using it
  if [ -n "${GUARD:-}" ] && ! eval "$GUARD"; then echo "stopped: the owner is using it"; exit 1; fi
  eval "$SHOW \"\$1\"" >/dev/null || echo "  ($1: not taken)"
}

if [ "$LIST" = 1 ]; then
  for s in "${STEPS[@]}"; do echo "${s%%|*}  (wait ${s##*|} s)"; done
  [ -n "${FACE:-}" ] && echo "face $FACE  (wait 8 s)" && echo "face back"
  exit 0
fi
[ -n "${SHOW:-}" ] || { echo "SHOW is not set (the command that sends one /api/show line); --list shows the steps"; exit 2; }
start=$(date '+%Y-%m-%d %H:%M:%S')
for pass in 1 2; do
  echo "pass $pass"
  for s in "${STEPS[@]}"; do
    send "${s%%|*}"
    sleep "${s##*|}"
  done
  if [ -n "${FACE:-}" ]; then send "face $FACE"; sleep 8; send "face back"; sleep 3; fi
done
echo "tear lines since $start (they arrive with the next battery.log push, <= 2 min):"
sleep 130
awk -v s="$start" '$1" "$2 >= s && /tear: /' "$LOG" | sed 's/^.*tear: /tear: /'
