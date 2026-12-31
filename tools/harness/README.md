# The bug-finding harness

Looks for every bug that has bitten Puffs before, and says what it saw. It fixes nothing and installs nothing.

- `bugs.json`: the bugs, in plain words, with the checks, test files and Puffs steps that would catch each one.
- `logwatch.py`: reads Puffs' own log (`battery.log`) for signs of each bug in real use.
- `puffs_run.log_lines`: the one reader of that log, for every part here: the daily files (`battery-days/`) of the last 7 days (2 for the
  hourly watch) and the current log, each line once, and a line that came late back in the start it belongs to.
- `unit_tests.py`: runs the test files against a copy of the exact commits on Puffs and on the Mac's bridge.
- `puffs_run.py`: the silent run on Puffs itself. Only docked, unused, and never 9:10 PM to 7 AM. A touch stops it.
- `tellpuffs.py`: follows each Tell Puffs (Add context on a camera alert) step by step: listening, heard, words shown,
  answered, note kept. From the Mac's files it takes only times and counts.
- `voicenotes.py`: follows each voice note from the recording on Puffs to the written note on the Mac, by its id.
- `trends.py`: speed and memory for each version, real use and silent run apart, and whether this version is slower or
  shorter of memory than the last five. Kept in `trends.json` for longer than the log reaches back.
- `harness.py`: puts it together (`look`, `puffs`, `report`).
- `issues.py`: the issue log. Every bug going wrong is logged once and sent to General Firmware, sent again only if it
  comes back or gets worse, and closed after two clean runs on a newer build that has been on for 6 hours or more.
- `test_harness.py`: the harness's own tests.

What a bug's state means:

- `problem`: it went wrong on the build that's on Puffs now, one of its tests fails, or its issue is still open. A new
  build doesn't clear a bug: it takes two clean runs, 6 hours or more after the install.
- `quiet`: it went wrong on an earlier build, came up on this one, and has given no trouble so far. Not proof that it is fixed.
- `fine`: it came up on this build and never went wrong in the log.
- `untested`: it hasn't come up on this build. This is never counted as fine, even when its tests pass.

New bug: add it to `bugs.json` with a check in `logwatch.py`, and a sample of the bad log line in `test_harness.py`.

It runs every day. A day with no run is listed in the results and on the page. A silent step with no proof gets a
screenshot (`shots/`), and a new problem gets the log lines around it (`evidence/`). Both stay on the Mac.

Private things stay out: results hold only the fixed sentences here, times and counts.

## Stutters and short memory: `watch.py`

Every hour from 7:12 AM to 9:12 PM, `watch.py` reads Puffs' log and prints one `INVESTIGATE` for each new cause. The limits:

- Stutter: one picture of a movement took 150 ms or more to draw, no new one came for 150 ms, or the movement ran at 7 fps or less because of drawing.
  The wait before a movement's first picture, a finger that barely moved, and clips and moving drawings don't count.
- Sound: a gap in the listening chime, something cutting in between its pieces, or 10 or more in Puffs' voice.
- Fast memory: under 20 KB free, or no piece of 12 KB.
- Slow memory: no piece of 200 KB, or a picture-size ask (100 KB or more) that was refused and still doesn't fit,
  or Alerts drawn live for lack of room.

Things within 90 s are one moment. A cause that's open is counted, not opened again. After `watch.py fixed "CAUSE"` it opens
again only if it happens later. `watch.py again "CAUSE"` does the same for one that isn't fixed but has no known cause. Our own tests are left out. State: `build/harness/watch.json`. Nothing runs on Puffs.

This folder is public. Samples and comments hold no names, rooms, camera names, or anything a person said or wrote. Results,
evidence and screenshots stay on the Mac.
