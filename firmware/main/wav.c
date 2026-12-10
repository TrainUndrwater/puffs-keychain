// wav.c: Minimal 16-bit PCM WAV writer.
// (the header, wav.h, describes how it is used)
#include "wav.h"
#include <string.h>

static void put16(uint8_t *p, uint16_t v) { p[0] = v; p[1] = v >> 8; }
static void put32(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

void wav_write_header(FILE *f, uint32_t sample_rate, uint16_t channels, uint32_t data_bytes)
{
    uint8_t h[44];
    wav_make_header(h, sample_rate, channels, data_bytes);
    fwrite(h, 1, sizeof(h), f);
}

void wav_make_header(uint8_t h[44], uint32_t sample_rate, uint16_t channels, uint32_t data_bytes)
{
    const uint16_t bits = 16;
    memcpy(h, "RIFF", 4);
    put32(h + 4, 36 + data_bytes);
    memcpy(h + 8, "WAVEfmt ", 8);
    put32(h + 16, 16);
    put16(h + 20, 1);                                   // PCM
    put16(h + 22, channels);
    put32(h + 24, sample_rate);
    put32(h + 28, sample_rate * channels * bits / 8);   // byte rate
    put16(h + 32, channels * bits / 8);                 // block align
    put16(h + 34, bits);
    memcpy(h + 36, "data", 4);
    put32(h + 40, data_bytes);
}

void wav_finalize(FILE *f, uint32_t sample_rate, uint16_t channels, uint32_t data_bytes)
{
    fseek(f, 0, SEEK_SET);
    wav_write_header(f, sample_rate, channels, data_bytes);
    fseek(f, 0, SEEK_END);
}
