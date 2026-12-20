#include "big_z_logic.h"

void big_z_scale(const uint8_t *argb, int sw, int sh, uint8_t *out, int dw, int dh)
{
    for (int y = 0; y < dh; y++) {
        int fy = (int)(((long)y * 256 + 128) * sh / dh) - 128;   // source y in 1/256ths, pixel centres lined up
        if (fy < 0) fy = 0;
        int y0 = fy >> 8, wy = fy & 255, y1 = y0 + 1 < sh ? y0 + 1 : y0;
        for (int x = 0; x < dw; x++) {
            int fx = (int)(((long)x * 256 + 128) * sw / dw) - 128;
            if (fx < 0) fx = 0;
            int x0 = fx >> 8, wx = fx & 255, x1 = x0 + 1 < sw ? x0 + 1 : x0;
            const uint8_t *p[4] = { argb + 4 * (y0 * sw + x0), argb + 4 * (y0 * sw + x1),
                                    argb + 4 * (y1 * sw + x0), argb + 4 * (y1 * sw + x1) };
            int w[4] = { (256 - wx) * (256 - wy), wx * (256 - wy), (256 - wx) * wy, wx * wy };   // sum 65536
            long a = 0, c[3] = { 0, 0, 0 };
            for (int k = 0; k < 4; k++) {
                a += (long)p[k][3] * w[k];
                for (int ch = 0; ch < 3; ch++) c[ch] += (long)p[k][ch] * p[k][3] * w[k];
            }
            int A = (int)(a >> 16);
            int b = 0, g = 0, r = 0;
            if (a) { b = (int)(c[0] / a); g = (int)(c[1] / a); r = (int)(c[2] / a); }
            if (b > 255) b = 255;
            if (g > 255) g = 255;
            if (r > 255) r = 255;
            uint8_t *o = out + 4 * (y * dw + x);
            o[0] = (uint8_t)b; o[1] = (uint8_t)g; o[2] = (uint8_t)r; o[3] = (uint8_t)(A > 255 ? 255 : A);
        }
    }
}
