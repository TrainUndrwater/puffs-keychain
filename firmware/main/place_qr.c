#include "place_qr.h"
#include <string.h>
#include "place_logic.h"
#include "libs/qrcode/qrcodegen.h"

uint8_t *place_qr_l8(const char *text, int target, int *side, void *(*alloc)(size_t), void (*release)(void *))
{
    *side = 0;
    if (!text || !*text) return NULL;
    enum { MAXV = 20 };   // 97 modules: 4 KB work buffers, ~850 bytes of text at ECC low (an address is < 300)
    uint8_t *tmp = alloc(qrcodegen_BUFFER_LEN_FOR_VERSION(MAXV)), *qr = alloc(qrcodegen_BUFFER_LEN_FOR_VERSION(MAXV));
    uint8_t *px = NULL;
    if (tmp && qr && qrcodegen_encodeText(text, tmp, qr, qrcodegen_Ecc_LOW, 1, MAXV, qrcodegen_Mask_AUTO, true)) {
        int m = qrcodegen_getSize(qr), scale = 0, s = place_qr_side(m, target, &scale);
        if (s && (px = alloc((size_t)s * s))) {
            memset(px, 255, (size_t)s * s);
            for (int y = 0; y < m; y++)
                for (int x = 0; x < m; x++) {
                    if (!qrcodegen_getModule(qr, x, y)) continue;
                    for (int dy = 0; dy < scale; dy++)
                        memset(px + (size_t)((y + 2) * scale + dy) * s + (x + 2) * scale, 0, (size_t)scale);
                }
            *side = s;
        }
    }
    if (tmp) release(tmp);
    if (qr) release(qr);
    return px;
}
