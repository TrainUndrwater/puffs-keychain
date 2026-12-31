# Mac companion

Collects recordings from the keychain over Wi-Fi, transcribes them **on
your Mac** with whisper.cpp, and writes Markdown:

```
<vault>/Notes/2026-12-08 091503 Voice note.md   one file per BOOT-button note
<vault>/Daily/2026-12-08.md                     always-on transcripts, one section per clip
~/Puffs/audio/2026/12/*.wav                            the original audio, kept
```

`vault` is a folder of its own, `~/Documents/Puffs` by default, meant to be
a dedicated Obsidian vault: in Obsidian choose "Open folder as vault" and
pick it. Everything The Puck writes lands there. To use a subfolder of a vault
you already have instead, point `vault` at it and set `"folder": "Puffs"`.
The path lives only in `~/.config/puffs/config.json`, which is never
committed. Files are only deleted from the keychain after both the audio
and the Markdown are saved on the Mac.

## Setup (one time)

```bash
brew install whisper-cpp
mkdir -p ~/Puffs/models
curl -L -o ~/Puffs/models/ggml-base.en.bin \
  https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-base.en.bin
mkdir -p ~/.config/puffs
cp config.example.json ~/.config/puffs/config.json
open -e ~/.config/puffs/config.json   # set token (same as firmware) and vault path
```

`base.en` (~150 MB) is fast and good for English. For better accuracy,
download `ggml-small.en.bin` or `ggml-large-v3-turbo.bin` the same way and
update `model`.

## Run

Plug the keychain into USB power (it joins Wi-Fi only while charging, by
default), then:

```bash
.venv/bin/python puffs_sync.py --once     # one pass
.venv/bin/python puffs_sync.py     # keep running, checks every 60 s
```

While it syncs, the critter shows its "thinking" bubbles.

## What ends up in Markdown

Everything is backed up to the vault by default:

* **Notetaker recordings** (the Notetaker screen):
  `Notes/<date time> <title>.md` with a meeting summary, decisions, action
  items as checkboxes, then the full transcript. Each one is also linked
  from that day's page.
* **Always-on recordings:** transcripts, by time, in `Daily/<date>.md`.
  Clips with no speech in them get no text, but their audio is kept in
  `~/Puffs/audio`.
* **Quick asks to Claude:** each question and answer in
  `Conversations/<date>.md`, plus one line each in `Log.md`.
* **Mac jobs:** start and finish lines in `Log.md`.

The original audio of every recording stays in `~/Puffs/audio`.

## Meeting summaries

Only notetaker recordings get a summary, since that's the button you press
for a meeting. Always-on audio never does. After the transcript is ready,
Claude (`claude-opus-5-5`) writes a title, a few bullet points, decisions
and action items with owner and due date when someone said them. Only the
transcript text is sent to Anthropic, never audio. It uses the same
sign-in as the bridge (`ant auth login`, or `ANTHROPIC_API_KEY`).

* Notes under 60 words are kept as-is (`summary_min_words`).
* No internet or not signed in: the note is still saved with its
  transcript, just without a summary.
* `"summarize": "off"` turns it off. `summarize_cmd` swaps in a local
  model instead, for example
  `"summarize_cmd": "ollama run llama3.2 'Summarize this as bullet points:'"`.

## Talk to Claude (milestone 5)

`puffs_bridge.py` lets you press the keychain's top button, ask a question
out loud, and hear Claude's answer while it appears in Messages. Your Mac does the
speech work: whisper.cpp turns your voice into text. Only the text of your
question goes to Anthropic. The voice is made on the Mac and plays through
the keychain's speaker (`CONFIG_PUFFS_SPEAKER`, on by default).

To keep quick asks fast, the question streams to the Mac while you're still
talking. As soon as whisper has it, the keychain shows what it heard (with
"um"s trimmed) while Claude thinks. The answer then plays a sentence at a
time, so you hear the first sentence before Claude has finished.

Claude answers in a fixed shape the keychain understands: what to **say**,
one short line to **show** (like "Added to Christmas list"), which pose to
strike (**state**: idle, saved, working or weather) and whether it's
**done**. The instructions are the same every time, so they're cheap. When
something was saved, The Puck hops and chimes. When a job you started with
`puffs_bridge.py run` finishes, The Puck tells you without being asked. Every
exchange is also listed in `<vault>/Log.md` for a look back at the day.

```bash
python3 -m venv .venv && .venv/bin/pip install --require-hashes -r requirements.txt
ant auth login            # or: export ANTHROPIC_API_KEY=...  (Claude Console account)
.venv/bin/python puffs_bridge.py   # a first test; after that the Mac app runs it
```

Then in `firmware/config/secrets.cfg` set
`CONFIG_PUFFS_BRIDGE_URL="http://<your-mac>.local:8765"` (your Mac's name is
in System Settings > General > Sharing > Local hostname) and flash
`./flash.sh 5`. The first time, macOS may ask whether Python can accept
incoming connections: allow it.

Choose how Claude answers with `"brain"` in config.json:

| brain | What it does | Needs |
|---|---|---|
| `"api"` (default) | Straight to Claude. Fast, for questions and chat. Remembers the last 15 minutes. | Claude Console sign-in (`ant auth login`) or API key; usage is billed per question (fractions of a cent) |
| `"claude-code"` | Claude Code working inside your `vault` folder, so "back this up to Obsidian" or "add milk to my shopping list" actually edits files. File tools only, no shell commands. | Claude Code installed and signed in |

### The voice (Chatterbox Turbo)

The Puck speaks with Chatterbox Turbo, run on the Mac with Apple's MLX
(`chatterbox_server.py`, port 8768, 127.0.0.1 only). Kokoro
(`kokoro_server.py`, `.venv-tts`) stands in while it loads and is the
fallback, then the Mac's `say`. Set `"tts": "chatterbox"` in config.json.

Install, all pinned, every file hash-checked:

```bash
cd companion && /opt/homebrew/bin/python3.12 -m venv .venv-voice
.venv-voice/bin/pip install pip==26.3.1
.venv-voice/bin/pip install --require-hashes --only-binary=:all: -r requirements-voice.txt
```

The weights (safetensors only) go in `~/Puffs/voice-models` (a Hugging Face
cache): `mlx-community/chatterbox-turbo-fp16` at commit `b2d0a13aa7cf`
and `mlx-community/S3TokenizerV2` at `e0c9886f0e1c`, about 3.5 GB. Check
each file's sha256 against the one Hugging Face lists before first use.
The server only ever reads them offline.

Voices: Juniper is the model's own voice (or `juniper.wav`, if present).
The others copy a 7-10 s clip in `~/.config/puffs/voices/<id>.wav` (not in
git): Puffs, Marcus and Theo were described in words to Qwen3-TTS. None is a
copy of a real person. Bedtime whispers reliably only when the voice copies
a whispered clip, so `<id>-whisper.wav` (made by Chatterbox itself in that
voice) is used for any piece that starts `[whispering]`.

Speaker EQ (`speaker_eq.py`, config `"speaker_eq": "keychain"` or `"off"`):
every piece is high-passed at 170 Hz (the tiny speaker can't play lower),
given "virtual bass" (harmonics the ear reads as bass), warmed around 350 Hz,
trimmed at 3.2 kHz and above 6.5 kHz, then levelled to -19 dBFS speech with a
soft limiter at 0.42 (the keychain doubles it). Tune with
`"speaker_eq_gains"`, e.g. `{"warmth_db": 5, "target_dbfs": -18}`. After the first piece of a reply, sentences go to
the voice in pairs so the intonation flows, with a 150-350 ms pause after each.

Each reply carries a `tone` (neutral, happy, excited, calm, bedtime). Claude
may put one of `[laugh]` `[chuckle]` `[sigh]` `[gasp]` in what it says;
bedtime adds `[whispering]`. Tags are stripped from the screen, the chat
and the logs. Memory: 3-5 GB while loaded; it unloads after
`"chatterbox_idle_minutes"` (10) with no asks, and each ask warms it again.

Other settings: `"voice"` picks a macOS voice (`say -v '?'` lists them),
`"api_model"` picks the model (`claude-opus-5-5` by default).
Every exchange is logged to `<vault>/Conversations/YYYY-MM-DD.md`.


### Live captions and typed-out replies

While you hold the button, the question streams to the Mac as you speak.
About once a second the bridge runs whisper on what it has so far, and the
keychain shows that in your chat bubble. It stops the instant you let go,
so the final transcript isn't slowed down. Each spoken sentence of the
answer is sent with its text and length, so the reply types out on screen
in step with the voice. The voice plays from the keychain's own speaker;
the Mac only makes the audio (16 kHz, about 32 KB a second, a sentence at
a time, over your home Wi-Fi). If Claude uses a tool (the `claude-code`
brain reading your vault, say), the critter shows its laptop until it talks.

## What The Puck can do on your Mac (api brain)

With `"brain": "api"`, Claude can use these while it answers. All of them
run on this Mac (puffs_tools.py). Only web search runs at Anthropic.

| Ask something like | What happens | Setting |
|---|---|---|
| "What did Dana say about Friday?" | Searches and reads your vault: notes, past conversations, daily transcripts | on by default |
| "Add that to my notes about the trip" | Adds to or updates a note (it reads it first and keeps the rest) | on by default |
| "Add a Lego set to the Christmas list" | Checklists in `Lists/<Name>.md` | on by default |
| "Draft a reply to Dana saying Friday works" (add "from my work email" to pick an account) | One draft per conversation in `Drafts/`, revised in place when you ask for changes. Never sent. | `"mail_accounts"` to also put it in Gmail's or Fastmail's Drafts folder (see below) |
| "What's on my calendar tomorrow?" | Reads Calendar.app (or `icalBuddy` if installed) | `"calendar_days"` (default 7) |
| "When does the hardware store close?" | Web search, at most `"web_searches"` (default 2) per question | `"location"` for local results; `0` turns it off |

* **Your style:** Put your writing rules in `Style.md` in the vault (for
  example "Short sentences. No exclamation marks."). Claude follows them in
  drafts and answers. Change the file name with `"style_file"`.
* **Through Obsidian instead of the folder (optional):** Install the
  Obsidian *Local REST API* plugin, then set
  `"obsidian_api": {"url": "https://127.0.0.1:27124", "key": "<the plugin's API key>"}`.
  The tools then work on whichever vault Obsidian has open (Obsidian must
  be running). Drafts and the style note stay in the Puffs folder.
* **Calendar permission:** The first time, macOS asks whether Terminal (or
  whatever runs the bridge) may use Calendars. Say yes.
* **Mail accounts (Gmail and Fastmail, as many as you like):** list them
  in `~/.config/puffs/config.json`. Addresses and tokens live only there.

  ```json
  "mail_accounts": [
    {"name": "personal", "provider": "gmail",    "address": "you@example.com"},
    {"name": "second",   "provider": "gmail",    "address": "other@example.com"},
    {"name": "home",     "provider": "fastmail", "address": "you@example.org", "token": "<API token>"}
  ],
  "mail_default": "personal"
  ```

  * Say which account in the ask: "from my second email", or a piece of the
    address. Without one it uses `mail_default`, and a revision stays in
    the account the draft is already in.
  * One draft, always: a revision replaces the draft in place. Moving it to
    another account deletes it from the first.
  * If an account can't be reached, the draft still lands in the vault and
    Claude says so.
  * Check them all, without making a draft: `python3 puffs_mail.py check`.
* **Fastmail token:** Fastmail > Settings > Privacy & Security > API
  tokens, with mail access. It goes in that account's `"token"`. The old
  `"mail_drafts": "fastmail"` + `"fastmail_token"` settings still work.
* **Gmail, the quick way (app password):** turn on 2-Step Verification,
  make an app password at myaccount.google.com/apppasswords, and put it in
  that account's `"app_password"`. The Puck then saves drafts over IMAP. Simpler,
  but an app password opens the whole mailbox (the Google Cloud way below
  is drafts-only). Revoke it on the same page.
* **Keep these secrets in the macOS Keychain (recommended):** write
  `"keychain"` as the account's `"token"` or `"app_password"` and run
  `python3 puffs_mail.py keychain-set <account name>`; it asks for the
  secret without showing it and stores it under the Keychain service
  `puffs-mail`. The bridge reads it at start. To rotate, run the same
  command with the new secret, then choose Restart from the Puffs menu bar app.
* **Gmail, the drafts-only way (Google Cloud app) (once per Mac, then once per account):** no packages to
  install. The Puck asks Google only for `gmail.compose` (make and change
  drafts), and it never sends them. The one exception is a picture you ask it to
  email: it goes to you (`mail_me`) or to people on your own list
  (`mail_send_to`: name, aliases, address), and is a draft for anyone else.
  To you it is put straight in your own inbox. To someone on the list it is
  sent through Fastmail with the app password kept for calendar replies
  (`python3 tools/puffs_caldav.py setup`; it needs mail and calendar access).
  That password sends pictures to that list and nothing else; without it, or
  if Fastmail refuses it, the picture is a draft.
  1. Go to [console.cloud.google.com](https://console.cloud.google.com),
     make a project (any name, like "Puffs"), and turn on the
     **Gmail API** (APIs & Services > Library).
  2. **Google Auth Platform > Branding:** app name "Puffs", your email as
     support and developer contact.
  3. **Audience:** External. Under test users, add every Gmail address you
     listed.
  4. **Data Access > Add or remove scopes:** add
     `https://www.googleapis.com/auth/gmail.compose`.
  5. **Clients > Create client > Desktop app.** Download the JSON and save it
     as `~/.config/puffs/gmail-client.json`.
  6. For each Gmail account: `python3 puffs_mail.py login personal`. A
     browser opens. Pick that account and allow it. Google warns the app
     isn't verified, which is expected for your own app: choose
     *Continue*. The sign-in is saved to `~/.config/puffs/gmail-<name>.json`,
     readable only by you.
  * **Weekly sign-in:** while the app's Audience says *Testing*, Google ends
    the sign-in after 7 days, and Claude will say "Gmail sign-in expired".
    Run the login again. Pressing **Publish app** under Audience (it stays
    unverified and only you use it) makes it last, when Google allows it.
  * To remove access: myaccount.google.com/permissions, then delete the
    `gmail-<name>.json` file.
* **Turn it all off:** `"tools": false`.

## Show Mac jobs on the keychain

Wrap any long job so the critter shows "working" (a circling arc, or the
laptop pose with hi-fi sprites) until it finishes:

```bash
.venv/bin/python puffs_bridge.py run --name "Sorting notes" -- ./my-script.sh
```

The bridge must be running. The keychain checks `GET /status` every few
seconds while it's on Wi-Fi. Each time it does, the bridge writes the
keychain's address to `~/.config/puffs/board_ip`, so the tools in `tools/`
can still find it when `puffs.local` doesn't resolve on the Mac. Weather and the morning suggestion will come
through the same call.

## Weather (Apple Weather, through a Shortcut)

The bridge asks Apple Weather on your Mac every 30 minutes, so no new
weather service is involved. The keychain shows rain (and the umbrella pose
with hi-fi sprites), tapping the screen shows the temperature, and Claude
knows the weather when you ask about it. After a weather question, the
keychain also shows it on screen.

Make the Shortcut once, in the Shortcuts app on your Mac:

1. New shortcut, name it exactly **Puffs Weather**.
2. Add **Get Current Weather** (Current Location). Allow location access when asked.
3. Add **Dictionary** with these keys, each set to the Current Weather
   variable with the matching detail picked: `condition` (Condition),
   `temp` (Temperature), `high` (High), `low` (Low), `rain` (Precipitation Chance).
4. Add **Stop and Output**, set to the Dictionary.

Check it from Terminal:

```bash
shortcuts run "Puffs Weather" --output-path /tmp/w.txt; cat /tmp/w.txt
```

The bridge prints the weather when it starts. To turn weather off, set
`"weather_cmd": ""` in `~/.config/puffs/config.json`.

## Today's suggestion (from your morning brief)

The keychain shows one line from `<vault>/Today.md` when you tap the
screen, as long as the file was written today. Have your morning brief in
Claude write that line, so no other service is involved.

## Test

```bash
python3 -m unittest discover -s tests
```

These run a full sync and a full spoken question against fakes, so you
can check changes without the hardware.
