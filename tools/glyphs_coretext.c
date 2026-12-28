// Rasterise glyphs of a TTF with CoreText: one line per glyph "ch adv_px*16 w h ox oy" then w*h hex bytes (8-bit alpha).
// oy: box bottom above the baseline. Usage: glyphs font.ttf size chars
#include <CoreText/CoreText.h>
#include <CoreGraphics/CoreGraphics.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
int main(int argc, char **argv)
{
    CFStringRef path = CFStringCreateWithCString(NULL, argv[1], kCFStringEncodingUTF8);
    CFURLRef url = CFURLCreateWithFileSystemPath(NULL, path, kCFURLPOSIXPathStyle, false);
    CGDataProviderRef dp = CGDataProviderCreateWithURL(url);
    CGFontRef cgf = CGFontCreateWithDataProvider(dp);
    double size = atof(argv[2]);
    CTFontRef f = CTFontCreateWithGraphicsFont(cgf, size, NULL, NULL);
    printf("asc %f desc %f\n", CTFontGetAscent(f), CTFontGetDescent(f));
    for (const char *c = argv[3]; *c; c++) {
        UniChar u = (UniChar)*c;
        CGGlyph g;
        CTFontGetGlyphsForCharacters(f, &u, &g, 1);
        CGSize adv;
        CTFontGetAdvancesForGlyphs(f, kCTFontOrientationHorizontal, &g, &adv, 1);
        CGRect bb = CTFontGetBoundingRectsForGlyphs(f, kCTFontOrientationHorizontal, &g, NULL, 1);
        int x0 = (int)floor(bb.origin.x) - 1, y0 = (int)floor(bb.origin.y) - 1;
        int W = (int)ceil(bb.origin.x + bb.size.width) + 1 - x0, H = (int)ceil(bb.origin.y + bb.size.height) + 1 - y0;
        unsigned char *px = calloc(W * H, 1);
        CGColorSpaceRef cs = CGColorSpaceCreateDeviceGray();
        CGContextRef ctx = CGBitmapContextCreate(px, W, H, 8, W, cs, kCGImageAlphaNone);
        CGContextSetGrayFillColor(ctx, 1, 1);
        CGContextSetShouldSmoothFonts(ctx, false);
        CGPoint pos = { -x0, -y0 };
        CTFontDrawGlyphs(f, &g, &pos, 1, ctx);
        // trim
        int t = H, b = -1, l = W, r = -1;
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) if (px[y * W + x]) { if (y < t) t = y; if (y > b) b = y; if (x < l) l = x; if (x > r) r = x; }
        int bw = r - l + 1, bh = b - t + 1;
        // CG rows: row 0 is the top of the image; image bottom is y0 above baseline
        int oy = y0 + (H - 1 - b);   // box bottom above the baseline
        printf("g %d %d %d %d %d %d\n", (int)*c, (int)lround(adv.width * 16), bw, bh, x0 + l, oy);
        for (int y = t; y <= b; y++) { for (int x = l; x <= r; x++) printf("%02x", px[y * W + x]); }
        printf("\n");
        CGContextRelease(ctx); CGColorSpaceRelease(cs); free(px);
    }
    return 0;
}
