# Puffs menu bar app

A small native Mac app that runs the bridge in place of `tools/bridge.sh`
(18 Dec). Click **Puffs** in the menu bar for:

- the bridge's state (the dot: green running, orange starting or a change
  waiting for restart, red not answering, grey stopped by you)
- Start, Stop and Restart. Stop stays stopped until you press Start, also
  after a login.
- switches for camera alerts, mail and to-do watching, Sonos music, Mac jobs
  and away access. They're saved in `~/.config/puffs/config.json` (through
  `tools/puffs_config.py`; the first change keeps `config.json.before-mac-app`)
  and take effect on restart. Pause 1 h for cameras works at once.
- Free memory: unloads Chatterbox now instead of after 10 idle minutes.

Build and install: `mac/build.sh` (needs `xcode-select --install`).

The app starts the bridge as its own child, so the old LaunchAgent and its
osascript wrapper aren't needed. On first open it disables that LaunchAgent
(the plist stays). To go back: quit the app, remove Puffs from System Settings >
General > Login Items, then `tools/bridge.sh install`.

Quitting the app leaves the bridge running; the app finds it again when it opens.
