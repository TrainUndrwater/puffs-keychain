// seal.h: the second lock on the away address (see docs/AWAY.md, "Sealed requests").
//
// Away from home the keychain talks to the Mac over https. https rests on
// elliptic-curve maths; this layer doesn't. Everything is sealed again with
// AES-256-GCM, with keys made from the shared away key by HMAC-SHA-256
// (symmetric only: no public-key step anywhere), so reading or changing a
// request or an answer needs the away key itself.
//
//   X-Puffs-Auth: v2 <unix time> <nonce, 32 hex> <hex HMAC-SHA-256>
//     k_auth = HMAC(key, "puffs-away-v2 auth")
//     mac    = HMAC(k_auth, "v2\n<METHOD>\n<path?query>\n<time>\n<nonce>\n<1 if a body follows, else 0>")
//   request body (if any): records, sealed with
//     k_c2s  = HMAC(key, "puffs-away-v2 c2s\n<time>\n<nonce>")
//   answer body: 16 random bytes Ns from the Mac, then records, sealed with
//     k_s2c  = HMAC(key, "puffs-away-v2 s2c\n<time>\n<nonce>\n<Ns, 32 hex>")
//   record: [type: 0 data, 1 last][length, 3 bytes big-endian][ciphertext][16-byte tag]
//     IV = 4 zero bytes + record number (8 bytes big-endian, from 0)
//     extra signed data = the 4 header bytes (+ the HTTP status, 2 bytes, in answers)
//   A stream without its "last" record was cut short and is thrown away.
//
// Plain C on mbedTLS only, so the same file is tested on a computer against
// the Mac's Python (companion/tests/seal_host_test.c).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "mbedtls/gcm.h"

#define SEAL_REC 4096    // most plaintext in one record
#define SEAL_OVERHEAD 20 // header + tag
#define SEAL_NS 16       // the Mac's random bytes at the start of an answer

typedef struct {
    mbedtls_gcm_context tx, rx;
    uint64_t tx_n, rx_n;
    const char *key;
    char ts[24], nonce[33];
    uint8_t status[2];
    bool tx_ready, rx_ready, rx_last;
} seal_t;

// Starts one request: makes the keys and writes the X-Puffs-Auth value into hdr
// (at least 128 bytes). rnd = 16 fresh random bytes. False if anything is off.
bool seal_begin(seal_t *s, const char *key, const char *method, const char *path, bool body,
                long long ts, const uint8_t rnd[16], char *hdr, size_t hdr_cap);
// Size of an n-byte body once sealed by seal_all.
size_t seal_sealed_len(size_t n);
// Seals up to SEAL_REC bytes as one record into out (n + SEAL_OVERHEAD bytes). 0 on error.
size_t seal_record(seal_t *s, const void *in, size_t n, bool last, uint8_t *out);
// Seals a whole body (records of SEAL_REC, the final one marked last). 0 on error.
size_t seal_all(seal_t *s, const void *in, size_t n, uint8_t *out);
// Answers: call with the first SEAL_NS bytes and the HTTP status, then per record.
bool seal_rx_begin(seal_t *s, const uint8_t ns[SEAL_NS], int status);
// Plaintext length a record header announces, or -1 if it isn't a valid header.
int seal_rx_len(const uint8_t hdr[4]);
// Opens one record: body = ciphertext then tag (n + 16 bytes), out gets n bytes.
// False = forged, out of order or after the last record: stop and drop everything.
bool seal_rx_record(seal_t *s, const uint8_t hdr[4], const uint8_t *body, uint8_t *out, bool *last);
bool seal_rx_complete(const seal_t *s);   // the last record was seen
void seal_free(seal_t *s);

// ---- the same lock at home (docs/AWAY.md, "At home")
// The home key: 64 hex characters made from the sync token, so the token itself
// never crosses the Wi-Fi. out = 65 bytes. False if the token is under 16 characters.
bool seal_home_key(const char *token, char out[65]);
// Checks an X-Puffs-Auth value on a request that came IN (the keychain's own
// /api server). Gives back the time and nonce it was signed with; the caller
// decides whether those are fresh. False = not signed with this key.
// digest: the body's SHA-256 (64 hex, from X-Puffs-Body) when there is a body: it is signed too (review,
// 22 Dec). NULL: none (no body).
bool seal_verify(const char *key, const char *method, const char *path, bool body, const char *digest,
                 const char *hdr, long long *ts, char nonce[33]);

// A new home key handed over the home link once (the link password swap, owner 22 Dec 6:02 PM): the Mac sends it masked,
// key XOR HMAC-SHA-256(current home key, "puffs-rekey-v1\n<nonce>"), in a request signed with the current key (its query
// is signed). nonce: 32 hex; masked: 64 hex. out: the new key, 64 hex. False if anything is malformed.
bool seal_rekey_unmask(const char *cur_key, const char *nonce, const char *masked, char out[65]);
