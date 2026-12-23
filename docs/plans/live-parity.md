# Live GPT voice against the Claude path

21 December 2026. From reading the code only: no calls were made and nothing was tried on Puffs. Line numbers are from the commit that adds this file. Paths are in `firmware/main/` unless they say `companion/`.

**Same** means the same rule holds. **Different** means it works another way, on purpose or for now. **Missing** means it isn't there.

| Rule | Claude path | Live path | Now | Fix or owner |
|---|---|---|---|---|
| Talk button and home mic start it | main.c:1104, home_mic.c:36 | main.c:1128 | Same | Fixed here: with GPT on, both start a call |
| Hands-free follow-up after an answer | main.c:1976 | live_chat.c:24 | Different | The mic is open for the whole call, so there is no follow-up window |
| "Hey Puff" starts a question | main.c | main.c, live_chat.c | Same | Fixed: with GPT on it starts a call, which ends after 12 s if nobody speaks |
| Nothing shown on home | main.c:1250 | live_chat.c:37 | Same | Fixed here: words only go into Messages |
| Leaving Messages cancels everything | main.c:2042 | live_chat.c:72 | Same | Fixed here: it hangs up, which also stops the cost |
| Record any time, up to 4 waiting | take_queue.h:11 | none | Different | A call hears you all the time, so nothing queues |
| Talking over Puffs interrupts | main.c:1093 | companion/puffs_live.py, STYLE | Different | OpenAI decides. Cut-ins are now counted in the log |
| A mic press interrupts Puffs | main.c | live_chat.c, live_chat_again | Same | Fixed: a press while it speaks silences that answer, and any other press ends the call |
| Playing a video stops speech | watch.c:350 | watch.c:351 | Same | Fixed here: the call ends |
| Tell Puffs on a video | main.c, EV_CHAT_TAP | live_chat.c, live_chat_press | Same | Fixed: the call is about that video, if the Mac allows it. Ask on any other alert too, once the owner allows mail in calls (voice_private) |
| Video folds into its card above the waveform | nav.c:3450 | none | Missing | Same reason as Tell Puffs |
| Voice strip and its levels | voicechat.c | voicechat.c, voicechat_live | Same | Fixed: up for the whole call, moving with whoever speaks. Its button hangs up |
| White mic while pressed | home_mic.c:49 | the same button | Same | |
| Start and end chimes | main.c | live_chat.c | Same | Fixed: the start chime is at the press, and words said while it connects are kept and sent |
| Your words and the answer as growing bubbles | nav.c:3896 | nav.c:3944 | Same | Fixed here. A long answer continues in a second bubble |
| Voice message folds into your bubble | voicechat.c:533 | none | Missing | Goes with the voice strip |
| Kept in Messages' history on the card | nav.c:4033 | live_chat.c:43 | Same | Fixed here |
| The Mac remembers recent turns | companion/puffs_bridge.py, Brain.history | companion/puffs_live_memory.py | Same | Fixed on the Mac: up to 15 minutes, with voice_personal on |
| Alert taps and music turns as context | companion/puffs_bridge.py | none | Missing | Live-voice thread |
| Answers in chat, no background jobs | main.c:988 | live_chat.c | Same | |
| Silent: no sound | talk.c:394 | live_chat.c:30 | Same | Fixed here: with Silent on, a press asks Claude and the answer is text |
| Silent switched on during a call | main.c | live.c | Same | Fixed: it ends the call and says why |
| Quiet hours | sounds follow Silent, not the clock | the same | Same | |
| Text ticks as words appear | nav.c:2755 | the same code | Same | |
| Error notes and buzz | main.c | live_chat.c | Same | Fixed |
| Error and offline messages | nav.c:4051 | live_chat.c:82 | Same | Fixed here. With no Wi-Fi a press goes the usual way, with its usual message |
| Length limits | long questions are sent in pieces | live_logic.h:23 | Different | A call ends after a quiet minute, or after ten minutes |
| Monthly limit | companion/puffs_budget.py | companion/puffs_live.py, ledger | Same | Separate limits |
| No dot, doze or nap mid-call | main.c | main.c:429 | Same | |
| Messages doesn't close itself | nav.c:4185 | the same place | Same | Fixed here |
| No updates or clip fetches meanwhile | ota.c:331 | the same place | Same | Fixed in a4fe597 |
| Log lines | battery.log | live.c:263 | Same | Fixed here: times, memory, gaps, cut-ins and the reason it ended. No words |
| Frame rate during a call | use_log.h | voicechat.c, meas_end | Same | Fixed: the strip logs its frame rate at the end of the call |

## Still open

1. The voice message doesn't fold into your bubble: a call has no send moment.

## Live Messages (owner's mock-up, approved 21 Dec 11:14 AM)

- The waveform rises from the bottom at the press and Messages slides up behind it. It stays for the whole call: no
  arrow, an orange button with a white square that hangs up, and the bars are warm (#F2C894) while Puffs speaks.
- Your words fill a faint bubble (60 %). After 0.9 s without new ones it turns solid and the chat floats up 18 px on
  the shared curve. Words within 2.5 s still belong to that message; later ones start the next. An answer also ends it.
- OpenAI sends no "turn over" event over the Mac's link, so the pause is measured from when your words arrive.
- Messages ends just above the waveform, so a long answer never runs behind it. After a hang-up the waveform slides away and "Call ended • m:ss" stays.
- battery.log: "live call screen: N fps" for each call; fps_report.py lists it.
