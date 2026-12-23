// seal.c: AES-256-GCM records keyed from the away key (the header, seal.h, has the format).
#include "seal.h"
#include <stdio.h>
#include <string.h>
#include "mbedtls/md.h"

static bool hmac(const uint8_t *k, size_t kl, const char *msg, size_t ml, uint8_t out[32])
{
    return mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), k, kl,
                           (const unsigned char *)msg, ml, out) == 0;
}

static void hex(const uint8_t *in, size_t n, char *out)
{
    static const char d[] = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) {
        out[2 * i] = d[in[i] >> 4];
        out[2 * i + 1] = d[in[i] & 15];
    }
    out[2 * n] = 0;
}

static void wipe(void *p, size_t n)
{
    volatile uint8_t *v = p;
    while (n--) *v++ = 0;
}

static void iv_for(uint64_t n, uint8_t iv[12])
{
    memset(iv, 0, 4);
    for (int i = 0; i < 8; i++) iv[4 + i] = (uint8_t)(n >> (56 - 8 * i));
}

bool seal_begin(seal_t *s, const char *key, const char *method, const char *path, bool body,
                long long ts, const uint8_t rnd[16], char *hdr, size_t hdr_cap)
{
    memset(s, 0, sizeof(*s));
    mbedtls_gcm_init(&s->tx);
    mbedtls_gcm_init(&s->rx);
    size_t kl = strlen(key);
    if (kl < 32 || ts <= 0 || hdr_cap < 128) return false;
    s->key = key;
    snprintf(s->ts, sizeof(s->ts), "%lld", ts);
    hex(rnd, 16, s->nonce);

    uint8_t k[32], mac[32];
    char msg[400], machex[65];
    bool ok = hmac((const uint8_t *)key, kl, "puffs-away-v2 auth", 18, k);
    int n = snprintf(msg, sizeof(msg), "v2\n%s\n%s\n%s\n%s\n%c", method, path, s->ts, s->nonce, body ? '1' : '0');
    ok = ok && n > 0 && n < (int)sizeof(msg) && hmac(k, 32, msg, n, mac);   // a path too long to sign is refused, never cut
    if (ok) {
        hex(mac, 32, machex);
        snprintf(hdr, hdr_cap, "v2 %s %s %s", s->ts, s->nonce, machex);
        n = snprintf(msg, sizeof(msg), "puffs-away-v2 c2s\n%s\n%s", s->ts, s->nonce);
        ok = hmac((const uint8_t *)key, kl, msg, n, k) &&
             mbedtls_gcm_setkey(&s->tx, MBEDTLS_CIPHER_ID_AES, k, 256) == 0;
    }
    wipe(k, sizeof(k));
    wipe(mac, sizeof(mac));
    s->tx_ready = ok;
    return ok;
}

size_t seal_sealed_len(size_t n)
{
    size_t recs = n ? (n + SEAL_REC - 1) / SEAL_REC : 1;
    return n + recs * SEAL_OVERHEAD;
}

size_t seal_record(seal_t *s, const void *in, size_t n, bool last, uint8_t *out)
{
    if (!s->tx_ready || n > SEAL_REC) return 0;
    uint8_t iv[12];
    iv_for(s->tx_n, iv);
    out[0] = last ? 1 : 0;
    out[1] = (uint8_t)(n >> 16);
    out[2] = (uint8_t)(n >> 8);
    out[3] = (uint8_t)n;
    if (mbedtls_gcm_crypt_and_tag(&s->tx, MBEDTLS_GCM_ENCRYPT, n, iv, 12, out, 4,
                                  in, out + 4, 16, out + 4 + n) != 0) {
        s->tx_ready = false;
        return 0;
    }
    s->tx_n++;
    if (last) s->tx_ready = false;   // nothing may follow the last record
    return n + SEAL_OVERHEAD;
}

size_t seal_all(seal_t *s, const void *in, size_t n, uint8_t *out)
{
    size_t off = 0, w = 0;
    do {
        size_t part = n - off > SEAL_REC ? SEAL_REC : n - off;
        size_t k = seal_record(s, (const uint8_t *)in + off, part, off + part == n, out + w);
        if (!k) return 0;
        off += part;
        w += k;
    } while (off < n);
    return w;
}

bool seal_rx_begin(seal_t *s, const uint8_t ns[SEAL_NS], int status)
{
    if (!s->key || s->rx_ready || status < 100 || status > 999) return false;
    uint8_t k[32];
    char msg[160], nshex[2 * SEAL_NS + 1];
    hex(ns, SEAL_NS, nshex);
    int n = snprintf(msg, sizeof(msg), "puffs-away-v2 s2c\n%s\n%s\n%s", s->ts, s->nonce, nshex);
    bool ok = hmac((const uint8_t *)s->key, strlen(s->key), msg, n, k) &&
              mbedtls_gcm_setkey(&s->rx, MBEDTLS_CIPHER_ID_AES, k, 256) == 0;
    wipe(k, sizeof(k));
    s->status[0] = (uint8_t)(status >> 8);
    s->status[1] = (uint8_t)status;
    s->rx_ready = ok;
    return ok;
}

int seal_rx_len(const uint8_t hdr[4])
{
    int n = (hdr[1] << 16) | (hdr[2] << 8) | hdr[3];
    return hdr[0] > 1 || n > SEAL_REC ? -1 : n;
}

bool seal_rx_record(seal_t *s, const uint8_t hdr[4], const uint8_t *body, uint8_t *out, bool *last)
{
    int n = seal_rx_len(hdr);
    if (!s->rx_ready || s->rx_last || n < 0) return false;
    uint8_t iv[12], aad[6];
    iv_for(s->rx_n, iv);
    memcpy(aad, hdr, 4);
    aad[4] = s->status[0];
    aad[5] = s->status[1];
    if (mbedtls_gcm_auth_decrypt(&s->rx, n, iv, 12, aad, 6, body + n, 16, body, out) != 0) {
        s->rx_ready = false;   // one bad record ends the stream for good
        return false;
    }
    s->rx_n++;
    s->rx_last = hdr[0] == 1;
    if (last) *last = s->rx_last;
    return true;
}

bool seal_rx_complete(const seal_t *s) { return s->rx_last; }

void seal_free(seal_t *s)
{
    mbedtls_gcm_free(&s->tx);
    mbedtls_gcm_free(&s->rx);
    wipe(s, sizeof(*s));
}

bool seal_home_key(const char *token, char out[65])
{
    uint8_t k[32];
    size_t tl = token ? strlen(token) : 0;
    out[0] = 0;
    if (tl < 16 || !hmac((const uint8_t *)token, tl, "puffs-home-v2 key", 17, k)) return false;
    hex(k, 32, out);
    wipe(k, sizeof(k));
    return true;
}

bool seal_verify(const char *key, const char *method, const char *path, bool body, const char *digest,
                 const char *hdr, long long *ts, char nonce[33])
{
    // "v2 <9-12 digits> <32 hex> <64 hex>", nothing else
    size_t kl = key ? strlen(key) : 0;
    if (kl < 32 || !hdr || strncmp(hdr, "v2 ", 3) != 0) return false;
    const char *p = hdr + 3, *t = p;
    while (*p >= '0' && *p <= '9') p++;
    size_t tn = (size_t)(p - t);
    if (tn < 9 || tn > 12 || *p != ' ') return false;
    const char *n = ++p;
    if (strlen(n) != 32 + 1 + 64 || n[32] != ' ') return false;
    const char *got = n + 33;
    for (int i = 0; i < 32 + 1 + 64; i++) {
        char c = n[i];
        if (i != 32 && !((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    char tss[16], msg[400], want[65];
    memcpy(tss, t, tn);
    tss[tn] = 0;
    memcpy(nonce, n, 32);
    nonce[32] = 0;
    uint8_t k[32], mac[32];
    bool ok = hmac((const uint8_t *)key, kl, "puffs-away-v2 auth", 18, k);
    if (digest && strlen(digest) != 64) return false;
    int len = snprintf(msg, sizeof(msg), "v2\n%s\n%s\n%s\n%s\n%c%s%s", method, path, tss, nonce, body ? '1' : '0',
                       digest ? "\n" : "", digest ? digest : "");
    ok = ok && len > 0 && len < (int)sizeof(msg) && hmac(k, 32, msg, len, mac);
    unsigned char diff = 1;
    if (ok) {
        hex(mac, 32, want);
        diff = 0;
        for (int i = 0; i < 64; i++) diff |= (unsigned char)(want[i] ^ got[i]);   // no early exit
    }
    wipe(k, sizeof(k));
    wipe(mac, sizeof(mac));
    if (diff) return false;
    long long v = 0;
    for (size_t i = 0; i < tn; i++) v = v * 10 + (tss[i] - '0');
    *ts = v;
    return true;
}

static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
bool seal_rekey_unmask(const char *cur_key, const char *nonce, const char *masked, char out[65])
{
    char msg[64];
    uint8_t pad[32], k[32];
    out[0] = 0;
    if (!cur_key || !nonce || !masked || strlen(nonce) != 32 || strlen(masked) != 64) return false;
    for (int i = 0; i < 32; i++) if (hexval(nonce[i]) < 0) return false;
    int ml = snprintf(msg, sizeof(msg), "puffs-rekey-v1\n%s", nonce);
    if (!hmac((const uint8_t *)cur_key, strlen(cur_key), msg, (size_t)ml, pad)) return false;
    for (int i = 0; i < 32; i++) {
        int hi = hexval(masked[2 * i]), lo = hexval(masked[2 * i + 1]);
        if (hi < 0 || lo < 0) { wipe(pad, sizeof(pad)); wipe(k, sizeof(k)); return false; }
        k[i] = (uint8_t)((hi << 4 | lo) ^ pad[i]);
    }
    hex(k, 32, out);
    wipe(pad, sizeof(pad));
    wipe(k, sizeof(k));
    return true;
}
