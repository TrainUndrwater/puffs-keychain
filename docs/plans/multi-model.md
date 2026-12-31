# Claude or GPT for all of Puffs, with the Mac as its home

21 December 2026. The owner's direction: support more than one model, with one main switch, and keep private things on the Mac.

## The main switch

Every model call goes through `companion/puffs_llm.py`. With GPT chosen, it takes the same call, sends it to OpenAI's Responses API and answers in Claude's shape, so each feature stays one piece of code. The choice is kept over restarts (`puffs_model_switch.py`). It can be changed by voice ("switch to GPT"), in the Mac app, or with `POST /model?use=gpt|claude`. `/status` tells the keychain which one is on (`"model"`).

| What Puffs does | With Claude | With GPT |
|---|---|---|
| Regular talking, with its tools | Sonnet | GPT-6.2 Sol |
| Mac jobs, web watches, doing a watch's step | Sonnet | GPT-6.2 Sol |
| Mail sorting, Tell Puffs wording | Haiku | GPT-6 Luna |
| Looking at camera pictures | Haiku | Stays on Claude until `gpt_pictures` is on (then Luna). For both, the face check runs on the Mac first: family pictures aren't sent unless they ring the doorbell, and no picture is if the check fails |
| Summaries of recordings (`puffs_sync.py`) | Opus | Stays on Claude: it runs on its own, outside the bridge |
| The talk button | The Mac listens and speaks, Claude answers | A GPT-Live call |

- GPT can only be chosen when `voice_personal`, `voice_cameras` and `voice_private` are all on, as it then sees the same things as live voice.
- It uses the live voice API key and the same $15 month. Claude's own $15 month doesn't count while GPT is on.
- Not tried with a real OpenAI call yet. The first things to check are how fast the answer starts (Puffs gives up after 5 seconds) and whether it follows the JSON and tone rules as well as Claude does.

## Next

1. **One switch, not two** (owner, 21 Dec 11:24 AM: "GPT entirely via the cloud, or MacBridge plus Claude"). The rules:
   - The choice lives on the Mac. The Mac app, the keychain's Voice page and saying it all change that one choice. The keychain keeps a copy (`gptvoice`) so it knows what to do before the Mac answers.
   - Keychain: a tap sends `POST /model?use=gpt|claude` and moves only once the reply's `now` says so; otherwise it shows `say`. When `/status` has a different `"model"`, the copy follows it. An older Mac sends no `"model"`: keep the copy.
   - First time only: a keychain that already had GPT on sends `use=gpt` once, so the update doesn't switch it off.
   - With GPT on, talk starts a GPT-Live call and everything else goes through `puffs_llm`. With Claude on, talk is recorded and answered as before.
   - "Switch to Claude" works inside a call too (`use_claude`), from the next press.
   - The names on the keychain: **Mac + Anthropic** and **OpenAI** (owner, 21 Dec 12:43 PM; Mac + Claude and GPT before).
   - What "entirely via the cloud" can't mean yet: with GPT on, the sound, voice and thinking are OpenAI's, but the Mac must still be on. It starts each call and has the notes, mail, cameras and lists. That is by choice: see the last section.
2. A Mac app that isn't built around one company: keys and limits for both, side by side.

## The Mac stays the home for private things

Decided by the owner, 21 Dec 11:26 AM: "I'd rather keep things Mac local, even if it's small, instead of moving all this stuff to cloud." So there is no cloud service in the plan. Sign-ins, keys, notes, mail, calendar, lists and cameras stay on the Mac, and the Mac has to be on, with either model. What a question needs still goes to the chosen model's company.

What's left is making the Mac side need less looking after:

1. **The weekly Google sign-in for the cameras.** It lasts 7 days while its Google project is in Testing. Publishing the project ([CAMERAS.md](../CAMERAS.md), step 2) should end that.
2. **The Claude sign-in** (`ant auth login`) has to be renewed now and then. An API key in the Keychain, as OpenAI has now, wouldn't.
3. **Sonos** stays on the home network, where it already works without a sign-in.
