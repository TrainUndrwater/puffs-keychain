# Haptic calibration: mounted

Taken 2026-12-17 11:42 PST with tools/haptic_cal.py over USB (measurement build).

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
| res_per | 4740 |  |
| res_meas | 4740 |  |
| chip | 46 |  |
| vdd_mv | 3303 |  |
| imp_mohm | 13750 |  |
| cfg1 (readback) | 28 | 28 |
| a1 (readback) | 90 | 90 |
| a2 (readback) | 96 | 96 |
| a3 (readback) | 19 | 19 |
| v2i (readback) | 197 | 197 |
| per (readback) | 4740 | 4412 |

## Resonance, measured 3 times

| run | Hz | res_per | vdd mV | impedance mohm | faults |
|---|---|---|---|---|---|
| 1 | None | 4577 | -1 | 13937 | 0 |
| 2 | 159 | 4722 | 3305 | 13500 | 0 |
| 3 | 158 | 4740 | 3303 | 13750 | 0 |

## Presets (one pass)

| # | preset | faults | felt peak mg | still mg | settles ms | length ms |
|---|---|---|---|---|---|---|
| 0 | Silent on | 0 | 89 | 13 | 400 | 132 |
| 1 | UI (every tap) | 0 | 80 | 6 | 400 | 10 |
| 2 | Success | 0 | 65 | 3 | 400 | 120 |
| 3 | Start | 0 | 14 | 1 | 334 | 90 |
| 4 | Stop | 1 | 46 | 1 | 376 | 90 |
| 5 | Music up | 0 | 78 | 3 | 400 | 255 |
| 6 | Music down | 0 | 101 | 2 | 400 | 255 |
| 7 | Error | 0 | 66 | 5 | 372 | 340 |
| 8 | Heartbeat | 0 | 122 | 11 | 120 | 680 |
| 9 | Purr on | 0 | 78 | 4 | 400 | 600 |
| 10 | Long | 0 | 103 | 2 | 400 | 500 |
| 11 | Silent, three | 0 | 29 | 1 | 154 | 144 |
| 12 | Music up, fast | 0 | 69 | 2 | 156 | 165 |
| 13 | Purr off | 0 | 90 | 2 | 400 | 600 |
| 14 | Purr, quick | 0 | 85 | 14 | 204 | 300 |

Raw rows: the .csv beside this file. Info before the resonance runs: `{"_ok": false, "timeout": true}`
