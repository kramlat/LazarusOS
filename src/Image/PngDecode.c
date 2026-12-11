/*
 * PngDecode.c - PNG (all colour types and depths, Adam7 interlacing, tRNS transparency) into 0xAARRGGBB
 *
 * Reads the chunks in order, collects the IDAT data, inflates it in one go (the raw size is known from the header) and
 * undoes the five scanline filters. Gamma and colour-profile chunks are ignored: the picture is shown as its numbers say.
 */
#include "Image/ImageDecode.h"
#include "Image/ImageMem.h"
#include <string.h>

static uint32_t be32(const uint8_t* p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }

typedef struct { int w, h, depth, ctype, interlace; int channels, bitsPerPixel; } Hdr;

static int Paeth(int a, int b, int c) {
    int p = a + b - c, pa = p > a ? p - a : a - p, pb = p > b ? p - b : b - p, pc = p > c ? p - c : c - p;
    return (pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c);
}

/* the filtered rows of one (sub)image at `data`: w x h pixels, returns the number of bytes used or 0 on a bad filter byte */
static size_t Unfilter(uint8_t* data, int w, int h, int bpp, size_t rowBytes) {
    if (w <= 0 || h <= 0) return 0;
    uint8_t* prev = NULL;
    size_t step = rowBytes + 1;
    for (int y = 0; y < h; y++) {
        uint8_t* row = data + (size_t)y * step;
        uint8_t ft = row[0]; uint8_t* r = row + 1;
        if (ft > 4) return 0;
        for (size_t i = 0; i < rowBytes; i++) {
            int a = i >= (size_t)bpp ? r[i - bpp] : 0, b = prev ? prev[i] : 0, c = (prev && i >= (size_t)bpp) ? prev[i - bpp] : 0, x = r[i];
            switch (ft) { case 1: x += a; break; case 2: x += b; break; case 3: x += (a + b) >> 1; break; case 4: x += Paeth(a, b, c); break;  default: break; }
            r[i] = (uint8_t)x;
        }
        prev = r;
    }
    return step * (size_t)h;
}

/* a 16-bit sample (big-endian pair) as 0..255, rounded the way the conversion is normally done */
static int C16(const uint8_t* p) { int v = (p[0] << 8) | p[1]; return (v * 255 + 32767) / 65535; }

static uint32_t Sample(const uint8_t* row, int x, const Hdr* hd, const uint32_t* pal, int npal, const uint8_t* trns, int ntrns, uint8_t trRGB[6]) {
    int d = hd->depth;
    switch (hd->ctype) {
    case 0: {                                                        /* grey */
        int v, max = (1 << d) - 1;
        if (d == 16) { v = (row[x * 2] << 8) | row[x * 2 + 1]; } else if (d == 8) v = row[x]; else { int bit = x * d; v = (row[bit >> 3] >> (8 - d - (bit & 7))) & max; }
        int g = d == 16 ? (v * 255 + 32767) / 65535 : (d == 8 ? v : v * 255 / max);
        int a = 255;
        if (ntrns >= 2) { int t = (trns[0] << 8) | trns[1]; if (t == v) a = 0; }
        return ((uint32_t)a << 24) | ((uint32_t)g << 16) | ((uint32_t)g << 8) | (uint32_t)g;
    }
    case 2: {                                                        /* RGB */
        int r, g, b, a = 255;
        if (d == 8) { r = row[x * 3]; g = row[x * 3 + 1]; b = row[x * 3 + 2]; if (ntrns >= 6 && trRGB[1] == r && trRGB[3] == g && trRGB[5] == b && trRGB[0] == 0 && trRGB[2] == 0 && trRGB[4] == 0) a = 0; }
        else { r = C16(row + x * 6); g = C16(row + x * 6 + 2); b = C16(row + x * 6 + 4);
               if (ntrns >= 6 && memcmp(row + x * 6, trRGB, 6) == 0) a = 0; }
        return ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    }
    case 3: {                                                        /* palette */
        int idx;
        if (d == 8) idx = row[x]; else { int bit = x * d; idx = (row[bit >> 3] >> (8 - d - (bit & 7))) & ((1 << d) - 1); }
        if (idx >= npal) return 0xFF000000u;
        return pal[idx];
    }
    case 4: {                                                        /* grey + alpha */
        int g = d == 8 ? row[x * 2] : C16(row + x * 4), a = d == 8 ? row[x * 2 + 1] : C16(row + x * 4 + 2);
        return ((uint32_t)a << 24) | ((uint32_t)g << 16) | ((uint32_t)g << 8) | (uint32_t)g;
    }
    default: {                                                       /* 6: RGBA */
        if (d == 8) { int o = x * 4; return ((uint32_t)row[o + 3] << 24) | ((uint32_t)row[o] << 16) | ((uint32_t)row[o + 1] << 8) | row[o + 2]; }
        int o = x * 8;
        return ((uint32_t)C16(row + o + 6) << 24) | ((uint32_t)C16(row + o) << 16) | ((uint32_t)C16(row + o + 2) << 8) | (uint32_t)C16(row + o + 4);
    }
    }
}

bool Png_Decode(const uint8_t* d, size_t n, ImageRGBA* out) {
    out->w = out->h = 0; out->px = NULL;
    if (n < 8 + 25) return false;
    size_t pos = 8;
    Hdr hd = {0}; int haveHdr = 0;
    uint32_t pal[256]; int npal = 0;
    uint8_t trns[256]; int ntrns = 0; uint8_t trRGB[6] = {0};
    uint8_t* idat = NULL; size_t idatLen = 0, idatCap = 0;
    bool ok = false;
    uint8_t* raw = NULL;
    size_t rawSize = 0, off = 0;                  /* declared before the first `goto done`, which must not jump over an initialisation */
    int pw[7], ph[7], passes = 1, bpp = 0;
    long got = 0;

    while (pos + 12 <= n) {
        uint32_t len = be32(d + pos); const uint8_t* type = d + pos + 4; const uint8_t* body = d + pos + 8;
        if ((uint64_t)len > n - pos - 12) goto done;
        if (!memcmp(type, "IHDR", 4)) {
            if (len < 13) goto done;
            hd.w = (int)be32(body); hd.h = (int)be32(body + 4); hd.depth = body[8]; hd.ctype = body[9]; hd.interlace = body[12];
            if (hd.w <= 0 || hd.h <= 0 || hd.w > IMAGE_MAX_DIM || hd.h > IMAGE_MAX_DIM || (uint64_t)hd.w * hd.h > IMAGE_MAX_PIXELS) goto done;
            switch (hd.ctype) { case 0: hd.channels = 1; break; case 2: hd.channels = 3; break; case 3: hd.channels = 1; break;
                                case 4: hd.channels = 2; break; case 6: hd.channels = 4; break; default: goto done; }
            if (hd.depth != 1 && hd.depth != 2 && hd.depth != 4 && hd.depth != 8 && hd.depth != 16) goto done;
            if ((hd.ctype == 2 || hd.ctype == 4 || hd.ctype == 6) && hd.depth < 8) goto done;
            if (hd.ctype == 3 && hd.depth == 16) goto done;
            hd.bitsPerPixel = hd.channels * hd.depth; hd.interlace = hd.interlace ? 1 : 0;
            haveHdr = 1;
        } else if (!memcmp(type, "PLTE", 4)) {
            npal = (int)(len / 3); if (npal > 256) npal = 256;
            for (int i = 0; i < npal; i++) pal[i] = 0xFF000000u | ((uint32_t)body[i * 3] << 16) | ((uint32_t)body[i * 3 + 1] << 8) | body[i * 3 + 2];
        } else if (!memcmp(type, "tRNS", 4)) {
            ntrns = len > 256 ? 256 : (int)len; memcpy(trns, body, (size_t)ntrns);
            if (hd.ctype == 3) { for (int i = 0; i < ntrns && i < npal; i++) pal[i] = (pal[i] & 0x00FFFFFFu) | ((uint32_t)trns[i] << 24); }
            else if (hd.ctype == 2 && len >= 6) memcpy(trRGB, body, 6);
        } else if (!memcmp(type, "IDAT", 4)) {
            if (!haveHdr) goto done;
            if (idatLen + len > idatCap) {
                size_t nc = idatCap ? idatCap : 65536; while (nc < idatLen + len) nc *= 2;
                uint8_t* t = (uint8_t*)Img_Realloc(idat, nc); if (!t) goto done; idat = t; idatCap = nc;
            }
            memcpy(idat + idatLen, body, len); idatLen += len;
        } else if (!memcmp(type, "IEND", 4)) break;
        pos += 12 + (size_t)len;
    }
    if (!haveHdr || idatLen < 6 || (hd.ctype == 3 && npal == 0)) goto done;

    /* the raw (filtered) size */
    static const int px0[7] = {0,4,0,2,0,1,0}, py0[7] = {0,0,4,0,2,0,1}, dx[7] = {8,8,4,4,2,2,1}, dy[7] = {8,8,8,4,4,2,2};
    passes = hd.interlace ? 7 : 1;
    if (!hd.interlace) { pw[0] = hd.w; ph[0] = hd.h; rawSize = (size_t)hd.h * (1 + ((size_t)hd.w * hd.bitsPerPixel + 7) / 8); }
    else for (int p = 0; p < 7; p++) {
        pw[p] = (hd.w - px0[p] + dx[p] - 1) / dx[p]; ph[p] = (hd.h - py0[p] + dy[p] - 1) / dy[p];
        if (pw[p] > 0 && ph[p] > 0) rawSize += (size_t)ph[p] * (1 + ((size_t)pw[p] * hd.bitsPerPixel + 7) / 8);
    }
    raw = (uint8_t*)Img_Malloc(rawSize + 1);
    if (!raw) goto done;
    if ((idat[0] & 0x0F) != 8 || (idat[1] & 0x20)) goto done;      /* zlib: deflate, no preset dictionary */
    got = Inflate_Raw(idat + 2, idatLen - 2, raw, rawSize);
    if (got < (long)rawSize) goto done;

    if (!Image_Alloc(out, hd.w, hd.h)) goto done;
    bpp = (hd.bitsPerPixel + 7) / 8;
    for (int p = 0; p < passes; p++) {
        if (pw[p] <= 0 || ph[p] <= 0) continue;
        size_t rowBytes = ((size_t)pw[p] * hd.bitsPerPixel + 7) / 8;
        size_t used = Unfilter(raw + off, pw[p], ph[p], bpp, rowBytes);
        if (!used) { Image_Free(out); goto done; }
        for (int y = 0; y < ph[p]; y++) {
            const uint8_t* row = raw + off + (size_t)y * (rowBytes + 1) + 1;
            for (int x = 0; x < pw[p]; x++) {
                int ox = hd.interlace ? px0[p] + x * dx[p] : x, oy = hd.interlace ? py0[p] + y * dy[p] : y;
                out->px[(size_t)oy * hd.w + ox] = Sample(row, x, &hd, pal, npal, trns, ntrns, trRGB);
            }
        }
        off += used;
    }
    ok = true;
done:
    Img_Free(raw); Img_Free(idat);
    return ok;
}
