// Minimal 16-bit PCM WAV writer.
#pragma once
#include <stdio.h>
#include <stdint.h>

void wav_make_header(uint8_t out[44], uint32_t sample_rate, uint16_t channels, uint32_t data_bytes);
void wav_write_header(FILE *f, uint32_t sample_rate, uint16_t channels, uint32_t data_bytes);
// Rewrites the header with the final data size. Leaves the file position at the end.
void wav_finalize(FILE *f, uint32_t sample_rate, uint16_t channels, uint32_t data_bytes);
