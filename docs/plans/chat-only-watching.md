# Plan: all Watching conversation in the one chat

Branch `feature/chat-only-watching`, cut from the main line. Not flashed until the plan and mockups are approved.

## What changes for you

- Alerts arrive as a Puffs message in Messages:
  - The whole text in a normal chat bubble, with No and Yes pills under it.
  - Answer by tapping or by voice, the same as any chat turn (chime, bars, follow-up window).
- The home badge stays the silent signal:
  - Tapping it opens Messages at the newest waiting alert.
- Drafts from alerts are written and changed in Messages, exactly like a dictated draft today.
- Setting up a watch stays in chat:
  - Say it; the plan comes back as a Puffs bubble with Cancel and Watch it.
- "What are you watching?" in chat gets a short spoken summary.
- The Watching app becomes management only:
  - A list of your watches and the alerts waiting.
  - Tap a watch to see what it looks for and when it last checked, with Pause and Delete.
  - No conversation, no draft screen, no mic on that page.

## What goes, moves and stays

- Removed from the keychain (watch.c, roughly 700 of its 1,787 lines):
  - The alert card (`build_card`, `card_mode`, `show_card`, the card's No/Yes and swipe handling).
  - The draft screen (`build_draft`, `render_body`, `draft_result`, the ring and its mic).
  - The Watching conversation view (`cv_tick`, the live-words and typing bubbles).
  - The card's own listening loop in the worker.
- Moved to Messages (nav.c and main.c):
  - An alert bubble type: a Puffs bubble with No and Yes pills, tied to the alert's id.
  - Tapping a pill or answering by voice posts the same `/watch/act` the card uses now.
  - The bridge sends alerts to the chat as a frame, like drafts do today.
- Stays:
  - The bridge's watching logic (mail checks, matches, drafts, "Saved to your drafts").
  - Voice watches, the home badge and its count, the 30 s draft window, the chat chime.
  - The Watching list page, trimmed to management.

## Risks

- This is the biggest change since the chat itself, so it goes one test branch at a time, in three steps:
  1. Alerts as chat bubbles, with the card still there as a fallback.
  2. Drafts from alerts in chat.
  3. Remove the card, the draft screen and the conversation view.
- The bridge changes with step 1 and needs a restart for it.
- Two waiting alerts at once:
  - Each is its own bubble with its own pills; voice answers go to the newest one.
- Memory:
  - Chat bubbles are kept in PSRAM. Removing the card and draft screens frees about 30 KB of internal RAM.

## Tests

- A regression test for each path that works today:
  - An alert answered Yes, then No, by tap and by voice.
  - A draft from an alert: changed, then "looks good" saves it, nothing is sent.
  - A voice watch set up from chat.
  - The badge count, and opening chat at the alert.
  - The 30 s draft window and the chime on every chat turn.
- Bridge tests for the new chat frame, and host tests for the bubble's size, so its last line can't be clipped.
