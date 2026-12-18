# Haptic calibration: calibration-2026-12-17-glued

Taken 2026-12-17 08:33 PST with tools/haptic_cal.py over USB (measurement build).

## Chip

| reading | value | expected |
|---|---|---|
| present | 1 |  |
| sda | 17 |  |
| scl | 18 |  |
| rev | 186 | 0xBA = 186 |
| irq | 0 |  |
| faults | 0 |  |
| strength | 100 |  |
| res_per | 4367 |  |
| res_meas | 4367 |  |
| chip | 62 |  |
| vdd_mv | 6000 |  |
| imp_mohm | 0 |  |
| cfg1 (readback) | 28 | 28 |
| a1 (readback) | 90 | 90 |
| a2 (readback) | 96 | 96 |
| a3 (readback) | 19 | 19 |
| v2i (readback) | 197 | 197 |
| per (readback) | 4367 | 4412 |

## Resonance, measured 3 times

| run | Hz | res_per | vdd mV | impedance mohm | faults |
|---|---|---|---|---|---|
| 1 | None | 4671 | 0 | 0 | 0 |
| 2 | 172 | 4367 | 6000 | 0 | 0 |
| 3 | 172 | 4367 | 6000 | 0 | 0 |

## Presets (one pass)

| # | preset | faults | felt peak mg | still mg | settles ms | length ms |
|---|---|---|---|---|---|---|
| 0 | Silent on | 0 | 313 | 0 | 162 | 132 |
| 1 | UI (every tap) | 0 | 71 | 1 | 36 | 10 |
| 2 | Success | 0 | 264 | 1 | 142 | 120 |
| 3 | Start | 0 | 151 | 1 | 94 | 90 |
| 4 | Stop | 0 | 355 | 0 | 130 | 90 |
| 5 | Music up | 0 | 271 | 1 | 266 | 255 |
| 6 | Music down | 0 | 350 | 0 | 252 | 255 |
| 7 | Error | 0 | 428 | 1 | 338 | 340 |
| 8 | Heartbeat | 0 | 252 | 1 | 142 | 680 |
| 9 | Purr on | 0 | 325 | 1 | 400 | 600 |
| 10 | Long | 0 | 457 | 1 | 400 | 500 |
| 11 | Silent, three | 0 | 212 | 0 | 166 | 144 |
| 12 | Music up, fast | 0 | 289 | 0 | 194 | 165 |
| 13 | Purr off | 0 | 352 | 0 | 400 | 600 |
| 14 | Purr, quick | 0 | 231 | 1 | 284 | 300 |

Raw rows: the .csv beside this file. Info before the resonance runs: `{"_ok": false, "timeout": true}`
