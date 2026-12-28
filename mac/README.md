# The Mac app

A small native Mac app that runs the bridge. Click **Puffs** in the menu bar
for:

- the bridge's state (the dot: green running, orange starting, a change
  waiting for restart or something that needs you, red not answering, grey stopped by you)
- Start, Stop and Restart. Stop stays stopped until you press Start, also
  after a login.
- what needs you: mail or cameras that can't sign in, a voice note that
  couldn't be written up (with Try again), a month's limit used up
- Puffs' battery, when it was last seen, and whether a new version waits
  (hold the pointer over it for the versions)
- Mac + Anthropic or OpenAI, and this month's estimated cost of each
- voice notes: the last one, how many wait on Puffs, and their folder
- What OpenAI can see: its own page of switches. With notes, mail or cameras
  off, Puffs runs on Mac + Anthropic from the next restart.
- switches for camera alerts, mail and to-do watching, Sonos music, Mac jobs
  and away access. They're saved in `~/.config/puffs/config.json` (through
  `tools/puffs_config.py`; the first change keeps `config.json.before-mac-app`)
  and take effect on restart. Pause 1 h for cameras works at once.
- Free voice memory (at the bottom, while it is loaded): unloads Chatterbox now instead of after 10 idle minutes.

It looks at the bridge every 3 seconds only while the panel is open, and once a minute
otherwise. A bridge that quits is relaunched at once; one that runs but stops answering is
restarted after three misses, at most every 10 minutes, and leaves its threads' stacks in
`~/Library/Logs/puffs-bridge.log`. Bluetooth is off unless switched on (docs/BLE.md).

Build and install: `mac/build.sh` (needs `xcode-select --install`).

Pictures of the panel from made-up data, without installing or touching the running
app: `swift build -c release` in `mac/PuffsBar`, then `mac/snapshot.py OUTDIR`.

The app starts the bridge as its own child, so the old LaunchAgent and its
osascript wrapper aren't needed. On first open it disables that LaunchAgent
(the plist stays). To go back: quit the app, remove Puffs from System Settings >
General > Login Items, then `tools/bridge.sh install`.

Quitting the app leaves the bridge running; the app finds it again when it opens.
