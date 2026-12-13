# Perf run: final (4690b1b)

1 runs, 13 Dec 2026 10:42. Medians over the runs; RAM lows are the lowest seen.

fps: frames a second while it moved (first frame to last). render: time LVGL took to draw a frame. gap: time between two frames. first: from the command to the first frame of it. cmd: how long the command held the display (building the screen).

| Scenario | frames | fps | render avg ms | render max ms | renders >33 / >50 | gaps >33 / >50 | longest gap ms | first ms | cmd ms | flush ms |
|---|---|---|---|---|---|---|---|---|---|---|
| alerts/drag | 197 | 44.0 | 11.7 | 49.3 | 1 / 0 | 4 / 3 | 427.5 | 169 | 170 | 1.5 |
| alerts/open | 6 | 2.4 | 19.4 | 50.2 | 2 / 1 | 4 / 4 | 1403.0 | 172 | 87 | 3.2 |
| alerts/scroll-down | 0 | 0.0 | 0.0 | 0.0 | 0 / 0 | 0 / 0 | 0.0 | -1 | 0 | 0.0 |
| alerts/scroll-up | 32 | 22.1 | 15.6 | 47.5 | 2 / 0 | 17 / 13 | 163.2 | 41 | 0 | 3.6 |
| alerts/swipe-away | 27 | 41.4 | 14.5 | 33.3 | 1 / 0 | 6 / 0 | 44.9 | 47 | 0 | 2.3 |
| alerts/tap-to-chat | 22 | 13.9 | 23.3 | 40.3 | 10 / 0 | 16 / 8 | 433.9 | 55 | 0 | 4.6 |
| apps/swipe-down | 2 | 34.5 | 27.4 | 28.3 | 0 / 0 | 0 / 0 | 29.0 | 88 | 0 | 7.2 |
| apps/swipe-left | 28 | 31.5 | 20.9 | 50.3 | 1 / 1 | 5 / 2 | 162.3 | 31 | 0 | 4.2 |
| apps/swipe-right | 27 | 19.6 | 22.1 | 43.4 | 9 / 0 | 20 / 5 | 162.0 | 37 | 0 | 3.7 |
| apps/swipe-up | 12 | 21.1 | 28.6 | 46.4 | 7 / 0 | 9 / 3 | 137.1 | 31 | 0 | 4.6 |
| chat/open | 14 | 15.4 | 28.0 | 44.0 | 7 / 0 | 13 / 5 | 131.0 | 76 | 8 | 5.6 |
| chat/scroll-v0 | 119 | 28.8 | 28.5 | 30.9 | 0 / 0 | 37 / 3 | 146.1 | 47 | 0 | 7.1 |
| chat/scroll-v1 | 179 | 44.2 | 18.5 | 27.7 | 0 / 0 | 1 / 1 | 60.4 | 53 | 1 | 7.1 |
| chat/scroll-v2 | 146 | 34.6 | 22.5 | 28.9 | 0 / 0 | 7 / 3 | 164.1 | 32 | 0 | 7.1 |
| chat/scroll-v3 | 114 | 28.6 | 29.0 | 31.6 | 0 / 0 | 62 / 3 | 89.7 | 60 | 0 | 7.2 |
| chat/scroll-v4 | 167 | 39.8 | 20.7 | 29.6 | 0 / 0 | 2 / 2 | 132.4 | 43 | 2 | 7.2 |
| chat/swipe-down | 29 | 19.4 | 37.4 | 51.6 | 29 / 1 | 28 / 9 | 113.7 | 78 | 0 | 7.3 |
| chat/swipe-left | 3 | 29.1 | 30.6 | 32.4 | 0 / 0 | 1 / 0 | 36.0 | 33 | 35 | 7.0 |
| chat/swipe-right | 1 | 0.0 | 27.2 | 27.2 | 0 / 0 | 0 / 0 | 0.0 | 336 | 0 | 7.0 |
| chat/swipe-up | 32 | 21.9 | 13.6 | 33.6 | 1 / 0 | 10 / 8 | 247.3 | 88 | 0 | 3.6 |
| home/swipe-down | 1 | 0.0 | 20.7 | 20.7 | 0 / 0 | 0 / 0 | 0.0 | 1756 | 0 | 7.2 |
| home/swipe-left | 21 | 13.8 | 14.3 | 15.3 | 0 / 0 | 20 / 20 | 86.0 | 40 | 0 | 4.7 |
| home/swipe-right | 21 | 14.0 | 14.8 | 18.2 | 0 / 0 | 20 / 20 | 84.2 | 36 | 0 | 4.8 |
| home/swipe-up | 23 | 38.5 | 19.6 | 27.3 | 0 / 0 | 2 / 0 | 41.1 | 48 | 0 | 5.3 |
| music/now-idle | 96 | 47.5 | 12.8 | 15.6 | 0 / 0 | 4 / 0 | 41.1 | 15 | 0 | 1.0 |
| music/open | 123 | 42.1 | 16.0 | 53.6 | 10 / 6 | 14 / 8 | 85.9 | 112 | 59 | 1.5 |
| music/page-to-controls | 11 | 16.2 | 51.8 | 61.0 | 10 / 10 | 10 / 10 | 70.8 | 63 | 0 | 6.7 |
| music/page-to-now | 52 | 36.4 | 21.7 | 80.1 | 10 / 10 | 10 / 9 | 65.8 | 108 | 0 | 2.2 |
| music/page-to-recent | 30 | 20.4 | 28.1 | 80.1 | 10 / 10 | 14 / 10 | 147.5 | 86 | 0 | 2.8 |
| music/page-to-speakers | 13 | 8.7 | 56.5 | 68.7 | 11 / 11 | 12 / 12 | 324.7 | 76 | 0 | 6.6 |
| music/recent-down | 25 | 16.1 | 37.1 | 78.5 | 11 / 10 | 16 / 12 | 167.0 | 17 | 0 | 4.1 |
| music/recent-up | 54 | 36.0 | 4.5 | 54.4 | 1 / 1 | 15 / 2 | 129.1 | 19 | 0 | 0.5 |
| music/speakers-down | 17 | 23.5 | 22.4 | 30.9 | 0 / 0 | 9 / 4 | 129.3 | 47 | 0 | 5.6 |
| music/speakers-up | 31 | 21.9 | 12.5 | 31.0 | 0 / 0 | 10 / 10 | 217.5 | 79 | 0 | 3.5 |
| music/swipe-left | 17 | 12.7 | 50.9 | 66.6 | 13 / 13 | 14 / 14 | 293.0 | 15 | 0 | 6.1 |
| music/swipe-right | 43 | 29.1 | 29.1 | 66.1 | 13 / 13 | 14 / 13 | 74.3 | 60 | 0 | 3.0 |
| music/vol-close | 0 | 0.0 | 0.0 | 0.0 | 0 / 0 | 0 / 0 | 0.0 | -1 | 0 | 0.0 |
| music/vol-open | 1 | 0.0 | 3.5 | 3.5 | 0 / 0 | 0 / 0 | 0.0 | 1108 | 32 | 0.5 |
| music/vol-scroll | 27 | 35.8 | 18.9 | 36.5 | 1 / 0 | 2 / 1 | 121.8 | 119 | 0 | 4.9 |
| pals/open | 12 | 4.8 | 72.0 | 134.3 | 12 / 12 | 11 / 11 | 1454.3 | 311 | 244 | 7.1 |
| pals/swipe-down | 18 | 21.0 | 41.7 | 45.1 | 17 / 0 | 17 / 4 | 64.0 | 37 | 0 | 7.0 |
| pals/swipe-left | 33 | 22.9 | 18.6 | 53.3 | 2 / 2 | 6 / 4 | 411.4 | 48 | 0 | 2.6 |
| pals/swipe-right | 5 | 18.4 | 14.9 | 19.8 | 0 / 0 | 3 / 2 | 95.9 | 43 | 0 | 1.9 |
| pals/swipe-up | 18 | 17.7 | 41.5 | 45.3 | 18 / 0 | 17 / 2 | 251.4 | 113 | 0 | 7.3 |
| settings/open | 20 | 25.7 | 17.5 | 26.2 | 0 / 0 | 2 / 1 | 286.2 | 20 | 1 | 5.2 |
| settings/swipe-down | 29 | 43.2 | 19.4 | 21.3 | 0 / 0 | 1 / 0 | 39.6 | 81 | 0 | 6.0 |
| settings/swipe-up | 30 | 45.9 | 19.8 | 21.5 | 0 / 0 | 1 / 0 | 40.3 | 84 | 0 | 6.0 |
| watching/open | 7 | 6.5 | 25.6 | 55.1 | 3 / 1 | 5 / 4 | 280.2 | 153 | 79 | 3.9 |
| watching/swipe-down | 18 | 23.4 | 37.2 | 42.4 | 17 / 0 | 17 / 1 | 57.2 | 65 | 0 | 6.9 |
| watching/swipe-up | 21 | 25.6 | 34.1 | 40.9 | 15 / 0 | 19 / 2 | 53.1 | 46 | 0 | 6.9 |

## Chat scroll, one thing hidden at a time

0 as it is, 1 nothing but black, 2 no backdrop picture, 3 no edge fades, 4 no bubbles.

| Variant | fps | render avg ms | render max ms | flushes/frame | panel wait ms | flush ms | rows | scroll px |
|---|---|---|---|---|---|---|---|---|
| 0 | 29.5 | 28.5 | 30 | 20.0 | 0.3 | 7.1 | 64 | 10164 |
| 1 | 44.5 | 18.5 | 19 | 20.0 | 5.3 | 7.1 | 64 | 429 |
| 2 | 36.0 | 22.5 | 25 | 20.0 | 0.3 | 7.1 | 64 | 10164 |
| 3 | 28.5 | 29.0 | 31 | 20.0 | 0.3 | 7.2 | 64 | 10164 |
| 4 | 41.2 | 20.6 | 22 | 20.0 | 1.0 | 7.2 | 64 | 429 |

## Memory (KB)

| When | internal free | internal lowest since boot | internal largest | PSRAM free | PSRAM lowest | PSRAM largest |
|---|---|---|---|---|---|---|
| alert-in-chat | 69 | 20 | 31 | 1254 | 445 | 736 |
| alerts | 72 | 20 | 31 | 1377 | 445 | 832 |
| chat | 73 | 23 | 31 | 1165 | 876 | 1152 |
| end | 62 | 20 | 31 | 1541 | 445 | 832 |
| idle | 61 | 23 | 31 | 1864 | 1474 | 1440 |
| pals | 72 | 20 | 31 | 712 | 531 | 488 |

Least internal RAM free at a frame's end during any scenario: 54 KB.

Byte swap per flush (measured, nothing changed): 236 us for a 24-line strip, 4.57 ms for a whole screen.

## Screen checksums (chat on plain black)

- chat-plain-back: e3d0f84a
- chat-plain-newest: d5a108e4

## Health

- restarts seen during the runs: 0
- panic / watchdog lines in the serial log: 0
