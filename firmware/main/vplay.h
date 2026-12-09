#pragma once
// Pal video (test): H.264 clips streamed from the card, one access unit at a
// time, decoded in software (Espressif esp_h264) and scaled up to the frame.
#include <stdbool.h>
#include <stdint.h>

typedef struct vplay vplay_t;

vplay_t *vplay_open(const char *path);          // NULL if missing or the decoder can't start
// Decode the next picture into dst (w x h RGB565, scaled up to fill it);
// loops back to the start of the clip at its end. false on a broken stream.
bool vplay_frame(vplay_t *v, uint16_t *dst, int w, int h);
void vplay_close(vplay_t *v);
int vplay_last_decode_us(const vplay_t *v);     // decode time of the last picture
int vplay_last_convert_us(const vplay_t *v);    // colour convert + scale time
