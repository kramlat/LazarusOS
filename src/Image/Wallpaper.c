/* Wallpaper.c - laying a picture out on a screen-sized buffer (see include/Image/Wallpaper.h) */
#include "Image/Wallpaper.h"
#include "Image/ImageMem.h"

static inline uint32_t Flat(uint32_t p, uint32_t bg) {                     /* a pixel laid over the background colour */
    unsigned a = p >> 24;
    if (a == 255) return p & 0xFFFFFF;
    unsigned r = (p >> 16) & 255, g = (p >> 8) & 255, b = p & 255, R = (bg >> 16) & 255, G = (bg >> 8) & 255, B = bg & 255;
    return ((r * a + R * (255 - a) + 127) / 255) << 16 | ((g * a + G * (255 - a) + 127) / 255) << 8 | ((b * a + B * (255 - a) + 127) / 255);
}

static inline uint32_t BgAt(int x, int y, uint32_t bg, const uint32_t* tile, int tw, int th) {   /* the background at a screen position: the pattern, else the colour */
    if (tile && tw > 0 && th > 0) return tile[(size_t)(y % th) * tw + (x % tw)] & 0xFFFFFF;
    return bg & 0xFFFFFF;
}

/* Resample the box (bx, by, bw, bh) of img into the dw x dh rectangle at (dx, dy) of out (pitch sw). Where the picture is being
 * made smaller the colours of the source pixels under each output pixel are averaged (a box filter); where it is being made
 * larger the four nearest are blended bilinearly. All integer, 16.16 positions. */
static void Resample(const ImageRGBA* img, int bx, int by, int bw, int bh, uint32_t bg, uint32_t* out, int sw, int dx, int dy, int dw, int dh) {
    uint64_t stepX = ((uint64_t)bw << 16) / (uint32_t)dw, stepY = ((uint64_t)bh << 16) / (uint32_t)dh;
    for (int y = 0; y < dh; y++) {
        uint64_t y0 = ((uint64_t)by << 16) + stepY * (uint32_t)y, y1 = y0 + stepY;
        for (int x = 0; x < dw; x++) {
            uint64_t x0 = ((uint64_t)bx << 16) + stepX * (uint32_t)x, x1 = x0 + stepX;
            uint32_t px;
            if (stepX > 0x10000 || stepY > 0x10000) {                      /* shrinking in at least one direction: average the area */
                int ix0 = (int)(x0 >> 16), ix1 = (int)((x1 - 1) >> 16), iy0 = (int)(y0 >> 16), iy1 = (int)((y1 - 1) >> 16);
                if (ix1 >= img->w) { ix1 = img->w - 1; }
                if (iy1 >= img->h) { iy1 = img->h - 1; }
                uint64_t r = 0, g = 0, b = 0, wsum = 0;
                for (int j = iy0; j <= iy1; j++) {
                    uint64_t ya = (uint64_t)j << 16, yb = ya + 0x10000;
                    uint64_t wy = (yb < y1 ? yb : y1) - (ya > y0 ? ya : y0);
                    for (int i = ix0; i <= ix1; i++) {
                        uint64_t xa = (uint64_t)i << 16, xb = xa + 0x10000;
                        uint64_t wx = (xb < x1 ? xb : x1) - (xa > x0 ? xa : x0);
                        uint64_t w = (wx * wy) >> 16;
                        uint32_t c = Flat(img->px[(size_t)j * img->w + i], bg);
                        r += w * ((c >> 16) & 255); g += w * ((c >> 8) & 255); b += w * (c & 255); wsum += w;
                    }
                }
                if (!wsum) wsum = 1;
                px = (uint32_t)((r + wsum / 2) / wsum) << 16 | (uint32_t)((g + wsum / 2) / wsum) << 8 | (uint32_t)((b + wsum / 2) / wsum);
            } else {                                                        /* enlarging: bilinear about the pixel centres */
                int64_t cx = (int64_t)((x0 + x1) / 2) - 0x8000, cy = (int64_t)((y0 + y1) / 2) - 0x8000;
                int ix = (int)(cx >> 16), iy = (int)(cy >> 16);
                unsigned fx = (unsigned)(cx & 0xFFFF) >> 8, fy = (unsigned)(cy & 0xFFFF) >> 8;      /* 0..255 */
                int ax = ix < 0 ? 0 : ix, bx2 = ix + 1 >= img->w ? img->w - 1 : ix + 1, ay = iy < 0 ? 0 : iy, by2 = iy + 1 >= img->h ? img->h - 1 : iy + 1;
                if (ax >= img->w) { ax = img->w - 1; }
                if (ay >= img->h) { ay = img->h - 1; }
                uint32_t c00 = Flat(img->px[(size_t)ay * img->w + ax], bg), c10 = Flat(img->px[(size_t)ay * img->w + bx2], bg);
                uint32_t c01 = Flat(img->px[(size_t)by2 * img->w + ax], bg), c11 = Flat(img->px[(size_t)by2 * img->w + bx2], bg);
                px = 0;
                for (int s = 16; s >= 0; s -= 8) {
                    unsigned a = (c00 >> s) & 255, b = (c10 >> s) & 255, c = (c01 >> s) & 255, d = (c11 >> s) & 255;
                    unsigned top = a * (256 - fx) + b * fx, bot = c * (256 - fx) + d * fx;
                    px |= ((top * (256 - fy) + bot * fy + 32768) >> 16) << s;
                }
            }
            out[(size_t)(dy + y) * sw + dx + x] = 0xFF000000u | px;
        }
    }
}

bool Wallpaper_Compose(const ImageRGBA* img, int mode, int sw, int sh, uint32_t bg, const uint32_t* tile, int tw, int th, uint32_t* out) {
    if (!img || !img->px || img->w <= 0 || img->h <= 0 || sw <= 0 || sh <= 0 || !out) return false;
    int w = img->w, h = img->h;
    switch (mode) {
    case WP_TILE:
        for (int y = 0; y < sh; y++) for (int x = 0; x < sw; x++) out[(size_t)y * sw + x] = 0xFF000000u | Flat(img->px[(size_t)(y % h) * w + (x % w)], bg);
        return true;
    case WP_CENTER: {
        for (int y = 0; y < sh; y++) for (int x = 0; x < sw; x++) out[(size_t)y * sw + x] = 0xFF000000u | BgAt(x, y, bg, tile, tw, th);
        int ox = (sw - w) / 2, oy = (sh - h) / 2;                           /* may be negative: the picture is cropped */
        for (int y = 0; y < sh; y++) {
            int py = y - oy; if (py < 0 || py >= h) continue;
            for (int x = 0; x < sw; x++) { int px = x - ox; if (px < 0 || px >= w) continue; out[(size_t)y * sw + x] = 0xFF000000u | Flat(img->px[(size_t)py * w + px], BgAt(x, y, bg, tile, tw, th)); }
        }
        return true; }
    case WP_SCALE:
        Resample(img, 0, 0, w, h, bg, out, sw, 0, 0, sw, sh);
        return true;
    case WP_FILL: {                                                         /* cover: crop the picture to the screen's shape */
        int bw = w, bh = h, bx = 0, by = 0;
        if ((int64_t)w * sh > (int64_t)h * sw) { bw = (int)((int64_t)h * sw / sh); if (bw < 1) bw = 1; bx = (w - bw) / 2; }
        else { bh = (int)((int64_t)w * sh / sw); if (bh < 1) bh = 1; by = (h - bh) / 2; }
        Resample(img, bx, by, bw, bh, bg, out, sw, 0, 0, sw, sh);
        return true; }
    case WP_FIT: {
        for (int y = 0; y < sh; y++) for (int x = 0; x < sw; x++) out[(size_t)y * sw + x] = 0xFF000000u | BgAt(x, y, bg, tile, tw, th);
        int dw = sw, dh = sh;
        if ((int64_t)w * sh > (int64_t)h * sw) { dh = (int)((int64_t)h * sw / w); if (dh < 1) dh = 1; }
        else { dw = (int)((int64_t)w * sh / h); if (dw < 1) dw = 1; }
        Resample(img, 0, 0, w, h, bg, out, sw, (sw - dw) / 2, (sh - dh) / 2, dw, dh);
        return true; }
        default: break;
    }
    return false;
}
