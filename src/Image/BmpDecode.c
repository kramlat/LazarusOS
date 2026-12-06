/*
 * BmpDecode.c - Windows and OS/2 bitmaps: 1/4/8-bit palette, 16/24/32-bit, bit-field masks, RLE4/RLE8, bottom-up or top-down
 *
 * Header sizes 12 (OS/2 core), 40 (Windows), 52/56 (undocumented v2/v3), 64 (OS/2 v2), 108 (v4) and 124 (v5) are read by
 * the fields they share. A 32-bit bitmap with an all-zero fourth byte is treated as opaque, as most programs write it that way.
 */
#include "Image/ImageDecode.h"
#include "Image/ImageMem.h"
#include <string.h>

static uint32_t le32(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static uint32_t le16(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8); }

typedef struct { uint32_t mask; int shift, bits; } Chan;
static void MakeChan(Chan* c, uint32_t mask) {
    c->mask = mask; c->shift = 0; c->bits = 0;
    if (!mask) return;
    while (!((mask >> c->shift) & 1)) c->shift++;
    uint32_t m = mask >> c->shift;
    while (m & 1) { c->bits++; m >>= 1; }
}
static uint32_t Extract(const Chan* c, uint32_t px) {            /* scaled to 0..255 */
    if (!c->mask || c->bits == 0) return 0;
    uint32_t v = (px & c->mask) >> c->shift;
    if (c->bits == 8) return v;
    if (c->bits > 8) return v >> (c->bits - 8);
    return v * 255 / ((1u << c->bits) - 1);
}

enum { kRGB = 0, kRLE8 = 1, kRLE4 = 2, kBitfields = 3 };

bool Bmp_Decode(const uint8_t* d, size_t n, ImageRGBA* out) {
    out->w = out->h = 0; out->px = NULL;
    if (n < 26 || d[0] != 'B' || d[1] != 'M') return false;
    uint32_t dataOff = le32(d + 10), hs = le32(d + 14);
    if (hs < 12 || hs > 124 || 14 + (size_t)hs > n) return false;
    int w, h, bpp, comp = kRGB; uint32_t clrUsed = 0; bool core = (hs == 12);
    if (core) { w = (int)le16(d + 18); h = (int)le16(d + 20); bpp = (int)le16(d + 24); }
    else {
        if (hs < 16) return false;
        w = (int)le32(d + 18); h = (int)le32(d + 22); bpp = (int)le16(d + 28);
        if (hs >= 20) comp = (int)le32(d + 30);
        if (hs >= 36) clrUsed = le32(d + 46);
    }
    bool topDown = h < 0; if (topDown) h = -h;
    if (w <= 0 || h <= 0 || w > IMAGE_MAX_DIM || h > IMAGE_MAX_DIM) return false;
    if (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 16 && bpp != 24 && bpp != 32) return false;
    if (comp == 3 + 1 || comp > 3) { if (comp != 6) return false; comp = kBitfields; }   /* 6 = BI_ALPHABITFIELDS */

    size_t pos = 14 + (size_t)hs;
    uint32_t masks[4] = {0, 0, 0, 0};
    if (comp == kBitfields || hs >= 52) {
        if (hs >= 52) { for (int i = 0; i < 3; i++) masks[i] = le32(d + 14 + 40 + 4 * i); if (hs >= 56) masks[3] = le32(d + 14 + 52); }
        else if (comp == kBitfields) {                          /* the masks follow a 40-byte header */
            if (pos + 12 > n) return false;
            for (int i = 0; i < 3; i++) masks[i] = le32(d + pos + 4 * i);
            pos += 12;
        }
    }
    uint32_t pal[256]; int npal = 0;
    if (bpp <= 8) {
        npal = clrUsed ? (int)clrUsed : (1 << bpp); if (npal > 256) npal = 256;
        size_t es = core ? 3 : 4; size_t pstart = 14 + (size_t)hs;
        if (hs == 40 && comp == kBitfields) pstart += 12;
        if (pstart + (size_t)npal * es > n) { npal = (int)((n - pstart) / es); if (npal <= 0) return false; }
        for (int i = 0; i < npal; i++) { const uint8_t* e = d + pstart + (size_t)i * es; pal[i] = 0xFF000000u | ((uint32_t)e[2] << 16) | ((uint32_t)e[1] << 8) | e[0]; }
        for (int i = npal; i < 256; i++) pal[i] = 0xFF000000u;
    }
    if (dataOff == 0 || dataOff >= n) return false;
    const uint8_t* px = d + dataOff; size_t avail = n - dataOff;

    if (!Image_Alloc(out, w, h)) return false;
    #define ROW(y) ((topDown) ? (y) : (h - 1 - (y)))

    if (comp == kRLE8 || comp == kRLE4) {
        size_t i = 0; int x = 0, y = 0;                          /* y counts from the first row stored */
        for (size_t k = 0; k < (size_t)w * h; k++) out->px[k] = 0;
        while (i + 1 < avail && y < h) {
            uint8_t cnt = px[i], v = px[i + 1]; i += 2;
            if (cnt) {
                for (int k = 0; k < cnt && x < w; k++, x++) {
                    int idx = comp == kRLE8 ? v : ((k & 1) ? (v & 15) : (v >> 4));
                    out->px[(size_t)ROW(y) * w + x] = pal[idx];
                }
            } else if (v == 0) { x = 0; y++; }
            else if (v == 1) break;
            else if (v == 2) { if (i + 1 >= avail) break; x += px[i]; y += px[i + 1]; i += 2; }
            else {
                int run = v; size_t bytes = comp == kRLE8 ? (size_t)run : ((size_t)run + 1) / 2;
                if (i + bytes > avail) break;
                for (int k = 0; k < run && x < w; k++, x++) {
                    int idx = comp == kRLE8 ? px[i + k] : ((k & 1) ? (px[i + k / 2] & 15) : (px[i + k / 2] >> 4));
                    out->px[(size_t)ROW(y) * w + x] = pal[idx];
                }
                i += (bytes + 1) & ~(size_t)1;
            }
        }
        return true;
    }

    size_t rowBytes = (((size_t)w * bpp + 31) / 32) * 4;
    if ((uint64_t)rowBytes * h > avail) { /* a short file: decode what is there */ }
    Chan cr, cg, cb, ca;
    if (bpp == 16 || bpp == 32) {
        if (!masks[0] && !masks[1] && !masks[2]) {
            if (bpp == 16) { masks[0] = 0x7C00; masks[1] = 0x03E0; masks[2] = 0x001F; }
            else           { masks[0] = 0x00FF0000; masks[1] = 0x0000FF00; masks[2] = 0x000000FF; }
        }
    }
    MakeChan(&cr, masks[0]); MakeChan(&cg, masks[1]); MakeChan(&cb, masks[2]); MakeChan(&ca, masks[3]);
    bool anyAlpha = false;
    for (int y = 0; y < h; y++) {
        size_t ro = (size_t)y * rowBytes;
        if (ro + rowBytes > avail) { if (ro >= avail) break; }
        const uint8_t* row = px + ro;
        uint32_t* dst = out->px + (size_t)ROW(y) * w;
        size_t have = avail - ro; if (have > rowBytes) have = rowBytes;
        for (int x = 0; x < w; x++) {
            uint32_t c = 0xFF000000u;
            if (bpp <= 8) {
                int bit = x * bpp; size_t bi = (size_t)bit >> 3; if (bi >= have) break;
                int idx = bpp == 8 ? row[bi] : (row[bi] >> (8 - bpp - (bit & 7))) & ((1 << bpp) - 1);
                c = pal[idx];
            } else if (bpp == 24) {
                size_t o = (size_t)x * 3; if (o + 2 >= have) break;
                c = 0xFF000000u | ((uint32_t)row[o + 2] << 16) | ((uint32_t)row[o + 1] << 8) | row[o];
            } else {
                size_t o = (size_t)x * (bpp / 8); if (o + bpp / 8 > have) break;
                uint32_t v = bpp == 16 ? le16(row + o) : le32(row + o);
                uint32_t a = ca.mask ? Extract(&ca, v) : 255;
                if (a) anyAlpha = true;
                c = (a << 24) | (Extract(&cr, v) << 16) | (Extract(&cg, v) << 8) | Extract(&cb, v);
            }
            dst[x] = c;
        }
    }
    if (bpp == 32 && ca.mask && !anyAlpha) for (size_t k = 0; k < (size_t)w * h; k++) out->px[k] |= 0xFF000000u;   /* an unused fourth byte */
    #undef ROW
    return true;
}
