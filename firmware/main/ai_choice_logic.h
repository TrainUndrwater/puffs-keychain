#pragma once
// Who answers, Anthropic or OpenAI (31 Dec): Puffs' own setting. Pure: voices.c locks round it, saves it and talks to the Mac.
// The Mac is told whenever what it says in a check-in ("model") isn't this; what it says never changes it, but for the first
// start with nothing decided here, which takes over the one in force.
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#define AI_KEPT_OWN     2        // NVS "gptmoved": 2, "gptvoice" is Puffs' own; 0 or 1, from before: only what the Mac last said
#define AI_SAVE_AGAIN_MS 5000
#define AI_REFUSED_MS   600000   // the Mac said no (no yes or key for OpenAI there): asked again after this
typedef struct {
    bool gpt, loaded, own;       // the choice; read from flash; decided here (or taken over)
    bool unsaved, save_failed;
    bool asking, refused;        // a request to the Mac is on its way; it said no to this choice
    int8_t mac;                  // what the Mac last said: 0 Claude, 1 GPT, -1 not known (then nothing is asked)
    int64_t save_at, ask_at;     // not before, ms
} ai_choice_t;
typedef enum { AI_SAY_NONE, AI_SAY_NOT_SAVED, AI_SAY_NO_WIFI, AI_SAY_CLAUDE_NO_MAC, AI_SAY_GPT_NO_MAC, AI_SAY_GPT_NO_KEY, AI_SAY_REFUSED } ai_say_t;

static inline void ai_take(ai_choice_t *c, bool gpt) { c->gpt = gpt; c->own = c->unsaved = true; c->save_at = 0; }
static inline void ai_mac_said(ai_choice_t *c, bool gpt)
{
    c->mac = gpt;
    if (c->loaded && !c->own) ai_take(c, gpt);
    if (c->gpt == gpt) { c->refused = false; c->ask_at = 0; }
}
static inline void ai_load(ai_choice_t *c, uint8_t voice, uint8_t kept)
{
    c->loaded = true;
    if (c->own) return;
    c->gpt = voice == 1;
    c->own = kept == AI_KEPT_OWN;
    if (c->mac >= 0) ai_mac_said(c, c->mac);
}
static inline bool ai_pick(ai_choice_t *c, bool gpt)     // the person's; false: it is that already
{
    if (c->own && c->gpt == gpt) return false;
    ai_take(c, gpt);
    c->save_failed = c->refused = false;
    c->ask_at = 0;
    return true;
}
static inline bool ai_save_due(const ai_choice_t *c, int64_t now) { return c->unsaved && now >= c->save_at; }
static inline void ai_save_done(ai_choice_t *c, bool gpt, bool ok, int64_t now)
{
    c->save_failed = !ok;
    if (!ok) c->save_at = now + AI_SAVE_AGAIN_MS;
    else if (c->gpt == gpt) c->unsaved = false;          // (changed meanwhile: that one is still to save)
}
static inline bool ai_ask_due(const ai_choice_t *c, int64_t now)
{
    return c->own && !c->asking && c->mac >= 0 && (c->mac == 1) != c->gpt && now >= c->ask_at;
}
static inline void ai_ask_done(ai_choice_t *c, bool gpt, const char *said, int64_t now)   // said: its "now", NULL: no answer
{
    c->asking = false;
    if (!said) { c->mac = -1; return; }                  // its next check-in says where it stands
    if (!strcmp(said, gpt ? "gpt" : "claude")) { c->mac = gpt; if (c->gpt == gpt) c->refused = false; return; }
    if (c->gpt != gpt) return;                           // changed meanwhile: that one's turn
    c->refused = true;
    c->ask_at = now + AI_REFUSED_MS;
}
static inline ai_say_t ai_say(const ai_choice_t *c, bool wifi, bool mac, bool key)
{
    if (c->save_failed) return AI_SAY_NOT_SAVED;
    if (!wifi) return AI_SAY_NO_WIFI;
    if (!mac) return !c->gpt ? AI_SAY_CLAUDE_NO_MAC : key ? AI_SAY_GPT_NO_MAC : AI_SAY_GPT_NO_KEY;
    return c->refused ? AI_SAY_REFUSED : AI_SAY_NONE;
}
// The Mac's own line after "switch to OpenAI" was said to it (puffs_model_switch.py): 0 Claude, 1 GPT, -1 anything else
static inline int ai_said_switched(const char *t)
{
    return !strncmp(t, "Okay, you're talking with OpenAI now.", 37) ? 1 : !strncmp(t, "Okay, you're talking with Anthropic now.", 40) ? 0 : -1;
}
