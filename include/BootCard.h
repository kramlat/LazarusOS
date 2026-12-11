/* BootCard.h - the startup card: a beveled grey frame holding the smiling sun, a caption, and (in the
 * second stage) a progress bar, over the 50% grey checkerboard.
 *
 * Stage 1, drawn by the EFI loader: "Welcome to LazarusOS". Stage 2, drawn by the kernel: the same card
 * with "LazarusOS is starting..." and a progress bar, as the system initializes. One renderer, used by
 * both, so the two stages are the same picture: raw pixels into a linear 32-bit framebuffer, a built-in
 * 8x16 font, and the sun from PICT -16506 (PictLite.h). Header-only and freestanding. */
#ifndef BOOTCARD_H
#define BOOTCARD_H
#include <stdint.h>
#include "PictLite.h"
#include "bootfont8x16.h"

typedef struct {
    uint8_t* fb; uint32_t pitch, w, h;                    /* the framebuffer */
    uint32_t (*pack)(uint8_t r, uint8_t g, uint8_t b);   /* RGB -> the framebuffer's pixel format */
    uint32_t fillRGB, fillHiRGB;                          /* progress fill and its highlight row as 0xRRGGBB; 0 = the default periwinkle */
} BootCardFB;

#define BC_W 272
#define BC_H 276
#define BC_PIC_W 250
#define BC_PIC_H 185

static inline void bc_rect(const BootCardFB* f, int x, int y, int w, int h, uint32_t px) {
    for (int j = y < 0 ? 0 : y; j < y + h && j < (int)f->h; j++) {
        uint32_t* row = (uint32_t*)(f->fb + (uint64_t)j * f->pitch);
        for (int i = x < 0 ? 0 : x; i < x + w && i < (int)f->w; i++) row[i] = px;
    }
}
static inline void bc_checker(const BootCardFB* f) {
    uint32_t wh = f->pack(255, 255, 255), bk = f->pack(0, 0, 0);
    for (uint32_t y = 0; y < f->h; y++) {
        uint32_t* row = (uint32_t*)(f->fb + (uint64_t)y * f->pitch);
        for (uint32_t x = 0; x < f->w; x++) row[x] = ((x ^ y) & 1) ? wh : bk;
    }
}
static inline int bc_strlen(const char* s) { int n = 0; while (s[n]) n++; return n; }
static inline void bc_text(const BootCardFB* f, int x, int y, const char* s, uint32_t px) {
    for (; *s; s++, x += 8) {
        unsigned c = (unsigned char)*s; if (c < 32 || c > 126) c = '?';
        const uint8_t* g = kBootFont8x16[c - 32];
        for (int r = 0; r < 16; r++) for (int b = 0; b < 8; b++)
            if (g[r] & (0x80 >> b)) { int X = x + b, Y = y + r; if (X >= 0 && Y >= 0 && X < (int)f->w && Y < (int)f->h) ((uint32_t*)(f->fb + (uint64_t)Y * f->pitch))[X] = px; }
    }
}
static inline void bc_origin(const BootCardFB* f, int* x0, int* y0) {
    *x0 = ((int)f->w - BC_W) / 2; *y0 = ((int)f->h - BC_H) / 2 - 3;
    if (*x0 < 0) *x0 = 0;
    if (*y0 < 0) *y0 = 0;
}

/* The progress bar: a black track in a thin bevel, filled lavender from the left. */
static inline void bc_progress(const BootCardFB* f, int percent) {
    int x0, y0; bc_origin(f, &x0, &y0);
    int x = x0 + 14, y = y0 + 242, w = 246, h = 19;
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    bc_rect(f, x, y, w, 1, f->pack(0x4A, 0x4A, 0x4A)); bc_rect(f, x, y, 1, h, f->pack(0x4A, 0x4A, 0x4A));       /* sunken: dark top/left */
    bc_rect(f, x, y + h - 1, w, 1, f->pack(0xE8, 0xE8, 0xE8)); bc_rect(f, x + w - 1, y, 1, h, f->pack(0xE8, 0xE8, 0xE8));
    bc_rect(f, x + 1, y + 1, w - 2, h - 2, f->pack(0, 0, 0));
    int fill = (w - 4) * percent / 100;
    if (fill > 0) { uint32_t c1 = f->fillRGB ? f->fillRGB : 0x9D99D6u, c2 = f->fillHiRGB ? f->fillHiRGB : 0xC4C1EAu;
        bc_rect(f, x + 2, y + 2, fill, h - 4, f->pack((uint8_t)(c1 >> 16), (uint8_t)(c1 >> 8), (uint8_t)c1)); bc_rect(f, x + 2, y + 2, fill, 1, f->pack((uint8_t)(c2 >> 16), (uint8_t)(c2 >> 8), (uint8_t)c2)); }
}

/* Draws the whole card. caption is the line under the picture; centered for stage 1; progress < 0 = no bar. */
static inline void bc_card(const BootCardFB* f, const uint8_t* pict, uint32_t pictSize, const char* caption, int centered, int progress) {
    int x0, y0; bc_origin(f, &x0, &y0);
    uint32_t face = f->pack(0xB6, 0xB6, 0xB6), hi = f->pack(0xF0, 0xF0, 0xF0), lo = f->pack(0x4D, 0x4D, 0x4D), deep = f->pack(0x22, 0x22, 0x22);
    /* outer frame: highlight top/left, shadow bottom/right */
    bc_rect(f, x0, y0, BC_W, BC_H, face);
    bc_rect(f, x0, y0, BC_W, 2, hi); bc_rect(f, x0, y0, 2, BC_H, hi);
    bc_rect(f, x0 + 2, y0 + BC_H - 4, BC_W - 2, 4, lo); bc_rect(f, x0 + BC_W - 4, y0 + 2, 4, BC_H - 2, lo);
    bc_rect(f, x0 + 1, y0 + BC_H - 1, BC_W - 1, 1, deep); bc_rect(f, x0 + BC_W - 1, y0 + 1, 1, BC_H - 1, deep);
    /* the picture well: sunken */
    int px0 = x0 + 10, py0 = y0 + 11;
    bc_rect(f, px0, py0, BC_PIC_W + 4, BC_PIC_H + 4, f->pack(0x55, 0x55, 0x55));
    bc_rect(f, px0 + 2, py0 + BC_PIC_H + 2, BC_PIC_W + 2, 2, hi); bc_rect(f, px0 + BC_PIC_W + 2, py0 + 2, 2, BC_PIC_H + 2, hi);
    bc_rect(f, px0 + 2, py0 + 2, BC_PIC_W, BC_PIC_H, f->pack(255, 255, 255));
    /* the sun */
    static uint8_t idx[BC_PIC_W * BC_PIC_H]; static PictLiteImage img;
    img.idx = idx;
    if (pict && PictLite_Decode(pict, pictSize, &img, sizeof idx)) {
        uint32_t cache[256]; for (int i = 0; i < 256; i++) cache[i] = f->pack(img.pal[i][0], img.pal[i][1], img.pal[i][2]);
        for (int y = 0; y < img.h && y < BC_PIC_H; y++) {
            uint32_t* row = (uint32_t*)(f->fb + (uint64_t)(py0 + 2 + y) * f->pitch);
            for (int x = 0; x < img.w && x < BC_PIC_W; x++) if (px0 + 2 + x < (int)f->w && py0 + 2 + y < (int)f->h) row[px0 + 2 + x] = cache[idx[y * img.w + x]];
        }
    }
    /* the caption */
    uint32_t ink = f->pack(0x1E, 0x1E, 0x1E);
    int cx = centered ? x0 + (BC_W - 8 * bc_strlen(caption)) / 2 : x0 + 14;
    bc_text(f, cx, y0 + (centered ? 226 : 217), caption, ink);
    if (progress >= 0) bc_progress(f, progress);
}
#endif
