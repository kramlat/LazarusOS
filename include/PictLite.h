/* PictLite.h - a tiny PICT reader for the boot screens: version 2 pictures made of one PackBitsRect
 * (indexed colour, 1..8 bits per pixel, with a colour table), which is what scripts/mkpict.pl writes.
 * Freestanding, header-only, no allocation: the caller provides the index buffer. */
#ifndef PICTLITE_H
#define PICTLITE_H
#include <stdint.h>

typedef struct { uint16_t w, h; uint8_t pal[256][3]; uint8_t* idx; } PictLiteImage;

static inline uint16_t pl_be16(const uint8_t* p) { return (uint16_t)(p[0] << 8 | p[1]); }
static inline uint32_t pl_be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

/* Decodes into img (img->idx must hold maxPixels bytes). Returns 1 on success. */
static inline int PictLite_Decode(const uint8_t* d, uint32_t n, PictLiteImage* img, uint32_t maxPixels) {
    if (n < 40) return 0;
    const uint8_t* p = d + 10;                              /* picSize (2) + picFrame (8) */
    const uint8_t* end = d + n;
    while (p + 2 <= end) {
        uint16_t op = pl_be16(p); p += 2;
        if (op == 0x00FF) return 0;                         /* end without a bitmap */
        if (op == 0x0000 || op == 0x001E) continue;
        if (op == 0x0011) { p += 2; continue; }             /* version */
        if (op == 0x0C00) { p += 24; continue; }            /* header */
        if (op == 0x0001) { p += pl_be16(p); continue; }    /* clip region */
        if (op != 0x0098) return 0;                         /* something this reader does not do */
        if (p + 46 > end) return 0;
        uint16_t rowBytes = pl_be16(p) & 0x3FFF;
        int top = (int16_t)pl_be16(p + 2), left = (int16_t)pl_be16(p + 4), bottom = (int16_t)pl_be16(p + 6), right = (int16_t)pl_be16(p + 8);
        uint16_t packType = pl_be16(p + 12), pixelSize = pl_be16(p + 28);
        p += 46;
        int w = right - left, h = bottom - top;
        if (w <= 0 || h <= 0 || (uint32_t)w * (uint32_t)h > maxPixels || pixelSize != 8) return 0;
        if (p + 8 > end) return 0;
        uint32_t colors = (uint32_t)pl_be16(p + 6) + 1;
        p += 8;
        if (colors > 256 || p + colors * 8 > end) return 0;
        for (uint32_t i = 0; i < colors; i++, p += 8) {
            uint32_t v = pl_be16(p) & 0xFF; if (v > 255) v = i;
            img->pal[v][0] = p[2]; img->pal[v][1] = p[4]; img->pal[v][2] = p[6];   /* high bytes of the 16-bit components */
        }
        p += 18;                                            /* srcRect, dstRect, mode */
        img->w = (uint16_t)w; img->h = (uint16_t)h;
        for (int y = 0; y < h; y++) {
            uint32_t count;
            if (rowBytes > 250) { count = pl_be16(p); p += 2; } else { count = *p++; }
            if (packType == 1 || rowBytes < 8) { for (int x = 0; x < w; x++) img->idx[y * w + x] = p[x]; p += rowBytes; continue; }
            const uint8_t* q = p; const uint8_t* qe = p + count; int x = 0;
            if (qe > end) return 0;
            while (q < qe && x < w) {
                int8_t c = (int8_t)*q++;
                if (c >= 0) { int k = c + 1; while (k-- && x < w && q < qe) img->idx[y * w + x++] = *q++; }
                else if (c != -128) { int k = 1 - c; uint8_t v = *q++; while (k-- && x < w) img->idx[y * w + x++] = v; }
            }
            p = qe;
        }
        return 1;
    }
    return 0;
}
#endif
