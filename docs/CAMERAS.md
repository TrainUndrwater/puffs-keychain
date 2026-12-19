# Google Home camera alerts on Puffs

Researched and built 17 Dec 2026 (overnight, Pacific). Status, 18 Dec morning:
- Google is set up (project, Pub/Sub, Device Access, all four cameras signed in) with no billing linked.
- The Mac side and the keychain side are built and tested on the host (ESP-IDF 5.5.5 builds clean). Not yet flashed, and no real camera event has been seen end to end.
- An independent security, spend and best-practice audit ran on the branch; its fixes are in.

## Verdict

- **Feasible, with one big caveat: which camera you have.**
  - Google's official API for Nest devices (Device Access, the "Smart Device Management" API) sends person, doorbell and motion events to a Pub/Sub topic in your own Google Cloud project.
  - Doorbells send a **10-frame mp4 "clip preview"** with each event. That's the "GIF" you see in the phone notification, and it's what plays on the keychain. This covers Nest Doorbell (battery) and Nest Doorbell (wired, 2nd gen).
  - The newer Nest Cams send **events but no picture at all** through the API. These are Nest Cam (indoor, wired), Nest Cam (outdoor or indoor, battery) and Nest Cam with floodlight. The older cameras (Nest Cam IQ, Outdoor, Hub Max) used to give a JPEG snapshot. Google is turning that off as they move to the Google Home app (release notes, 23 Nov 2026).
- **Google does not share the smart parts with outside apps.**
  - You don't get the names behind Familiar faces, package detection, or the Gemini "AI descriptions".
  - Gemini camera features in the Home APIs are early access for a small group of partners, in the phone SDKs only.
  - So Puffs does those two jobs itself. Claude writes the one line ("UPS driver dropped off a package"). The Mac matches family faces locally.
- **Cost:** $5 once to Google for Device Access. Pub/Sub stays inside the free tier at this volume. Claude sees three small stills per event, which costs well under a cent each.

## How it works

1. **Events come in.** Google publishes to your Pub/Sub topic, and the bridge *pulls* from it. Nothing on the home network is opened to the internet, and no webhook is needed. Only person and doorbell events count by default. Plain motion is dropped.
2. **The clip is made once, on the Mac.** The mp4 is downloaded once and converted once into:
   - `clip.h264`: a 288 px square H.264 clip (the pals' size, scaled up to fill the screen) in the exact format the pals' decoder (`vplay.c`) already plays. At 224 px a sample was **17 KB**, and 288 px is still tens of KB.
   - `frames.rgb565`: the same 10 frames raw, like Music album art (1 MB). This is the fallback if the H.264 path isn't wanted.
   - Three uncropped stills for Claude and the face check, and `preview.gif` for you to look at on the Mac.
3. **Who is it.**
   - **Family check (local only):** put a few photos of each person in `~/.config/puffs/faces/<Name>/`. If the `face_recognition` package is installed, a match skips the alert. The photos and the matching never leave the Mac. A doorbell *ring* still shows even for family.
   - **Claude's line:** three stills go to Claude (the same API brain Puffs already uses). It returns a line under 10 words plus a kind: delivery, visitor, household, animal, vehicle or nothing. Carriers are named only from what's visible (uniform, logo, van). Claude is told never to guess who a person is.
   - **Skipped:** family, household and nothing. A package always shows.
4. **On the keychain.** Whatever is left joins the alert stack ("Waiting on you") as a Watching card with the camera's picture. "Got it" clears it, and "Stop watching" mutes camera alerts for an hour.
   - **Full screen (your ask, 17 Dec 10:32 PM; mockup OK'd 10:58 PM):**
     - The bridge tells the keychain at once (`POST /api/show "camera <id>"`); otherwise the card arrives with the minute poll.
     - The picture fills the screen for 30 seconds with the camera's name, Claude's line and a countdown ring. Tap opens it in Messages; swipe down dismisses it. Then it shrinks up into the alert stack.
     - Only on a plain, awake home. Music, a chat, an app or an ask get the card only. It never wakes the screen. No sound or buzz.
   - **The Cameras app** (drawer, third row; mockup `cameras-app.png` in the project files):
     - Cameras: each camera's last picture and when. Long-press mutes one camera for an hour; Pause all 1 h.
     - Today: the day's alerts with their pictures; family sightings are counted, never shown. Tap replays one full screen.
     - Settings: full screen, hide family, deliveries only, quiet hours (11 PM to 7 AM: alerts wait in the stack, nothing full screen). Saved on the Mac in `~/.config/puffs/cameras-settings.json`.
     - Not built yet: "Look now" (a fresh picture on demand). Google has no snapshot command for these cameras, so it needs a short live-stream grab on the Mac.
   - Your four cameras send a still with each event (no clip), so everything above uses stills.

### Why this shape (the ladder)

- **Remove.**
  - The keychain never touches video, mp4 or Google. It only gets a finished alert, plus a tiny clip if you open it.
  - Motion-only events are dropped before anything is downloaded.
  - The cheapest family filter might be Google's own: if the Home app is set not to notify for familiar faces, Google *may* not publish those events. That's a guess, and we test it tomorrow.
- **Do it once.** Each clip is converted a single time on the Mac, at event time. The keychain blits frames it would otherwise have to decode from mp4.
- **Do less.** Person and doorbell events only. Three stills to Claude, not the whole clip. The newest alert per camera replaces the older one.
- **Remember.** The last 20 clips are kept on the Mac (`~/.cache/puffs/cameras/`), so opening an alert again costs nothing.
- **Make it faster:** not needed.

## Setup (once)

Steps 1 to 5 and 7 were done for you on 17 Dec in the built-in browser. Step 2's Publish is still open (the app is in Testing, so the sign-in lasts 7 days; the bridge shows an alert when it runs out). These are the steps:

1. Create a Cloud project, then enable **Smart Device Management API** and **Cloud Pub/Sub API**.
2. Set the OAuth consent screen to External, add yourself as a test user, then **Publish** it so sign-in doesn't expire every 7 days.
3. Create an OAuth client of type **Web application**, with redirect URIs `https://www.google.com` and `http://localhost:8765`. Save the client JSON as `~/.config/puffs/google-sdm-client.json`.
4. At device-access.cloud.google.com, pay the $5 and create a project with that client ID. Note the **project ID**.
5. Create the Pub/Sub topic `puffs-camera-events` with a default subscription. Give `sdm-publisher@googlegroups.com` the Publisher role on the topic, then enable events in Device Access with `projects/<cloud-id>/topics/puffs-camera-events`. <!-- puffs-allow-secret: Google's public publisher address -->
6. Add this to `~/.config/puffs/config.json`:

   ```json
   "cameras": {"enabled": true, "sdm_project": "<device access project id>",
               "subscription": "projects/<cloud-id>/subscriptions/puffs-camera-events-sub"}
   ```

7. Run `python3 companion/puffs_cameras.py login`. Tick your cameras on Google's page, then run `python3 companion/puffs_cameras.py devices`. That shows which cameras have clips.
8. Run `tools/bridge.sh restart`.

To try it without Google, run `python3 companion/puffs_cameras.py try any-clip.mp4 --kinds person`. This runs the whole pipeline: the line, the family check, and the files in `~/.cache/puffs/cameras/`.

## Open questions

- Your cameras have no clip, only a still. A moving clip (and "Look now") would need the Mac to open the camera's live WebRTC stream for a few seconds (`aiortc`, heavier).
- Family faces: are you OK with a few photos of each of you, your partner and the kids kept on the Mac in `~/.config/puffs/faces/`? The `face_recognition` package needs dlib (built with cmake).

## Sources

- Device Access [clip preview trait](https://developers.google.com/nest/device-access/traits/device/camera-clip-preview), [release notes](https://developers.google.com/nest/device-access/release-notes), [get started](https://developers.home.google.com/device-access/get-started)
- Home Assistant's [Nest integration](https://www.home-assistant.io/integrations/nest) (which camera gives clips or snapshots)
- [Gemini in the Home APIs](https://developers.googleblog.com/bringing-gemini-intelligence-to-google-home-apis/), [Gemini for Home platform](https://developers.googleblog.com/en/gemini-for-home-expanding-the-platform-for-a-new-era-of-smart-home-ai)
