# Puffs release notes

Each GitHub release in plain words, newest first. The test build on the keychain is always ahead of this list; see the branch diagram for what's coming next.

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
