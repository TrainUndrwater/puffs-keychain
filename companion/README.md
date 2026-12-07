# Mac companion

Collects recordings from the keychain over Wi-Fi, transcribes them **on
your Mac** with whisper.cpp, and writes Markdown:

```
<vault>/Puffs/Notes/2026-12-08 091503 Voice note.md   one file per BOOT-button note
<vault>/Puffs/Daily/2026-12-08.md                     always-on transcripts, one section per clip
~/Puffs/audio/2026/12/*.wav                            the original audio, kept
```

Point `vault` at your Obsidian vault and the notes show up there
directly. Files are only deleted from the keychain after both the audio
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
python3 puffs_sync.py --once     # one pass
python3 puffs_sync.py            # keep running, checks every 60 s
```

While it syncs, the critter shows its "thinking" bubbles.

## Optional: summaries with a local model

Set `summarize_cmd` to any command that reads a transcript on stdin and
prints a summary. It's used for notes only, and is off by default. For
example, with Ollama:

```json
"summarize_cmd": "ollama run llama3.2 'Summarize this voice note as 1-3 bullet points:'"
```

## Test

```bash
python3 -m unittest discover -s tests
```

This runs a full sync against a fake device and a fake whisper, so you
can check changes without the hardware.
