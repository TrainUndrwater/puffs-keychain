# Haptic motor

The puck can buzz. The motor is SparkFun's Qwiic Haptic Driver (ROB-17590): a DA7280 driver chip and a small LRA coin motor (Jinlong G1040003D). The datasheets, the motor spec and SparkFun's design files are in the project's `docs/haptic-da7280/` folder.

![Wiring](haptic-wiring.png)

## Wiring

- What you need:
  - The SparkFun board, with the motor already on it.
  - A Qwiic-to-female-jumper cable (black, red, blue and yellow wires).
  - 7 pins snapped off a right-angle male header strip.
- The keychain's 8-pin header, seen from the back with USB-C on the right. The labels come from Waveshare's board silkscreen (product page, Dimensions drawing). Counting from the right:
  - 1 (right-most, nearest USB-C): VBUS, 5 V from USB. **Never connect anything here.**
  - 2: GND
  - 3: 3V3
  - 4: TXD (UART0, the console)
  - 5: RXD
  - 6: IO16
  - 7: IO17
  - 8 (left-most): IO18
- Steps:
  - Black goes in the 2nd hole from the right (GND).
  - Red goes in the 3rd hole from the right (3.3 V).
  - Blue and yellow go in any two of the three left-most holes, either way round.
  - Male pin ends go straight into the case's sockets. A header strip is only needed for female ends.
  - Plug the other end into either Qwiic socket on the SparkFun board. The two sockets are wired in parallel.
  - Press the motor against the inside of the case, with foam tape for example. A motor hanging in the air buzzes, but you barely feel it.
- What can go wrong:
  - Blue and yellow swapped, or on a different two of the left three holes: no problem. At boot the firmware tries every SDA/SCL pair of IO16, 17 and 18 and uses the one that answers.
  - Black and red swapped, or red in the right-most hole: this can damage the board. Check both before plugging in USB or the battery.
- The silkscreen agrees with the schematic (H2: 1 VBUS ... 8 IO18). The older docs/board/waveshare-hardware-reference.md has holes 4 to 8 in the wrong order.

## Why its own I2C bus

- The board's I2C bus (GPIO14/15, shared by touch, the IMU, the codecs, the RTC and the power chip) isn't on the header.
- So the motor gets the S3's second I2C controller on two header GPIOs. The DA7280's address (0x4A) can't clash with anything, and a loose wire can't freeze touch or the IMU.
- The SparkFun board has its own 4.7 kΩ pull-ups, so nothing else is needed.
- The motor draws up to about 165 mA from the 3.3 V rail while it buzzes. Buzzes are short (all under 0.6 s).

## How the firmware drives it

- `firmware/main/haptic_logic.c` holds the pure parts: the datasheet's register formulas, the pattern table and the pin list. The host tests check these.
- `firmware/main/haptic.c` finds the chip once at boot, sets it up for this motor, and plays patterns from a small task.
- Patterns are streamed in DRO mode: each step writes a level to `OVERRIDE_VAL` and waits.
- Frequency tracking is on (TOP_CFG1 0x18) since 16 Dec: the motor is held firm. Active acceleration was tried and left off: every pattern ended with E_WARNING (0x20). SparkFun advises it off for a squeezed motor, which can't find resonance and faults. A pattern with a crisp stop plays with the chip's RAPID_STOP_EN on (0x1A), then the config goes back to 0x18.
- Settings for the G1040003D are SparkFun's tested values:
  - 2.106 V nominal and 2.26 V peak
  - 165 mA max current (IMAX 19)
  - 13.8 Ω (V2I factor 197)
  - 170 Hz (LRA_PER 4412)
- With no motor fitted, `haptic_play()` does nothing and boot logs one line.

## Patterns

| Name | Feel | Used for |
| --- | --- | --- |
| `silent_on` | two firm taps | turning Silent on (like a phone's silent switch) |
| `silent_off` | one light tap | turning Silent off |
| `answer` | soft-then-firm "da-dum" | the answer arrives while Silent is on |
| `tap` | one crisp tick | spare: a button press |
| `listen` | short light tick | spare: the mic opened |
| `error` | three quick buzzes | spare: something failed |
| `alert` | two long pulses | spare: a watch matched |
| `test` | half a second, full strength | the device test |

- Only the Silent pill in the app drawer buzzes. The Mac's overnight `quiet`/`loud` commands stay still.
- The micro-animations (17 Dec) play the Haptics lab's presets as tuned there: Click on a Settings switch and Tap on USB in always (a touch, like the Silent pill); Success on "Added!" and Failure on a failed ask only in Silent (with sound on, the voice and the error notes say it).
- The answer buzz plays only in Silent: with sound on, the voice already tells you.

## Tests

- `tests/host/test_haptic.py` runs in `tools/preflash.sh`, so a failure blocks the flash. It checks:
  - every register value against the datasheet formulas
  - every pattern (it must start and end with a buzz, stay at 2 s or less, use steps of at least 10 ms, and leave gaps of at least 50 ms so two taps feel like two)
  - the pin search order
  - the wiring of the Silent and answer buzzes
- `tests/device/run_haptic.py` runs on the real keychain after the motor is fitted. It checks:
  - the chip answered and which GPIOs it's on
  - CHIP_REV reads 0xBA
  - every setup register reads back
  - no latched faults
  - every pattern plays to the end with no fault
  - the IMU measures the case shaking during a buzz, well above stillness
  - a buzz doesn't fire raise-to-wake or double-tap
  - strength 0 is still
