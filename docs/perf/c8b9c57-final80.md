# Perf run: final80 (c8b9c57)

1 runs, 13 Dec 2026 12:37. Medians over the runs; RAM lows are the lowest seen.

fps: frames a second while it moved (first frame to last). render: time LVGL took to draw a frame. gap: time between two frames. first: from the command to the first frame of it. cmd: how long the command held the display (building the screen).

| Scenario | frames | fps | render avg ms | render max ms | renders >33 / >50 | gaps >33 / >50 | longest gap ms | first ms | cmd ms | flush ms |
|---|---|---|---|---|---|---|---|---|---|---|
| alerts/drag | 199 | 49.2 | 11.8 | 50.0 | 1 / 0 | 2 / 1 | 62.6 | 170 | 172 | 1.5 |
| alerts/open | 4 | 1.5 | 28.8 | 56.2 | 2 / 1 | 2 / 2 | 1583.1 | 175 | 90 | 4.3 |
| alerts/scroll-down | 17 | 21.1 | 43.7 | 47.6 | 17 / 0 | 16 / 3 | 61.8 | 87 | 0 | 7.4 |
| alerts/scroll-up | 18 | 20.9 | 41.2 | 52.9 | 17 / 2 | 17 / 4 | 61.6 | 42 | 0 | 7.0 |
| alerts/swipe-away | 26 | 40.9 | 14.8 | 37.6 | 3 / 0 | 6 / 0 | 44.4 | 52 | 0 | 2.3 |
| alerts/tap-to-chat | 24 | 14.4 | 22.9 | 40.3 | 10 / 0 | 17 / 9 | 444.8 | 53 | 0 | 4.3 |
| apps/swipe-down | 14 | 26.4 | 8.3 | 28.5 | 0 / 0 | 6 / 2 | 124.5 | 25 | 0 | 2.0 |
| apps/swipe-left | 28 | 31.3 | 20.7 | 46.3 | 1 / 0 | 6 / 2 | 140.3 | 27 | 0 | 3.9 |
| apps/swipe-right | 28 | 20.5 | 21.3 | 45.1 | 7 / 0 | 18 / 8 | 144.0 | 38 | 0 | 3.3 |
| apps/swipe-up | 11 | 19.2 | 31.4 | 45.1 | 7 / 0 | 8 / 7 | 115.8 | 26 | 0 | 4.9 |
| chat/open | 15 | 16.8 | 26.4 | 44.5 | 7 / 0 | 13 / 5 | 119.2 | 77 | 7 | 5.2 |
| chat/scroll-v0 | 116 | 27.8 | 29.3 | 31.7 | 0 / 0 | 76 / 3 | 178.3 | 63 | 0 | 7.1 |
| chat/scroll-v1 | 176 | 43.4 | 19.1 | 28.8 | 0 / 0 | 1 / 1 | 61.1 | 41 | 1 | 7.1 |
| chat/scroll-v2 | 140 | 32.8 | 23.4 | 29.6 | 0 / 0 | 14 / 4 | 202.4 | 30 | 0 | 7.1 |
| chat/scroll-v3 | 113 | 28.4 | 29.6 | 32.3 | 0 / 0 | 88 / 3 | 90.8 | 55 | 0 | 7.2 |
| chat/scroll-v4 | 162 | 38.1 | 21.2 | 29.4 | 0 / 0 | 2 / 2 | 202.6 | 39 | 1 | 7.2 |
| chat/swipe-down | 30 | 19.8 | 37.5 | 52.2 | 30 / 1 | 29 / 7 | 109.8 | 94 | 0 | 7.2 |
| chat/swipe-left | 2 | 30.0 | 30.1 | 32.4 | 0 / 0 | 1 / 0 | 33.4 | 34 | 0 | 7.1 |
| chat/swipe-right | 1 | 0.0 | 27.4 | 27.4 | 0 / 0 | 0 / 0 | 0.0 | 227 | 0 | 7.0 |
| chat/swipe-up | 37 | 25.4 | 34.6 | 36.7 | 35 / 0 | 36 / 0 | 46.1 | 84 | 0 | 7.2 |
| home/swipe-down | 2 | 0.6 | 18.4 | 21.5 | 0 / 0 | 1 / 1 | 1749.1 | 25 | 0 | 5.9 |
| home/swipe-left | 21 | 14.0 | 15.0 | 16.0 | 0 / 0 | 20 / 20 | 86.5 | 58 | 0 | 4.7 |
| home/swipe-right | 20 | 13.5 | 15.5 | 25.4 | 0 / 0 | 19 / 18 | 124.6 | 63 | 0 | 4.9 |
| home/swipe-up | 24 | 17.5 | 20.1 | 28.7 | 0 / 0 | 3 / 1 | 748.5 | 63 | 0 | 5.2 |
| music/now-idle | 81 | 40.4 | 5.4 | 6.3 | 0 / 0 | 19 / 0 | 40.9 | 17 | 0 | 0.6 |
| music/open | 108 | 36.9 | 9.4 | 37.8 | 8 / 0 | 32 / 4 | 110.3 | 90 | 59 | 1.6 |
| music/page-to-controls | 12 | 15.3 | 36.6 | 45.9 | 11 / 0 | 11 / 1 | 290.4 | 54 | 0 | 6.8 |
| music/page-to-now | 47 | 32.6 | 15.7 | 61.8 | 13 / 2 | 19 / 4 | 105.2 | 75 | 0 | 2.5 |
| music/page-to-recent | 41 | 28.0 | 17.0 | 64.2 | 10 / 9 | 18 / 9 | 98.0 | 56 | 0 | 2.2 |
| music/page-to-speakers | 15 | 10.0 | 38.5 | 52.2 | 11 / 6 | 14 / 12 | 589.7 | 50 | 0 | 6.0 |
| music/recent-down | 51 | 34.9 | 9.8 | 65.5 | 5 / 5 | 16 / 5 | 69.3 | 53 | 0 | 1.2 |
| music/recent-up | 15 | 16.4 | 49.6 | 63.2 | 13 / 11 | 14 / 13 | 91.2 | 20 | 0 | 6.6 |
| music/speakers-down | 10 | 13.9 | 36.4 | 44.0 | 8 / 0 | 9 / 2 | 283.0 | 46 | 0 | 6.1 |
| music/speakers-up | 15 | 16.5 | 40.6 | 48.8 | 14 / 0 | 14 / 6 | 170.0 | 46 | 0 | 6.9 |
| music/swipe-left | 19 | 12.5 | 34.8 | 48.7 | 16 / 0 | 17 / 4 | 688.3 | 12 | 0 | 6.3 |
| music/swipe-right | 43 | 29.8 | 19.3 | 47.7 | 17 / 0 | 21 / 5 | 130.1 | 71 | 0 | 3.4 |
| music/vol-close | 8 | 32.9 | 24.6 | 42.0 | 2 / 0 | 2 / 0 | 48.1 | 63 | 0 | 3.4 |
| music/vol-open | 53 | 36.9 | 9.3 | 63.0 | 3 / 1 | 17 / 1 | 71.1 | 66 | 34 | 1.1 |
| music/vol-scroll | 15 | 16.1 | 46.0 | 62.3 | 13 / 8 | 13 / 9 | 181.9 | 24 | 0 | 5.6 |
| pals/open | 15 | 7.2 | 45.1 | 111.8 | 9 / 3 | 12 / 7 | 1188.9 | 510 | 476 | 6.2 |
| pals/swipe-down | 10 | 17.0 | 25.1 | 27.0 | 0 / 0 | 2 / 1 | 277.6 | 51 | 0 | 7.3 |
| pals/swipe-left | 15 | 23.0 | 25.0 | 45.2 | 3 / 0 | 6 / 3 | 113.7 | 80 | 0 | 7.0 |
| pals/swipe-right | 18 | 26.4 | 22.4 | 38.8 | 1 / 0 | 2 / 2 | 113.0 | 54 | 0 | 7.0 |
| pals/swipe-up | 10 | 10.8 | 25.3 | 26.4 | 0 / 0 | 2 / 2 | 348.5 | 67 | 0 | 7.3 |
| settings/open | 18 | 21.3 | 19.3 | 28.8 | 0 / 0 | 4 / 2 | 338.9 | 18 | 1 | 5.6 |
| settings/swipe-down | 25 | 44.8 | 19.9 | 21.5 | 0 / 0 | 1 / 0 | 39.3 | 75 | 0 | 6.1 |
| settings/swipe-up | 24 | 41.8 | 20.0 | 21.0 | 0 / 0 | 1 / 0 | 41.2 | 77 | 0 | 6.1 |
| watching/open | 5 | 6.1 | 23.9 | 37.4 | 3 / 0 | 3 / 3 | 266.1 | 111 | 65 | 4.8 |
| watching/swipe-down | 16 | 16.5 | 26.7 | 45.7 | 6 / 0 | 13 / 6 | 127.8 | 109 | 0 | 5.4 |
| watching/swipe-up | 19 | 13.2 | 15.9 | 26.9 | 0 / 0 | 18 / 18 | 102.9 | 96 | 0 | 5.0 |

## Chat scroll, one thing hidden at a time

0 as it is, 1 nothing but black, 2 no backdrop picture, 3 no edge fades, 4 no bubbles.

| Variant | fps | render avg ms | render max ms | flushes/frame | panel wait ms | flush ms | rows | scroll px |
|---|---|---|---|---|---|---|---|---|
| 0 | 28.8 | 29.3 | 31 | 20.0 | 0.3 | 7.1 | 64 | 10164 |
| 1 | 43.8 | 19.0 | 20 | 20.0 | 5.2 | 7.1 | 64 | 429 |
| 2 | 34.5 | 23.4 | 29 | 20.0 | 0.3 | 7.1 | 64 | 10164 |
| 3 | 28.2 | 29.6 | 32 | 20.0 | 0.3 | 7.2 | 64 | 10164 |
| 4 | 40.0 | 21.2 | 22 | 20.0 | 1.0 | 7.2 | 64 | 429 |

## Memory (KB)

| When | internal free | internal lowest since boot | internal largest | PSRAM free | PSRAM lowest | PSRAM largest |
|---|---|---|---|---|---|---|
| alerts | 72 | 18 | 31 | 1350 | 516 | 1248 |
| chat | 73 | 18 | 31 | 1102 | 813 | 1088 |
| end | 58 | 18 | 31 | 1476 | 516 | 1248 |
| music | 70 | 18 | 31 | 1315 | 516 | 1280 |
| pals | 72 | 18 | 31 | 926 | 516 | 424 |

Least internal RAM free at a frame's end during any scenario: 55 KB.

Byte swap per flush (measured, nothing changed): 238 us for a 24-line strip, 4.63 ms for a whole screen.

## Screen checksums (chat on plain black)

- chat-plain-back: 663a6c65
- chat-plain-newest: 90bc71b3

## Health

- restarts seen during the runs: 0
- panic / watchdog lines in the serial log: 0
