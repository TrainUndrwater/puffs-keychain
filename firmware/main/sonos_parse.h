// sonos_parse: the text side of talking to Sonos speakers straight from the keychain
// (owner, 11 Dec 8:47: "ideally this bypasses my mac"). No LVGL, no ESP-IDF, no heap:
// the host tests compile it (tests/host/test_sonos_direct.py).
#pragma once
#include <stdbool.h>
#include <stddef.h>

#define SP_MAX_ZONES 16
typedef struct { char uuid[32], coord[32], ip[16], name[40]; } sp_zone_t;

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

// The address in an SSDP answer's LOCATION header, if it's a Sonos ZonePlayer.
bool sp_ssdp_ip(const char *reply, char *ip, size_t n);

// Text the keychain's Inter fonts can draw, in place: ASCII, Latin-1 and the dashes,
// quotes and ellipsis (U+2013..U+2026); anything else (emoji, other scripts) left out.
void sp_device_text(char *s);

// Is this a dotted IPv4 address (the only hosts the keychain sends port-1400 requests to)?
bool sp_is_ip(const char *s);
