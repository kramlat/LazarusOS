/*
 * GifDecode.c - GIF87a / GIF89a: the first picture of the file, with its palette, transparency and interlacing
 *
 * The picture is placed on the logical screen the file declares; what the image does not cover is the background colour
 * (opaque), and a pixel of the transparent colour index gets alpha 0. Animation frames after the first are ignored.
 */
#include "Image/ImageDecode.h"
#include "Image/ImageMem.h"
#include <string.h>

static uint32_t le16(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8); }

/* the LZW data blocks starting at *pos are decoded into idx (w*h bytes); returns false on a damaged stream */
static bool Lzw(const uint8_t* d, size_t n, size_t* pos, uint8_t* idx, size_t total, int minCode) {
    if (minCode < 2 || minCode > 8) return false;
    int clear = 1 << minCode, eoi = clear + 1, next = clear + 2, size = minCode + 1, prev = -1;
    uint16_t prefix[4096]; uint8_t suffix[4096], stack[4097];
    for (int i = 0; i < clear; i++) { prefix[i] = 0xFFFF; suffix[i] = (uint8_t)i; }
    uint32_t bits = 0; int nb = 0; size_t out = 0;
    size_t p = *pos; int blockLeft = 0;
    for (;;) {
        while (nb < size) {                                           /* refill from the sub-blocks */
            if (blockLeft == 0) { if (p >= n) return out == total; blockLeft = d[p++]; if (blockLeft == 0) { *pos = p; goto finished; } }
            if (p >= n) return false;
            bits |= (uint32_t)d[p++] << nb; nb += 8; blockLeft--;
        }
        int code = (int)(bits & ((1u << size) - 1)); bits >>= size; nb -= size;
        if (code == clear) { next = clear + 2; size = minCode + 1; prev = -1; continue; }
        if (code == eoi) break;
        int sp = 0, cur = code;
        if (prev == -1) { if (code >= clear) return false; if (out < total) idx[out++] = (uint8_t)code; prev = code; continue; }
        if (code >= next) { if (code > next) return false; cur = prev; stack[sp++] = 0; /* placeholder, set below */ }
        while (cur >= clear) { if (sp >= 4096) return false; stack[sp++] = suffix[cur]; cur = prefix[cur]; if (cur == 0xFFFF) return false; }
        stack[sp++] = suffix[cur];
        uint8_t first = suffix[cur];
        if (code >= next) stack[0] = first;                           /* KwKwK: the new entry ends with its own first byte */
        while (sp > 0 && out < total) idx[out++] = stack[--sp];
        if (next < 4096) { prefix[next] = (uint16_t)prev; suffix[next] = first; next++; if (next == (1 << size) && size < 12) size++; }
        prev = code;
    }
    /* after the end code: the rest of its block and any blocks up to the terminator */
    p += (size_t)blockLeft; blockLeft = 0;
    while (p < n) { uint8_t sz = d[p++]; if (!sz) break; p += sz; }
    *pos = p;
finished:
    return out > 0;
}

/* the picture row an interlaced file's y-th stored row belongs to: rows 0,8,16.. then 4,12.. then 2,6,10.. then 1,3,5.. */
static int GifRow(int y, int h) {
    static const int start[4] = {0,4,2,1}, step[4] = {8,8,4,2};
    for (int p = 0; p < 4; p++) {
        int cnt = (h - start[p] + step[p] - 1) / step[p];
        if (y < cnt) return start[p] + y * step[p];
        y -= cnt;
    }
    return 0;
}

bool Gif_Decode(const uint8_t* d, size_t n, ImageRGBA* out) {
    out->w = out->h = 0; out->px = NULL;
    if (n < 13) return false;
    int sw = (int)le16(d + 6), sh = (int)le16(d + 8); uint8_t flags = d[10], bgIndex = d[11];
    size_t pos = 13;
    uint32_t gpal[256]; int ng = 0;
    if (flags & 0x80) {
        ng = 2 << (flags & 7);
        if (pos + (size_t)ng * 3 > n) return false;
        for (int i = 0; i < ng; i++) gpal[i] = 0xFF000000u | ((uint32_t)d[pos + i * 3] << 16) | ((uint32_t)d[pos + i * 3 + 1] << 8) | d[pos + i * 3 + 2];
        pos += (size_t)ng * 3;
    }
    int transparent = -1;
    while (pos < n) {
        uint8_t b = d[pos++];
        if (b == 0x21) {                                            /* extension */
            if (pos >= n) return false;
            uint8_t label = d[pos++];
            if (label == 0xF9 && pos + 5 <= n && d[pos] >= 4) { if (d[pos + 1] & 1) transparent = d[pos + 4]; }
            while (pos < n) { uint8_t sz = d[pos++]; if (sz == 0) break; pos += sz; }
        } else if (b == 0x2C) {                                     /* image */
            if (pos + 9 > n) return false;
            int ix = (int)le16(d + pos), iy = (int)le16(d + pos + 2), iw = (int)le16(d + pos + 4), ih = (int)le16(d + pos + 6); uint8_t f = d[pos + 8];
            pos += 9;
            uint32_t pal[256]; int np = ng;
            memcpy(pal, gpal, sizeof gpal);
            if (f & 0x80) {
                np = 2 << (f & 7);
                if (pos + (size_t)np * 3 > n) return false;
                for (int i = 0; i < np; i++) pal[i] = 0xFF000000u | ((uint32_t)d[pos + i * 3] << 16) | ((uint32_t)d[pos + i * 3 + 1] << 8) | d[pos + i * 3 + 2];
                pos += (size_t)np * 3;
            }
            if (np == 0 || iw <= 0 || ih <= 0 || pos >= n) return false;
            if (sw <= 0 || sh <= 0) { sw = ix + iw; sh = iy + ih; }
            if ((uint64_t)iw * ih > IMAGE_MAX_PIXELS) return false;
            uint8_t* idx = (uint8_t*)Img_Calloc((size_t)iw * ih, 1);
            if (!idx) return false;
            int minCode = d[pos++];
            if (!Lzw(d, n, &pos, idx, (size_t)iw * ih, minCode)) { Img_Free(idx); return false; }
            if (!Image_Alloc(out, sw, sh)) { Img_Free(idx); return false; }
            uint32_t bg = (ng && bgIndex < ng && transparent != bgIndex) ? gpal[bgIndex] : 0x00000000u;
            for (size_t k = 0; k < (size_t)sw * sh; k++) out->px[k] = bg;
            for (int y = 0; y < ih; y++) {
                int dy = (f & 0x40) ? GifRow(y, ih) : y;
                int py = iy + dy; if (py < 0 || py >= sh) continue;
                for (int x = 0; x < iw; x++) {
                    int px2 = ix + x; if (px2 < 0 || px2 >= sw) continue;
                    int ci = idx[(size_t)y * iw + x];
                    if (ci == transparent) continue;                 /* leaves the background (alpha 0 when there is none) */
                    out->px[(size_t)py * sw + px2] = ci < np ? pal[ci] : 0xFF000000u;
                }
            }
            Img_Free(idx);
            return true;
        } else if (b == 0x3B) break;
        else return false;
    }
    return false;
}
