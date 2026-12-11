# Maintenance: how changes are made

Rules for every change to the keychain and the Mac bridge.

- Fix only what the bug report names:
  - Use the smallest change that fixes it.
  - Example: "it cut me off at 15 s" means raise the 15 s limit, not write a new end-of-speech detector.
- Leave working behaviour alone:
  - Don't rework, "improve" or refactor anything that works and has no bug report.
  - Propose the idea instead, and build it only once it's approved.
- Every reported bug gets a regression test:
  - Name the test after the report.
  - Host and simulation tests go in `tests/host/`, bridge tests in `companion/tests/`, device tests in `tests/device/`.
- The tests gate every flash:
  - Run `tools/preflash.sh` before flashing (host, simulation and bridge tests).
  - A failure blocks the flash. Device tests run too whenever a debug build with test hooks is on the board.
- Simulate the real setup:
  - Include the start chime at the beginning of an ask.
  - Use real voice levels (-45 to -50 dBFS), quiet rooms and noisy rooms (a furnace, people talking).
  - Cover long dictations with pauses (40 s and more).
- Never interrupt a test:
  - Don't flash, restart the bridge or send USB commands while the owner is testing.
  - Before they start, confirm the bridge is running and the keychain reaches it.
- Record every flash in the changelog below:
  - Give the commit, the time, what changed and which tests ran.

## Flash changelog

| When | Commit | What changed | Tests |
|---|---|---|---|
| 11 Dec 6:00 PM | (this commit) | Chat text Inter Regular 24 (was Medium 22); swiping away an idle chat is silent; 30 s to answer a draft holds; a long dictation isn't cut when the Mac's words lag | tools/preflash.sh: all passed |
| 11 Dec 5:50 PM | fffeae4 | Asks back to the original pause detection, a press can run 58 s, new words noticed past 200 characters | tools/preflash.sh: all passed |
| 11 Dec 5:34 PM | 29aeb59 | Drafts in chat, whole dictations, 30 s draft wait, plain-paragraph drafts, "Couldn't reach your Mac", near-field voice check (rolled back 5:50) | Bridge tests only (no simulation of the chime: missed the 15 s cancel) |
