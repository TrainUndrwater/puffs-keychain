// Runs the keychain's seal.c on a computer so tests/test_away.py can check it
// against the Mac's Python, byte for byte. Needs gcc and mbedTLS headers:
//   gcc -I../../firmware/main seal_host_test.c ../../firmware/main/seal.c -lmbedcrypto -o seal_host_test
//   seal_host_test req  <key> <METHOD> <path> <time> <16 random bytes, hex> <body hex or ->
//       -> the X-Puffs-Auth value, then the sealed body in hex
//   seal_host_test resp <key> <time> <16 random bytes, hex> <status> <sealed answer hex>
//       -> the opened answer in hex, or FAIL
//   seal_host_test homekey <token>                              -> the home key, or FAIL
//   seal_host_test verify <key> <METHOD> <path> <0|1 body> <X-Puffs-Auth value>
//       -> "OK <time> <nonce>", or FAIL
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "seal.h"

static size_t unhex(const char *h, uint8_t *out)
{
    size_t n = strlen(h) / 2;
    for (size_t i = 0; i < n; i++) sscanf(h + 2 * i, "%2hhx", &out[i]);
    return n;
}

static void puthex(const uint8_t *b, size_t n)
{
    for (size_t i = 0; i < n; i++) printf("%02x", b[i]);
    printf("\n");
}

int main(int argc, char **argv)
{
    seal_t s;
    uint8_t rnd[16];
    char hdr[128];
    if (argc == 5 && !strcmp(argv[1], "rekey")) {   // rekey <current key> <nonce> <masked>: the new key
        char k[65];
        return seal_rekey_unmask(argv[2], argv[3], argv[4], k) ? (puts(k), 0) : (puts("FAIL"), 1);
    }
    if (argc == 3 && !strcmp(argv[1], "homekey")) {
        char k[65];
        return seal_home_key(argv[2], k) ? (puts(k), 0) : (puts("FAIL"), 1);
    }
    if (argc == 7 && !strcmp(argv[1], "verify")) {
        long long ts = 0;
        char nonce[33];
        if (!seal_verify(argv[2], argv[3], argv[4], argv[5][0] == '1', argv[6], &ts, nonce)) return puts("FAIL"), 1;
        printf("OK %lld %s\n", ts, nonce);
        return 0;
    }
    if (argc == 8 && !strcmp(argv[1], "req")) {
        bool has = strcmp(argv[7], "-") != 0;
        uint8_t *body = malloc(strlen(argv[7]) / 2 + 1);
        size_t n = has ? unhex(argv[7], body) : 0;
        unhex(argv[6], rnd);
        if (!seal_begin(&s, argv[2], argv[3], argv[4], has, atoll(argv[5]), rnd, hdr, sizeof(hdr))) return puts("FAIL"), 1;
        puts(hdr);
        if (has) {
            uint8_t *out = malloc(seal_sealed_len(n));
            size_t w = seal_all(&s, body, n, out);
            if (w != seal_sealed_len(n)) return puts("FAIL"), 1;
            puthex(out, w);
        }
        return 0;
    }
    if (argc == 7 && !strcmp(argv[1], "resp")) {
        uint8_t *in = malloc(strlen(argv[6]) / 2 + 1), *out = malloc(strlen(argv[6]) / 2 + 1);
        size_t n = unhex(argv[6], in), off = SEAL_NS, w = 0;
        unhex(argv[4], rnd);
        if (!seal_begin(&s, argv[2], "GET", "/", false, atoll(argv[3]), rnd, hdr, sizeof(hdr)) ||
            n < SEAL_NS || !seal_rx_begin(&s, in, atoi(argv[5]))) return puts("FAIL"), 1;
        while (off + 4 <= n) {
            int len = seal_rx_len(in + off);
            bool last;
            if (len < 0 || off + 4 + len + 16 > n || !seal_rx_record(&s, in + off, in + off + 4, out + w, &last)) return puts("FAIL"), 1;
            off += 4 + len + 16;
            w += len;
        }
        if (off != n || !seal_rx_complete(&s)) return puts("FAIL"), 1;
        puthex(out, w);
        return 0;
    }
    fprintf(stderr, "usage: see the top of seal_host_test.c\n");
    return 2;
}
