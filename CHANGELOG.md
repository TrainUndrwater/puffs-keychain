# Puffs release notes

Each GitHub release in plain words, newest first. The test build is always ahead of this list.

## 1 Jan 2027 (v2027.01.01): reminders and timers, and more that works without the Mac

- **Reminders and timers:** set them by voice in a live talk with OpenAI. The Puck keeps them itself, up to 20, over a restart and with the Mac off. They don't repeat, and between 9:30 PM and 7 AM one makes a sound only if you set it for then.
- **Talks about your day:** shorter answers that notice a last or first day, and can suggest one place to go that was looked up ahead. The place's card now comes right after the words about it, and the map shows whole.
- **Wi-Fi in a talk:** The Puck doesn't change access points during a talk. After a short drop it waits, keeps your words and connects again.
- **Cameras:** the list of events, the mutes and the pause are kept on The Puck. An alert's clip loads in one go: one real alert played at 7.3 frames a second the first time through, where it used to be 1.8 to 3.2.
- **Music:** a room can be set to always start first, for a speaker that stays silent when another one leads. It's saved on The Puck.
- **The sleep clock:** brighter by day than by night, with levels of its own.
- **One OpenAI limit:** what The Puck and the Mac spend counts toward the same $15 a month.
- **Who answers:** the choice between Anthropic and OpenAI is The Puck's own setting, so it holds with the Mac off.
- **Without the Mac, with Fastmail:** change a draft, answer an invite after a clear yes, and add to or change your lists and notes.
- **Updates:** nothing installs or restarts during a talk.
- **Memory:** more of it is free during a talk.
- **Privacy:** the Mac's log no longer holds what was said or what's in your mail and calendar.
- **For developers:** the harness also watches memory after a talk, lost Wi-Fi in a talk and cards in a talk.

**Only tried in tests or practice so far:** connecting again after a Wi-Fi drop, changing drafts, answering invites, changing lists and notes, and the drive time on a place's card.

**Off unless you turn it on:** running every talk straight from The Puck, and playing music by name straight from The Puck.

**Known problems:**

- Scrolling during a talk is slow: about 11 frames a second, against about 25 outside one.
- A talk that runs without the Mac has no contacts, Gmail or web watches.
- If OpenAI's answer to the start of a talk gets lost, The Puck can't hang up that talk at OpenAI. OpenAI's own time limit ends it.
- A new Wi-Fi name or password needs a new build.
- The Mac bridge's log has no size limit.

Overall speed wasn't compared with v2026.12.31 this time.

## 31 Dec 2026 (v2026.12.31): volume on every speaker tile, quicker everywhere, a new guide

- **Speakers:** each room's tile now fills with that room's volume and shows the percent. Slide on a tile to change it, or use the one bar on top to move every room together. The separate volume screen is gone. A room that joins music already playing comes in at the group's volume.
- **Music by voice:** starts sooner, asks Sonos fewer times, and keeps trying when a speaker is slow to answer. "Play it upstairs" while it plays in one of those rooms brings the others in.
- **Music:** the volume ring can be turned at the top too. A new song's colours fade in over two seconds.
- **Now:** an event's card has a map and the drive time. This needs your own Mapbox token and your home address in your private settings.
- **Switching faces:** the faces on each side are there at once, and the one you tap opens at once.
- **Drawings:** a bar shows how far along a drawing is. A drawing you send shows as the picture itself in Messages. A still picture stays still unless you ask for movement, and a moving one that's been made is no longer lost.
- **Gallery:** opens with its first page already there.
- **The sleep clock:** the screen fades into it over one second, and a tap wakes home.
- **Brightness:** learns from the changes you make by hand.
- **Memory:** an app gives its memory back once it's closed.
- **Camera alerts:** come before an update, so an update no longer gets in the way of one.
- **Gone:** light mode and the Watch home.
- **Fixed:** home could lose its face when memory was very low. A drawing's bubble no longer turns black for a few seconds after you change it, or takes the place of the picture it was made from. The Now sheet could stop half open.
- **The guide:** now a short tour, with a page each for faces, chat, Sonos and Nest cameras. The README is up to date too.
- **Known problems, being worked on:** a slow, firm push is sometimes missed. Music can slide in unevenly when memory is short. On battery, the chip no longer naps while the time shows, so that uses more power for now.

Speed wasn't compared with v2026.12.30.2 this time: this version has only been in everyday use for a short while.

## 30 Dec 2026, evening (v2026.12.30.2): a freeze fixed, a calmer Gallery, and the bug-finding harness

A small follow-up to v2026.12.30, below, which has everything else that's new.

- **Fixed:** a freeze and restart when you pressed the talk button while Now was open.
- **Fixed:** talking right after a restart, or while Puffs changes Wi-Fi, now waits for Wi-Fi and keeps your words. They could get lost.
- **Fixed:** Puffs no longer reads a drawing's description out loud in the next talk.
- **Gallery:** a push on a drawing shows one shrink, without the white outline. Swipe down on an open drawing to go back to the grid instead of home.
- **Music:** the speaker names sit at the top, and move down a row when there's something to report.
- **Messages:** no more "Sending..." after a talk, and a short noise just before you press Stop no longer keeps the talk open.
- **For developers:** the bug-finding harness is in `tools/harness`. It reads Puffs' own log for known bugs, stutters and low memory. The README's new "Harness and logging" section explains how it works.

The speed comparison with v2026.12.27 is under v2026.12.30. It hasn't been measured again for this follow-up.

## 30 Dec 2026 (v2026.12.30): Now, force press, drawings you change by talking, more without the Mac

- **Now:** pull down on home for what matters now: a long event or a fresh alert, the weather and what's coming, the music, and brightness when you scroll up. Alerts is now an app in the drawer, with Clear all and a 6-second Undo.
- **Force press:** press harder to open more: choose a face from home, get Delete on a drawing in the Gallery, take over a speaker. The thing gives under your finger, then pops. Resting a finger never opens anything. "Push to switch" in Settings > Display brings back a plain hold.
- **Choose a face from home:** press home and it shrinks to a card. Swipe through faces and your own drawings, moving ones included, and tap one to use it.
- **Change a drawing by talking:** open a drawing, press the mic and say what to change. The picture itself is changed, turn by turn, and a moving drawing stays moving. You can email the newest one. The first one stays in the Gallery.
- **More without the Mac (with OpenAI):** calendar, reading mail, drafts and pictures by email with Fastmail, your Puffs notes, "remember that...", camera notes and rooms by name all work in a call while the Mac is asleep. Notes on the memory card are encrypted.
- **Calendar card:** tap an event on Now for its place, notes, map and drive time. The map needs your own Mapbox token.
- **Speakers:** a tile for each room. Tap to join or leave. Group volume moves in proportion, so each room keeps its share. Next and Previous never skip twice.
- **Music by voice:** a request is tried for up to a minute instead of failing at the first silent speaker, and a small card in Messages shows how it's going. Rooms you choose can be asked about before a group starts them.
- **Sleep screen:** after a minute only the clock stays, dim. On battery the screen goes fully off after 10 minutes, or 3 at night.
- **Cameras:** an alert plays full screen and goes; it no longer fills the list. A camera can always show one side of its picture. The ten-an-hour cap on motion alerts is gone.
- **Mail:** the Mac no longer checks for new mail by itself. Ask "any new email?" when you want to know.
- **Budget:** Claude's monthly limit is now $15 by default (it was $5), the same as OpenAI's.
- **Wi-Fi:** carried around, Puffs moves to a stronger access point sooner.
- **Fixed:** a freeze when tapping a drawing in the Gallery; restarts from a garbled touch-chip answer and from an update check; the mic button going missing in Messages; a call whose sound link didn't come up is now tried once more.
- **Known problems, being fixed:** after you change a drawing by talking, its bubble in Messages can be black for a few seconds, and it can take the place of the picture it was made from.
- **Good to know:** mail and calendar with the Mac off are optional. They keep two Fastmail sign-ins in Puffs' memory, without encryption. If Puffs is lost or stolen, remove both at Fastmail.

### Speed, compared with v2026.12.27

Middle values (median) from everyday use, in frames a second, without loading waits or our own tests. Before: the last builds that went into v2026.12.27, on the evening of 27 Dec. After: 29 Dec 7 PM to 30 Dec 7 PM.

| | Change | Timings, before and after |
|---|---|---|
| Opening Music | ▲ 68% (from 25.2 to 42.3) | 12 and 41 |
| Opening the app drawer | ▼ 2% (from 29.4 to 28.9), about the same | 11 and 13 |
| A camera alert sliding in | ▼ 7% (from 30.8 to 28.5), maybe a little slower* | 11 and 47 |
| Gliding between faces | ▲ 12% (from 48.1 to 53.7), not a clear gain* | 14 and 16 |

\* Six of the 11 earlier camera timings are from the next morning, on slightly newer builds. Most later face timings are from the morning of 29 Dec.

- **New, so nothing to compare:** Now opens at about 40 fps.
- **Too few timings to say:** Messages, Alerts, Settings and calls. Scrolling Messages may be slower (from 21.4 to 13.3, on 14 and 9 timings), and we're looking into it.
- **Not compared:** memory in a call, crashes and battery life, because the two periods weren't alike.

_Corrected on 30 Dec: the table first published here mixed our own test runs with everyday use._

## 27 Dec 2026 (v2026.12.27): music in several rooms, one-tap Stop, more free memory, steadier calls

- **Music by voice, in several rooms:** ask for a playlist, album, song or artist and name one room, a few rooms, or "everywhere but" one. A group you name is kept for next time. Music asked for in a call keeps going after you close Messages, and home shows where it's starting.
- **Sonos volume:** hold anywhere on the ring and slide to change the volume; a short buzz marks the hold. Swipe down on the volume screen to go back to the player.
- **One-tap Stop:** one press of Stop ends what Puffs is doing in a call, at once: the bar goes, and the mic and speaker go quiet.
- **Much more free memory:** about 2.5 MB free after start, because screens and pictures are made when you open them and given back when you close them.
- **Smoother Faces switcher and Messages:** the Faces switcher moves at about twice the frame rate as you glide through the faces, and Messages and the talking bar's waveform run smoother.
- **Steadier calls:** a call waits a moment for memory instead of failing, and keeps up to 8 seconds of what you say while it connects.
- **Better Wi-Fi switching:** Puffs looks for a stronger access point while you carry it and after you put it down, and a "Weak Wi-Fi" note shows when the signal stays poor.
- **Updates keep the face on screen:** the face keeps playing on home during an update.

## 27 Dec 2026: Puffs has its own characters

- **Four characters:** Pip the penguin, Juniper the hare, Finn the orca and Ollie the otter replace the older ones in every picture. Pip is the icon of the Faces app and the Mac app.
- **The guide moves:** the characters play on its screens, and two chats arrive message by message. Clips pause off screen, and stay still if your device asks for less motion.
- **Cleaned up:** the older character art, its generator and old mockups are out of the repository.
- **Art license:** the code is still MIT. The characters are all rights reserved (ART-LICENSE.md).

## 26 Dec 2026 (v2026.12.26): voice notes, Tell Puffs, Sonos rooms and volume, steadier calls and memory

- **Voice notes:** a new Notes app in the drawer records an idea, a list or a whole meeting, or say "take a note" in a call. The recording stays on Puffs' card until your Mac has it; if the Mac is asleep, Puffs tells it a note is waiting as soon as it answers again. The Mac turns it into text, writes a title, summary and to-dos, and sends the page back to Puffs, where you can tick the to-dos off (they're ticked on the Mac too). Ask about your notes in chat any time. A long meeting dims the screen to a big clock, and a touch lights it again.
- **Tell Puffs:** Stop during an answer now sends what you said instead of hanging up, and the answer finishes. "Sending..." goes away as soon as the answer starts. When you tell Puffs about a camera alert, the whole of what you said is kept in the alert's note, even if you press Stop while it is still looking, and Puffs says which alert it saved it to.
- **Sonos rooms:** tap the room name on Now playing to choose which room or group Puffs controls.
- **Sonos volume:** a ring around the edge of Now playing is the volume; drag along it to change it. A tap or a pull down never changes it. In Music, the side buttons step the volume, and they talk and rest again as soon as Music closes. The Volume panel shows every speaker's own level.
- **Sonos limits:** every room stops at 45%, and any room can be given its own limit, up to 60%, in the Mac's settings. In a group, each speaker keeps its own limit, and a speaker someone set higher in the Sonos app is never turned down by Puffs going louder.
- **Calls:** when no words came through, Puffs asks you to say it again in the voice's own words. A drawing asked for as a call ends is still drawn, never twice, and the next call knows about it. The talk carried in from before is context only, never a new request.
- **Drawings:** the waiting bubble shows in Messages from the start, the picture lands once, and an animated drawing plays in the Gallery when opened.
- **Cameras:** any motion can now make an alert (deliveries only is still a switch). A burst from one camera is one alert, motion alerts are capped at 10 an hour, and Today lists what "deliveries only" held back. A clip closes only after it has played through.
- **Find any music:** experimental and off by default.
- **Memory:** big picture buffers are handed between faces, clips and drawings instead of freed and made again, so a face, a clip and a full-screen drawing fit together more often. A new face opens before the old one goes, so home is never blank.
- **Vibration:** a buzz that runs past its length is now cut off, and the log records why.
- **Swipe down:** a swipe that starts at the top of the screen closes the drawer or any app however far its list is scrolled. On the list itself it still scrolls first.
- **Fixed:** a freeze when the memory card was slow while a clip played; a crash when picking a face; screenshots that could restart Puffs.
- **On the Mac:** the menu bar app keeps the Mac awake while the bridge restarts and brings a stopped bridge back in about 2 seconds.

## 23 Dec 2026: drawings that move, Faces, smoother Gallery

- **Drawings that move:** ask Puffs to draw something moving (dancing, waving, animated) and it makes a short looping animation. It takes about a minute and a half to prepare. It plays in Messages, full screen and in the Gallery, where it carries a play badge. Claude, GPT and live calls all know Puffs can do this, and offer to draw a still picture again, moving.
- **Face profiles:** each face can have its own line of settings on the Mac (size, position, how it meets the clock), and Puffs picks up changes by itself. Faces now stay in their own place when you switch between them, even when memory is tight.
- **Home always has a face:** if memory is too tight for a face's usual buffers after a camera clip, Puffs keeps the face on screen with one buffer instead of leaving home empty. The face that's showing can't be hidden from under it.
- **Clips in tight memory:** camera clips and moving drawings shrink to fit when memory is tight, instead of staying on their still picture.
- **Gallery:** swiping between drawings is smoother. Each one is shown at full size, the drawings either side are ready before you swipe, and opening one grows it from its tile. Gallery, Music and Cameras share one carousel, so a swipe feels the same everywhere.
- **Faces:** the Characters app is now Faces and shows up to 24. Each face can be one loop that plays at its own speed and dims when Puffs sleeps. Wide faces are scenes that stand on the bottom edge of the screen and overlap the clock, and every face keeps its proper size and position.
- **Switching faces:** picking a big face no longer falls back to the old one when memory is tight. Puffs makes room first, tries again for a few seconds, and tells you if it still doesn't fit.
- **Recordings:** the Mac collects them every 10 minutes and warns in its log when they start piling up, so they don't pile up on the memory card.
- **Fixed:** a freeze that could restart Puffs over and over when the memory card was slow. Puffs now starts with a simpler face after a freeze, so Wi-Fi, the Mac and updates still come up.
- **Screenshots:** Puffs can take a screenshot of a named screen and send it to the Mac, and one is taken after every update.
- **Fastmail calendar:** setup finds your calendar account (it used to fail with "PROPFIND 404").
- **Drawer:** when you rearrange apps, the icons wiggle side to side.

## 22 Dec 2026: Gallery, rearranging apps, places on a map

- **Gallery:** a new app in the drawer keeps every drawing Puffs makes for you, three across with no gaps, newest first. Tap one to grow it to full screen, swipe sideways for the next, swipe down to put it back.
- **Rearrange the drawer:** hold an app until it buzzes and every icon wiggles with its name. Drag one to a new spot, and tap Done when you're finished. The order is kept.
- **Places:** when Puffs talks about a place, a card shows it on an Apple map with the drive time, and a tap shows a QR code for directions on your phone.
- **Scrolling:** long lists show a scroll bar that follows the round edge of the screen.
- **Camera alerts with the Mac off:** they still reach Puffs.
- **Messages:** Silent now looks just like a turn with sound, there's more room between bubbles, and a drawing keeps its picture when you scroll back or open it.
- **Music:** Sonos volume from Puffs stops at 35%.
- **Calendar invites:** Accept and Decline answer the invite on your Fastmail calendar instead of writing a mail (one sign-in on the Mac first).
- **Security:** requests between Puffs and the Mac are signed, and the link key was replaced with a new one.
- **Speed:** the end of a scroll redraws only the bottom of the screen, and Puffs's debug log runs eight times faster, so it holds up drawing less.

## 21 Dec 2026: talk live with GPT, or stay with Claude

- **Live voice:** choose GPT in Settings > Voice and a press starts a live call. Puffs listens the whole time, so there's no send button. Pause and your words float up as a message, talk over it to cut in, and tap the blue button to hang up. It needs your own OpenAI API key.
- **One switch:** Mac + Claude or GPT, on Puffs, in the Mac app, or by saying "switch to GPT". It changes who answers, sorts mail and describes camera alerts. Summaries of recordings stay on Claude. Camera pictures go to GPT only if you allow it.
- **What goes where:** with Mac + Claude, your voice becomes text on your Mac and only text goes to Claude. With GPT, live sound goes to OpenAI during a call. With either one, what a question needs from your notes, mail or cameras goes to the model you chose.
- **Limits:** Claude and GPT each stop at their own monthly limit, $5 and $15 unless you change them.
- **Voice settings:** pick between the Mac's voices and GPT's, and tap a GPT voice to hear it say hello.
- **Battery overnight:** on battery, the screen turns off from 10:30 PM to 7 AM, and Puffs checks in with the Mac once an hour. The speaker's chip is now off during the green dot too.
- **Questions:** record again while Puffs is still working, and it answers in order. Long questions are saved in pieces as you talk, so they aren't cut off when memory is tight.
- **Messages and Alerts:** they slide up on the same curve as your voice message, open sooner, and have one grab bar.
- **Cameras:** clips really play now (they ran at under 2 frames a second), Tell Puffs on a video moves it into Messages, and Today and Settings slide side by side.
- **Music:** album covers load sooner.
- **Feel:** every button tap buzzes, plugging in purrs, and Click volume has more room at the quiet end.
- **Fixed:** a memory leak of about 13 KB an hour while resting on the charger.

## 20 Dec 2026: smoother Alerts, green-dot naps

- **Alerts:** scrolling is much smoother: about 27–30 fps, up from 17. The cards are solid, each alert's words are drawn once instead of every frame, and the list is kept as it is when nothing on it changed.
- **Alerts opening:** the list is made ahead while you're on home, so a pull starts at once without a stutter. The status bar at the top stays still while you pull Alerts down and push it back up.
- **Battery:** on battery, the green dot naps between checks with Wi-Fi off, about 97% of each minute. A pick-up, a touch or a button wakes it.
- **Rest screen:** the second and third z sit a little lower and to the left.
- **Logs:** the keychain's battery log now lands in `~/Documents/Puffs/Logs` on your Mac, next to the rest of Puffs.
- **Testing:** a light screen test runs over Wi-Fi with no cable, including the camera player. It never taps, plays a sound, speaks, or clears an alert, and a touch stops it at once.

## 19 Dec 2026, evening: UI v2, pull-down Alerts, faster everything

- **Look:** a new UI v2 option (Settings > Appearance): a big clock face behind your pal, a slim status line for alerts and battery, a voice strip that shows your voice as you talk, and round mic and Sonos buttons on home. The mic in Messages is frosted glass, and buttons show a soft press.
- **Alerts:** pull down anywhere on home to open them. The list follows your finger and springs open or shut like the Apps drawer, and it's smoother. A stray tap while it moves no longer opens a card.
- **Messages:** built ahead of time, so it opens at once and scrolls faster. It sits at the bottom like iOS.
- **Rest screen:** a big Z joins the small z's, and they all drift more smoothly.
- **Cameras:** one full-screen player that follows your finger when you swipe it away, sharper clips that fill the round screen, and a clear "No picture this time" when a camera sends nothing.
- **Guide app:** a new tile in the Apps drawer shows a QR code for the Puffs guide.
- **Feel:** swipe up to close only from the bottom edge, so scrolling never closes a screen by mistake. Plugging in plays a short "powering up" buzz.
- **Memory and speed:** more memory free, Settings opens without a pause, and taller draw strips make Messages and Settings about 10% smoother.
- **Battery:** on battery, a resting keychain deep-sleeps at 10% (was 5%). On the charger it only rests.
- **Flashing:** updates go over Wi-Fi, with automatic rollback if a new build fails, and the keychain sends its own battery log to the Mac.

## 19 Dec 2026: Nest cameras, Puffs for Mac, security

- **Cameras:** Nest camera alerts come in full screen with a short clip, then slide into the alert stack. A new Cameras app, Tell Puffs (teach it who's who), sharp stills, clips kept on the SD card for 48 hours, and quiet hours at night.
- **Mac:** Puffs for Mac, a menu bar app that starts, stops and restarts Puffs and turns features on and off.
- **Security:** fixes from the security audit. The Mac side and the voices run in a macOS sandbox, sign-ins live in the Keychain, every Python package is pinned and hash-checked, and the home link is signed and sealed.
- **Budget:** Puffs stays under $5 a month. Mail and to-do sorting use Haiku, and it stops at the month's limit.
- **Battery:** the mics and speaker amp turn off when nothing uses them. Resting shows Z's, then a green dot.
- **Buttons:** the top button talks and the side button rests. Listening is turn by turn.
- **Feel:** every line of text that appears gives a soft click, and the listening bars are smooth.

## 17 Dec 2026, evening: iOS Settings, Haptics app, rest mode

- **Settings:** iOS-style Settings with a Battery page.
- **Haptics:** a Haptics app home with Strength and Click volume, and buzzes tuned for the motor in the case.
- **Screen:** a status strip at the top of every screen, and a rest mode (Z's, then a green dot).
- **Feel:** swipe back follows your finger on every page, with a rubber band at the end of every list.

## 17 Dec 2026, morning: haptics, a fixed screen, faster chat

- **Haptics:** a buzz motor with taps and clicks everywhere, plus a Haptics lab app.
- **Screen:** the stale band at the bottom of the screen is fixed.
- **Speed:** chat scrolls at 24 fps (was 19).
- **Voice:** talk over Puffs while it answers, and a live 20-second follow-up.
- **Music:** a Home page, easier-to-read text, and album art for Sonos Radio.

## 13 Dec 2026: Music for Sonos, iOS-style redesign

- **Music:** Sonos control with Now playing, Speakers, Recently played and controls.
- **Look:** iOS-style home, chat and alerts, and Silent mode.

## 8 Dec 2026: first release

- **Voice:** hold BOOT to ask Claude. The answer shows on screen.
