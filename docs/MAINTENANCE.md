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

## Test branches

How a change reaches the keychain (owner, 11 Dec). All of it is local git; nothing goes to GitHub until the owner says so.

- The main line is `claude/project-thread-uhlarv`:
  - It holds only what the owner has tested on the keychain and passed.
  - The board goes back to a main-line build whenever a test fails.
- Each change set gets its own test branch:
  - Name it `test/<topic>-<date>`, for example `test/font-everywhere-2026-12-11`.
  - Branch it from the main line and put only the fixes for that report on it.
  - It passes `tools/preflash.sh` and gets its regression tests before any flash.
- One test branch on the board at a time:
  - Flash it without asking first (owner, 11 Dec 6:11: "flash without my approval"), once `tools/preflash.sh` passes.
  - Never flash while they're testing something; they say when they are.
  - Send a short check list with it: 3 to 5 things to look at on the keychain.
- The owner decides the result:
  - Pass: merge the test branch into the main line and delete it.
  - Fail: fix it on the same test branch and flash it again, or drop it and flash the main line back.
- Record it in the flash changelog:
  - Give the branch, its commit, the check list result, and "merged" or "dropped".

## Open test batches

Every test branch on the keychain, until it passes and is merged or is dropped. Kept current at every flash and merge.

| Test branch | Flashed | Check list items | Status | Merged |
|---|---|---|---|---|
| test/font-everywhere-2026-12-11 | 11 Dec 6:13 PM | 1, 2, 3, 4 | Awaiting test | No |
| test/alert-bubble-scroll-2026-12-11 | 11 Dec 6:13 PM, fixed 6:20 PM | 5 | Failed at 6:15, fixed, awaiting test | No |
| test/chat-turn-chime-2026-12-11 | 11 Dec 6:13 PM | 6 | Awaiting test | No |
| test/invite-accept-question-2026-12-11 | Bridge only, needs a bridge restart | 7 | Awaiting restart | No |
| test/repeat-loop-2026-12-11 | 11 Dec 6:26 PM | 8 | Awaiting test | No |
| test/chime-waiting-dots-2026-12-11 | 11 Dec 6:26 PM | 9 | Awaiting test | No |
| feature/chat-only-watching | Built 100065d, gate passed; flash with a bridge restart | 10-15 | Waiting for the bridge restart OK | No |

## Flash changelog

| When | Commit | What changed | Tests |
|---|---|---|---|
| 11 Dec 6:26 PM | test/batch-1210-evening 9332cc7 | Batch again: a draft turn with no words adds nothing (it replayed the last reply); a chime pick shows only the dots until it plays | tools/preflash.sh: all passed |
| 11 Dec 6:20 PM | test/batch-1210-evening d804cf8 | Batch again: alert bubble fixed width past 340 px so its last line shows (6:13 build still clipped it); invite alerts ask "Should I accept on your behalf?" (bridge, needs a bridge restart) | tools/preflash.sh: all passed |
| 11 Dec 6:13 PM | test/batch-1210-evening c28badd | Test batch: body text Inter Regular 26 everywhere; whole alert text in a scrolling area; chime on every listening start in Messages | tools/preflash.sh: all passed; device check list sent, results pending |
| 11 Dec 6:00 PM | (this commit) | Chat text Inter Regular 24 (was Medium 22); swiping away an idle chat is silent; 30 s to answer a draft holds; a long dictation isn't cut when the Mac's words lag | tools/preflash.sh: all passed |
| 11 Dec 5:50 PM | fffeae4 | Asks back to the original pause detection, a press can run 58 s, new words noticed past 200 characters | tools/preflash.sh: all passed |
| 11 Dec 5:34 PM | 29aeb59 | Drafts in chat, whole dictations, 30 s draft wait, plain-paragraph drafts, "Couldn't reach your Mac", near-field voice check (rolled back 5:50) | Bridge tests only (no simulation of the chime: missed the 15 s cancel) |
