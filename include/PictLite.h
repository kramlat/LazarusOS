/* PictLite.h - a tiny PICT reader: version 2 pictures made of one PackBitsRect
 * (indexed colour, 1, 2, 4 or 8 bits per pixel, with a colour table), which is what scripts/mkpict.pl writes and what
 * Mac paint programs saved their pictures as.
 * Freestanding, header-only, no allocation: the caller provides the index buffer. */
#ifndef PICTLITE_H
#define PICTLITE_H
#include <stdint.h>

typedef struct { uint16_t w, h; uint8_t pal[256][3]; uint8_t* idx; uint8_t row[1024]; } PictLiteImage;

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
        if (w <= 0 || h <= 0 || (uint32_t)w * (uint32_t)h > maxPixels) return 0;
        if (pixelSize != 1 && pixelSize != 2 && pixelSize != 4 && pixelSize != 8) return 0;
        if (rowBytes > sizeof(((PictLiteImage*)0)->row) || (uint32_t)w * pixelSize > (uint32_t)rowBytes * 8u) return 0;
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
        for (int y = 0; y < h; y++) {                       /* each row: PackBits-compressed (or raw), then spread out to one byte a pixel */
            uint8_t* row = img->row;
            if (packType == 1 || rowBytes < 8) {
                if (p + rowBytes > end) return 0;
                for (uint32_t i = 0; i < rowBytes; i++) row[i] = p[i];
                p += rowBytes;
            } else {
                uint32_t count;
                if (rowBytes > 250) { if (p + 2 > end) return 0; count = pl_be16(p); p += 2; } else { if (p + 1 > end) return 0; count = *p++; }
                const uint8_t* q = p; const uint8_t* qe = p + count; uint32_t x = 0;
                if (qe > end) return 0;
                while (q < qe && x < rowBytes) {
                    int8_t c = (int8_t)*q++;
                    if (c >= 0) { int k = c + 1; while (k-- && x < rowBytes && q < qe) row[x++] = *q++; }
                    else if (c != -128) { int k = 1 - c; if (q >= qe) break; uint8_t v = *q++; while (k-- && x < rowBytes) row[x++] = v; }
                }
                p = qe;
            }
            for (int x = 0; x < w; x++) {
                uint32_t bit = (uint32_t)x * pixelSize;
                img->idx[y * w + x] = (uint8_t)((row[bit >> 3] >> (8 - pixelSize - (bit & 7))) & ((1u << pixelSize) - 1));
            }
        }
        return 1;
    }
    return 0;
}
#endif
