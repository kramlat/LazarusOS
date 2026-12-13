/* screenshot.c - Command-Shift-6: the screen as a picture clipping on the root of the boot volume.
 * The frame buffer is read once, mapped onto the standard Macintosh 8-bit palette (the same one the icon families use), packed
 * with PackBits row by row and wrapped as a PICT version 2 (one PackBitsRect with a colour table): what scripts/mkpict.pl writes
 * and every Mac picture tool reads. A clipping is made with Clipping_Create, the Clipboard gets the bytes with PutScrap; the
 * shutter is the System file's 'snd ' 2048. The area shots track a rubber band with the crosshair cursor, as Clipping_DragOut tracks a drag. */
#include "Finder/screenshot.h"
#include "Finder/clipping.h"
#include "Finder/folder_window.h"
#include "FileMgr/file_manager.h"
#include "FS/vfs.h"
#include "Image/ImageMem.h"
#include "SoundManager/SoundManager.h"
#include "ResourceMgr/ResourceMgr.h"
#include "ScrapManager/Scrap.h"
#include "EventManager/event_manager.h"
#include "ProcessMgr/ProcessMgr.h"
#include "EventManager/EventGlobals.h"
#include "EventManager/ModernInput.h"
#include "PS2Controller.h"
#include "QuickDraw/QuickDraw.h"
#include "WindowManager/WindowManagerInternal.h"
#include "Platform/x86_64/hal_boot.h"
#include "main.h"
#include <string.h>

#define kShutterSound 2048              /* 'snd ' in the System file: the camera click (scripts/mksystemsnd.pl) */
#define MAX_SIDE      8192              /* a picture's width and height are 16-bit and rowBytes keeps its top two bits for flags */

static uint8_t gPal[256][3];            /* the standard Macintosh 8-bit palette */
static uint8_t gGrayIdx[256];           /* the palette entry nearest to a gray level */
static bool    gPalReady;

/* The palette as the System's 'clut' 8 has it: the 6x6x6 colour cube from white (index 0), then 10-step ramps of red, green, blue
 * and gray, and black last. */
static void prepare_palette(void) {
    if (gPalReady) return;
    int n = 0;
    for (int r = 0; r < 6; r++) for (int g = 0; g < 6; g++) for (int b = 0; b < 6; b++) {
        if (r == 5 && g == 5 && b == 5) continue;                       /* black is the last entry */
        gPal[n][0] = (uint8_t)(255 - 51 * r); gPal[n][1] = (uint8_t)(255 - 51 * g); gPal[n][2] = (uint8_t)(255 - 51 * b); n++;
    }
    static const uint8_t ramp[10] = { 0xEE, 0xDD, 0xBB, 0xAA, 0x88, 0x77, 0x55, 0x44, 0x22, 0x11 };
    for (int c = 0; c < 4; c++) for (int i = 0; i < 10; i++) {
        gPal[n][0] = (c == 0 || c == 3) ? ramp[i] : 0;
        gPal[n][1] = (c == 1 || c == 3) ? ramp[i] : 0;
        gPal[n][2] = (c == 2 || c == 3) ? ramp[i] : 0;
        n++;
    }
    gPal[n][0] = gPal[n][1] = gPal[n][2] = 0;                           /* black */
    for (int v = 0; v < 256; v++) {                                     /* grays: the cube's diagonal, the gray ramp and black */
        int best = 0, bestD = 1 << 20;
        for (int i = 0; i < 256; i++) {
            if (gPal[i][0] != gPal[i][1] || gPal[i][1] != gPal[i][2]) continue;
            int d = v - gPal[i][0]; if (d < 0) d = -d;
            if (d < bestD) { bestD = d; best = i; }
        }
        gGrayIdx[v] = (uint8_t)best;
    }
    gPalReady = true;
}

static uint8_t palette_index(int r, int g, int b) {
    int mx = r > g ? (r > b ? r : b) : (g > b ? g : b), mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
    if (mx - mn <= 10) return gGrayIdx[(r + g + b) / 3];                /* grays go to the finer gray ramp */
    int ri = (255 - r + 25) / 51, gi = (255 - g + 25) / 51, bi = (255 - b + 25) / 51;
    int idx = ri * 36 + gi * 6 + bi;
    return (uint8_t)(idx == 215 ? 255 : idx);                           /* the cube's last cell is black, which sits at 255 */
}

/* PackBits: runs of three or more as (1 - n, byte), the rest as literals (n - 1, bytes ...). Returns the packed length. */
static size_t packbits(const uint8_t* s, int n, uint8_t* o) {
    size_t out = 0;
    int i = 0;
    while (i < n) {
        int run = 1;
        while (i + run < n && s[i + run] == s[i] && run < 128) run++;
        if (run >= 3) { o[out++] = (uint8_t)(1 - run); o[out++] = s[i]; i += run; continue; }
        int lit = 0;
        while (i + lit < n && lit < 128) {
            if (i + lit + 2 < n && s[i + lit] == s[i + lit + 1] && s[i + lit] == s[i + lit + 2]) break;
            lit++;
        }
        if (lit == 0) lit = 1;
        o[out++] = (uint8_t)(lit - 1);
        memcpy(o + out, s + i, (size_t)lit);
        out += (size_t)lit; i += lit;
    }
    return out;
}

static void be16(uint8_t* p, unsigned v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void be32(uint8_t* p, unsigned long v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }

/* The w by h area of the frame buffer at (x0, y0) as a PICT; the bytes are Img_Malloc'ed (the caller frees them), NULL when it cannot be built. */
static uint8_t* build_pict(int x0, int y0, int w, int h, long* outLen) {
    const uint32_t* fb = (const uint32_t*)framebuffer;
    int stride = (int)(fb_pitch / 4);
    int rowBytes = w;
    size_t rowMax = (size_t)w + (size_t)(w + 127) / 128 + 2;            /* packed row worst case, plus its length byte(s) */
    size_t head = 10 + 4 + 2 + 24 + 2 + 46 + 8 + 256 * 8 + 8 + 8 + 2;     /* everything but the pixel rows */
    size_t cap = head + (size_t)h * (rowMax + 2) + 4;
    uint8_t* pict = Img_Malloc(cap);
    uint8_t* row = Img_Malloc((size_t)w);
    if (!pict || !row) { if (pict) Img_Free(pict); if (row) Img_Free(row); return NULL; }

    uint8_t* p = pict + 10;                                             /* picSize and picFrame come last */
    be16(p, 0x0011); be16(p + 2, 0x02FF); p += 4;                        /* version 2 */
    be16(p, 0x0C00); p += 2;                                            /* header: 24 bytes */
    be16(p, 0xFFFE); be16(p + 2, 0); be32(p + 4, 0x00480000); be32(p + 8, 0x00480000);
    be16(p + 12, 0); be16(p + 14, 0); be16(p + 16, (unsigned)h); be16(p + 18, (unsigned)w); be32(p + 20, 0); p += 24;
    be16(p, 0x0098); p += 2;                                            /* PackBitsRect */
    be16(p, 0x8000u | (unsigned)rowBytes);                              /* the PixMap: pixel map flag + rowBytes ... */
    be16(p + 2, 0); be16(p + 4, 0); be16(p + 6, (unsigned)h); be16(p + 8, (unsigned)w);
    be16(p + 10, 0); be16(p + 12, 0); be32(p + 14, 0); be32(p + 18, 0x00480000); be32(p + 22, 0x00480000);
    be16(p + 26, 0); be16(p + 28, 8); be16(p + 30, 1); be16(p + 32, 8); be32(p + 34, 0); be32(p + 38, 0); be32(p + 42, 0);
    p += 46;
    be32(p, 0); be16(p + 4, 0); be16(p + 6, 255); p += 8;               /* the colour table: seed, flags, size - 1 */
    for (int i = 0; i < 256; i++) {
        be16(p, (unsigned)i);
        for (int c = 0; c < 3; c++) be16(p + 2 + 2 * c, (unsigned)gPal[i][c] * 257u);
        p += 8;
    }
    be16(p, 0); be16(p + 2, 0); be16(p + 4, (unsigned)h); be16(p + 6, (unsigned)w); p += 8;       /* srcRect */
    be16(p, 0); be16(p + 2, 0); be16(p + 4, (unsigned)h); be16(p + 6, (unsigned)w); p += 8;       /* dstRect */
    be16(p, 0); p += 2;                                                 /* transfer mode: srcCopy */

    uint8_t* packed = Img_Malloc(rowMax);
    if (!packed) { Img_Free(pict); Img_Free(row); return NULL; }
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            uint32_t px = fb[(size_t)(y0 + y) * (size_t)stride + (size_t)(x0 + x)];
            row[x] = palette_index((int)((px >> fb_red_pos) & 0xFF), (int)((px >> fb_green_pos) & 0xFF), (int)((px >> fb_blue_pos) & 0xFF));
        }
        size_t n = packbits(row, w, packed);
        if (rowBytes > 250) { be16(p, (unsigned)n); p += 2; } else { *p++ = (uint8_t)n; }
        memcpy(p, packed, n); p += n;
    }
    Img_Free(packed); Img_Free(row);
    if ((p - pict) & 1) *p++ = 0;                                       /* the picture's opcodes are word aligned */
    be16(p, 0x00FF); p += 2;                                            /* EndPic */

    long len = (long)(p - pict);
    be16(pict, (unsigned)(len & 0xFFFF));                               /* picSize: only the low 16 bits of the length (version 2 ignores it) */
    be16(pict + 2, 0); be16(pict + 4, 0); be16(pict + 6, (unsigned)h); be16(pict + 8, (unsigned)w);
    *outLen = len;
    return pict;
}

/* The camera click. The handle stays loaded: the Resource Manager does not give a released resource out twice. */
static void play_shutter(void) {
    static Handle snd;
    if (!snd) snd = GetResource(FOURCC('s','n','d',' '), kShutterSound);
    if (snd) (void)SndPlay(NULL, (SndListHandle)snd, true);
}

static void show_outline(const Rect* r) {
    WM_XorOutline(r);                   /* the same call draws it and takes it away again */
    (void)hal_framebuffer_present();
}

static Rect rect_between(Point a, Point b) {
    Rect r;
    r.left = a.h < b.h ? a.h : b.h;   r.right = (a.h < b.h ? b.h : a.h) + 1;
    r.top = a.v < b.v ? a.v : b.v;    r.bottom = (a.v < b.v ? b.v : a.v) + 1;
    return r;
}

/* Cancelled by Esc? (The key is taken off the event queue, with everything else that arrives while the shot is taken.) */
static Boolean escape_pressed(void) {
    EventRecord ev;
    while (GetNextEvent(keyDownMask, &ev)) if ((ev.message & charCodeMask) == 0x1B) return true;
    return false;
}

/* Wait for the button to go down (with the crosshair showing); false when Esc comes first. */
static Boolean wait_for_press(Cursor** cross) {
    for (;;) {
        ProcessModernInput();
        if (cross && *cross) SetCursor(*cross);
        if (escape_pressed()) return false;
        if (gCurrentButtons & 1) return true;
    }
}

/* Follow the button with a rubber band until it comes up: the band, or false when Esc cancels it. */
static Boolean drag_band(Cursor** cross, Rect* out) {
    Point start, last;
    GetMouse(&start);
    last = start;
    Rect band = rect_between(start, last);
    show_outline(&band);
    while (gCurrentButtons & 1) {
        ProcessModernInput();
        if (cross && *cross) SetCursor(*cross);
        if (escape_pressed()) { show_outline(&band); return false; }
        Point cur;
        GetMouse(&cur);
        if (cur.h != last.h || cur.v != last.v) {
            show_outline(&band);                                        /* take the old one away */
            last = cur;
            band = rect_between(start, last);
            show_outline(&band);
        }
    }
    show_outline(&band);
    *out = band;
    return true;
}

/* The crosshair: the rectangle dragged out (global, inside the screen), or false when cancelled or empty. */
static Boolean select_area(Rect* out) {
    Cursor** cross = (Cursor**)GetCursor(2);                            /* crossCursor */
    Rect band;
    Boolean ok = wait_for_press(cross) && drag_band(cross, &band);
    if (ok) {
        int dw = (int)(desk_width ? desk_width : fb_width), dh = (int)(desk_height ? desk_height : fb_height);
        if (band.left < 0) band.left = 0;
        if (band.top < 0) band.top = 0;
        if (band.right > dw) band.right = (short)dw;
        if (band.bottom > dh) band.bottom = (short)dh;
        ok = band.right - band.left >= 2 && band.bottom - band.top >= 2;   /* a click without a drag takes nothing */
        if (ok) *out = band;
    }
    InitCursor();
    FlushEvents(mDownMask | mUpMask | keyDownMask, 0);                  /* the click and the keys were the shot's, not the desktop's */
    return ok;
}

Boolean Screenshot_ModeForKey(UInt16 keyCode, ScreenshotMode* mode) {
    switch (keyCode) {
        case 0x14: *mode = kScreenshotScreenToClipboard; return true;   /* 3 */
        case 0x15: *mode = kScreenshotAreaToClipping;    return true;   /* 4 */
        case 0x17: *mode = kScreenshotAreaToClipboard;   return true;   /* 5 */
        case 0x16: *mode = kScreenshotScreenToClipping;  return true;   /* 6 */
        default:   return false;
    }
}

Boolean Screenshot_Take(ScreenshotMode mode) {
    if (!framebuffer || fb_bpp != 32) return false;
    int dw = (int)(desk_width ? desk_width : fb_width), dh = (int)(desk_height ? desk_height : fb_height);
    Rect r = { 0, 0, (short)dh, (short)dw };
    Boolean area = mode == kScreenshotAreaToClipping || mode == kScreenshotAreaToClipboard;
    if (area && !select_area(&r)) return false;
    int w = r.right - r.left, h = r.bottom - r.top;
    if (w <= 0 || h <= 0 || w > MAX_SIDE || h > MAX_SIDE) return false;
    prepare_palette();
    long len = 0;
    uint8_t* pict = build_pict(r.left, r.top, w, h, &len);
    if (!pict) return false;
    Boolean ok;
    if (mode == kScreenshotAreaToClipboard || mode == kScreenshotScreenToClipboard) {
        ZeroScrap();
        PutScrap(len, FOURCC('P','I','C','T'), pict);
        ok = true;
    } else {
        ok = Clipping_Create(VFS_GetBootVRef(), HFS_ROOT_DIR_ID, FOURCC('P','I','C','T'), pict, len, NULL);
        if (ok) FolderWindow_RefreshAll();                              /* a window showing the volume's root lists it now */
    }
    Img_Free(pict);
    if (ok) play_shutter();
    return ok;
}
