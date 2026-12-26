/* picker.c - see picker.h. */
#include "picker.h"

#define T4(a, b, c, d) (((unsigned long)(a) << 24) | ((unsigned long)(b) << 16) | ((unsigned long)(c) << 8) | (unsigned long)(d))

static unsigned long be32(const unsigned char* p) { return ((unsigned long)p[0] << 24) | ((unsigned long)p[1] << 16) | ((unsigned long)p[2] << 8) | p[3]; }
static int be16(const unsigned char* p) { return (p[0] << 8) | p[1]; }

int pick_parse(const unsigned char* d, long n, Pick* p) {
    if (n < 14) return 0;
    p->type = be32(d); p->flags = (unsigned)be16(d + 4); p->cw = be16(d + 6); p->ch = be16(d + 8); p->ldef = be32(d + 10);
    return p->cw >= 8 && p->cw <= 400 && p->ch >= 8 && p->ch <= 400;
}

/* the standard Macintosh palettes: 4-bit (the System's 'clut' 4 order) and 8-bit (a 6 x 6 x 6 cube from white, ramps, black last) */
static unsigned pal4(int i) {
    static const unsigned t[16] = { 0xFFFFFF, 0xFCF305, 0xFF6402, 0xDD0806, 0xF20884, 0x4600A5, 0x0000D4, 0x02ABEA,
                                    0x1FB714, 0x006412, 0x562C05, 0x90713A, 0xC0C0C0, 0x808080, 0x404040, 0x000000 };
    return 0xFF000000u | t[i & 15];
}
static unsigned pal8(int i) {
    static const unsigned char ramp[10] = { 0xEE, 0xDD, 0xBB, 0xAA, 0x88, 0x77, 0x55, 0x44, 0x22, 0x11 };
    unsigned r, g, b;
    if (i < 215) { r = (unsigned)(255 - 51 * (i / 36)); g = (unsigned)(255 - 51 * ((i / 6) % 6)); b = (unsigned)(255 - 51 * (i % 6)); }
    else if (i == 255) { r = g = b = 0; }
    else {
        int k = (i - 215) / 10, v = ramp[(i - 215) % 10];
        r = k == 0 ? (unsigned)v : k == 3 ? (unsigned)v : 0; g = k == 1 ? (unsigned)v : k == 3 ? (unsigned)v : 0; b = k == 2 ? (unsigned)v : k == 3 ? (unsigned)v : 0;
    }
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

static int bits1(const unsigned char* img, const unsigned char* mask, int w, int h, unsigned* px) {   /* a 1-bit picture and its mask (or none) */
    int rb = (w + 7) / 8;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        int bit = (img[y * rb + x / 8] >> (7 - x % 8)) & 1, m = mask ? (mask[y * rb + x / 8] >> (7 - x % 8)) & 1 : 1;
        px[y * w + x] = !m ? 0 : bit ? 0xFF000000u : 0xFFFFFFFFu;
    }
    return 1;
}
static int indexed(const unsigned char* d, int w, int h, int bits, unsigned* px) {
    for (int i = 0; i < w * h; i++) {
        int v = bits == 8 ? d[i] : (i & 1) ? (d[i / 2] & 15) : (d[i / 2] >> 4);
        px[i] = bits == 8 ? pal8(v) : pal4(v);
    }
    return 1;
}
static int unpack_plane(const unsigned char* p, const unsigned char* end, unsigned char* out, int total) {   /* one RLE plane; the bytes it used, or 0 */
    const unsigned char* s = p; int n = 0;
    while (n < total && s < end) {
        unsigned c = *s++;
        if (c & 0x80) { int len = (int)c - 125; if (s >= end || n + len > total) return 0; for (int i = 0; i < len; i++) out[n++] = *s; s++; }
        else { int len = (int)c + 1; if (s + len > end || n + len > total) return 0; for (int i = 0; i < len; i++) out[n++] = *s++; }
    }
    return n == total ? (int)(s - p) : 0;
}
static int colour_entry(const unsigned char* rgb, long rl, const unsigned char* mask, int side, unsigned* px) {   /* an il32 / is32 with its 8-bit mask */
    static unsigned char pl[3][1024];
    const unsigned char* q = rgb; const unsigned char* end = rgb + rl; int total = side * side;
    for (int k = 0; k < 3; k++) { int u = unpack_plane(q, end, pl[k], total); if (!u) return 0; q += u; }
    for (int i = 0; i < total; i++) px[i] = ((unsigned)mask[i] << 24) | ((unsigned)pl[0][i] << 16) | ((unsigned)pl[1][i] << 8) | pl[2][i];
    return 1;
}

int icon_decode(unsigned long type, const unsigned char* d, long n, unsigned* px, int* w, int* h) {
    if (!d) return 0;
    if (type == T4('i','c','n','s')) {
        if (n < 8) return 0;
        const unsigned char *rgb = 0, *mask = 0, *rgb16 = 0, *mask16 = 0, *big = 0; long rl = 0, rl16 = 0, bl = 0;
        for (long o = 8; o + 8 <= n; ) {
            unsigned long et = be32(d + o), el = be32(d + o + 4); if (el < 8 || o + (long)el > n) break;
            if (et == T4('i','l','3','2')) { rgb = d + o + 8; rl = (long)el - 8; }
            else if (et == T4('l','8','m','k') && el - 8 >= 1024) mask = d + o + 8;
            else if (et == T4('i','s','3','2')) { rgb16 = d + o + 8; rl16 = (long)el - 8; }
            else if (et == T4('s','8','m','k') && el - 8 >= 256) mask16 = d + o + 8;
            else if (et == T4('I','C','N','#') && el - 8 >= 256) { big = d + o + 8; bl = (long)el - 8; }
            o += (long)el;
        }
        if (rgb && mask && colour_entry(rgb, rl, mask, 32, px)) { *w = 32; *h = 32; return 1; }
        if (rgb16 && mask16 && colour_entry(rgb16, rl16, mask16, 16, px)) { *w = 16; *h = 16; return 1; }
        if (big && bl >= 256) { *w = 32; *h = 32; return bits1(big, big + 128, 32, 32, px); }
        return 0;
    }
    if (type == T4('I','C','N','#')) { if (n < 256) return 0; *w = 32; *h = 32; return bits1(d, d + 128, 32, 32, px); }
    if (type == T4('I','C','O','N')) { if (n < 128) return 0; *w = 32; *h = 32; return bits1(d, 0, 32, 32, px); }
    if (type == T4('i','c','s','#') || type == T4('k','c','s','#')) { if (n < 64) return 0; *w = 16; *h = 16; return bits1(d, d + 32, 16, 16, px); }
    if (type == T4('i','c','m','#')) { if (n < 48) return 0; *w = 16; *h = 12; return bits1(d, d + 24, 16, 12, px); }
    if (type == T4('i','c','l','8')) { if (n < 1024) return 0; *w = 32; *h = 32; return indexed(d, 32, 32, 8, px); }
    if (type == T4('i','c','l','4')) { if (n < 512) return 0; *w = 32; *h = 32; return indexed(d, 32, 32, 4, px); }
    if (type == T4('i','c','s','8') || type == T4('k','c','s','8')) { if (n < 256) return 0; *w = 16; *h = 16; return indexed(d, 16, 16, 8, px); }
    if (type == T4('i','c','s','4') || type == T4('k','c','s','4')) { if (n < 128) return 0; *w = 16; *h = 16; return indexed(d, 16, 16, 4, px); }
    if (type == T4('i','c','m','8')) { if (n < 192) return 0; *w = 16; *h = 12; return indexed(d, 16, 12, 8, px); }
    if (type == T4('i','c','m','4')) { if (n < 96) return 0; *w = 16; *h = 12; return indexed(d, 16, 12, 4, px); }
    return 0;
}

int pat_decode(const unsigned char* d, long n, unsigned* px) {
    if (!d || n != 8) return 0;
    for (int y = 0; y < 32; y++) for (int x = 0; x < 32; x++) px[y * 32 + x] = ((d[y / 4] >> (7 - x / 4)) & 1) ? 0xFF000000u : 0xFFFFFFFFu;
    return 1;
}
