// sonos_parse: the text side of talking to Sonos speakers straight from the keychain
// (owner, 11 Dec 8:47: "ideally this bypasses my mac"). No LVGL, no ESP-IDF, no heap:
// the host tests compile it (tests/host/test_sonos_direct.py).
#pragma once
// A picture link's buffer. Sonos Radio's run to ~300 characters, more with their "&amp;"s: cut at 256
// the Mac didn't know the link and refused it, 36 times on 20 Dec (Now playing had no cover)
#define SP_ART_URL 512
#include <stdbool.h>
#include <stddef.h>

#define SP_MAX_ZONES 16
typedef struct { char uuid[32], coord[32], ip[16], name[40], group[64]; bool wired; } sp_zone_t;   // group: its group's id, the one Sonos' cloud uses too. wired: on a network cable

// The SOAP envelope for one action. args = "<InstanceID>0</InstanceID>..." already escaped.
// Returns the length written, or -1 if it didn't fit.
int sp_soap_body(char *out, size_t n, const char *urn, const char *action, const char *args);

// Text for inside an XML element: & < > " escaped. Returns -1 if it didn't fit.
int sp_escape(char *out, size_t n, const char *in);

// Undo the five XML entities and &#NN; in place (Sonos escapes its metadata once or twice).
void sp_unescape(char *s);

// The text of the first <tag>...</tag> (tag as written, e.g. "dc:title"), unescaped once.
bool sp_text(const char *xml, const char *tag, char *out, size_t n);

// One attribute's value in the element that starts at el ("<ZoneGroupMember ...>").
bool sp_attr(const char *el, const char *name, char *out, size_t n);

// GetZoneGroupState's ZoneGroupState (unescaped) -> rooms, hidden members (subs, surrounds)
// left out. Returns the count.
int sp_topology(const char *xml, sp_zone_t *z, int max);

// Which of the wanted rooms leads the music (29 Dec: starts hung 9 of 24 times with one Wi-Fi speaker leading, 1 of 31 with
// others): one that plays already, else not one that lately failed to start music, else a wired one, else one that leads
// already, else the first. Each rule only decides where it makes a difference. -1: none wanted. The Mac's: puffs_sonos.py pick_lead
int sp_pick_lead(const sp_zone_t *z, int n, const bool *want, const bool *plays, const bool *failed);

// A DIDL-Lite item -> title, creator, album, art (any may come back "").
void sp_didl(const char *didl, char *title, size_t tn, char *creator, size_t cn,
             char *album, size_t an, char *art, size_t artn);

// A relative art path ("/getaa?...") made absolute on the speaker that gave it.
void sp_art_url(char *out, size_t n, const char *art, const char *ip);

// PlayMode <-> shuffle + repeat ("off", "all", "one").
void sp_mode_flags(const char *mode, bool *shuffle, const char **repeat);
const char *sp_play_mode(bool shuffle, const char *repeat);

// "apple", "spotify" or "other" from a URI's sid.
const char *sp_service(const char *uri);
// music, for "Now playing is home": not a TV (HDMI/optical), not line-in, not nothing (owner, 12 Dec
// 9:47 PM: in bed, nothing playing, and Now playing kept coming up)
bool sp_is_music(const char *uri);
bool sp_tv_in_use(const char *uri, const char *ht);   // its source is a TV, and a signal comes in
// "Apple Music didn't respond. Sign in again in the Sonos app" for a refused service link; false for radio.
bool sp_service_line(const char *uri, char *out, size_t n);

// The address in an SSDP answer's LOCATION header, if it's a Sonos ZonePlayer.
bool sp_ssdp_ip(const char *reply, char *ip, size_t n);

// Text the keychain's Inter fonts can draw, in place: ASCII, Latin-1 and the dashes,
// quotes and ellipsis (U+2013..U+2026); anything else (emoji, other scripts) left out.
void sp_device_text(char *s);

// The UPnP error code in a SOAP fault ("701", "800"...), or "" if there's none.
void sp_fault(const char *xml, char *code, size_t n);

// A container link Sonos reports while it plays (Apple Music "00040000album%3a123?sid=204&flags=0&sn=1")
// that it refuses to queue again (11 Dec 10:07, UPnP 500 on Theater) -> the forms Sonos stores in
// its own favorites. k = 0: x-rincon-cpcontainer:1004206calbum%3a123?sid=204&flags=8300&sn=1;
// k = 1: the same without the ?.... The metadata's item id changed to match. false = no form k.
// sn_now: the account number Sonos uses for Apple Music now (from a playing track), tried first; -1 = unknown.
bool sp_queue_alt(const char *uri, const char *meta, int sn_now, int k, char *uri2, size_t un, char *meta2, size_t mn);

// The Recent list's JSON (from the Mac), read without building it in memory:
// the string value of key in the item whose "id" is id. JSON escapes undone.
bool sp_json_item_str(const char *json, const char *id, const char *key, char *out, size_t n);
// Every "key":"..." value emptied in place (the list shown on the glass needs no play info).
void sp_json_drop(char *json, const char *key);

// Is this a dotted IPv4 address (the only hosts the keychain sends port-1400 requests to)?
bool sp_is_ip(const char *s);

// After a room joins (joining) or leaves the music: has Sonos reported it yet?
// Joined: the room's group is the music's group. Left: the room leads a group of its own.
bool sd_group_settled(bool joining, const char *room_coord, const char *room_uuid, const char *music_coord);
// Does a room whose group leader is coord still follow leader_uuid?
bool sd_follows(const char *coord, const char *leader_uuid);

// Sonos volume is capped from the keychain (owner, 15 Dec: "cap the volume at 25%", after a guest
// turned it all the way up). Every volume the keychain sends goes through these right before the
// speaker call. Each room has its own limit: SONOS_VOL_MAX unless the Mac's config gives that room another; none past SONOS_VOL_CEIL. The rooms' limits come from the Mac ("volume_limits") and are
// kept in NVS, so they hold with the Mac off. A speaker set louder in the Sonos app is left alone.
#define SONOS_VOL_MAX  45   // every room's, unless the config says
#define SONOS_VOL_CEIL 60   // no room past this, whatever a config says
#define SP_CAPS_N      12
int sp_vol_cap(int cap);                 // cap within 1..SONOS_VOL_CEIL; <= 0: SONOS_VOL_MAX
int sp_vol_clamp(int v, int cap);        // 0 .. sp_vol_cap(cap)
// one room set above its limit (the Sonos app): quieter goes down from where it is, not to the limit; louder leaves
// it. cur < 0: unknown (then as sp_vol_clamp). Only needed when v is past the limit
int sp_vol_from(int v, int cur, int cap);
// The rooms' limits, from the Mac's "volume_limits": "45;Den=60" (every room's first, then the
// rooms with their own). false: the line was not one (nothing changed). Any task; set by the music worker.
bool sp_caps_set(const char *line);
int sp_room_cap(const char *room);       // that room's limit
// Each speaker's new volume for a group's volume of target. Sonos
// reports a group's volume as about its speakers' average: they move by the same amount, each stopping
// at its own limit (caps), and what one couldn't take goes to the others. Louder never touches one
// already at or above its limit (the Sonos app may have set it); quieter goes down to 0 at least.
void sp_vol_plan(const int *cur, const int *caps, int n, int target, int *out);
// The same in proportion (30 Dec: 37 to 7 by the same amount left the quieter rooms at 0): each keeps its share of the group's
// volume. base: the volumes the drag began at, so down and up again is the same balance; -1: not known, left alone (out -1).
// still: muted. A room at 0 or muted stays as it is; quieter ends at 1, 0 only with the whole group. Louder stops at each
// room's own limit, and no room goes up more than SP_VOL_RISE in one go, nor twice what was asked for (more than that only as far
// as the group itself, asked for by its number). All of them at 0: by the same amount, or it could never come back.
// from: the group's volume as shown when the drag began, -1: their average; shown louder than it is: up from where it is
#define SP_VOL_RISE 15
void sp_vol_group(const int *base, const bool *still, const int *caps, int n, int target, int from, int *out);
