/*
 * WindowDefProcs.c - WDEF 0 and WDEF 1, the standard (zinc) window definitions
 *
 * The zinc window frame is drawn from the supplied art (see scripts/gen_zinc_frame.pl). Any window size is built from
 * the art's pieces: the top-left corner (with the close box), the stripe column repeated across the title bar, the
 * top-right corner (shade and zoom boxes), the left and right border columns repeated down the sides, the bottom edge
 * repeated along the bottom, and the bottom-right corner with the resize box. A window that is not in front has no
 * title-bar buttons and a flat title bar, and its resize box is drawn in black and white without its grooves.
 */
#include "SystemTypes.h"
#include "WindowManager/WindowManager.h"
#include "WindowManager/WindowManagerInternal.h"
#include "WindowManager/WindowDefProcs.h"
#include "Appearance/Appearance.h"
#include "ResourceMgr/ResourceMgr.h"

#define ZF_ARRAYS 1
#include "WindowManager/zinc_frame.h"

extern void serial_puts(const char* s);

#define kRecordVersion 1

static void WDEF0_DrawFrame(WindowPtr window, const Rect* f, int gapL, int gapR);
static void WDEF1_DrawBox(WindowPtr window, const Rect* frame, int gapL, int gapR);

/* the palette both definitions start with (sampled from the supplied frame art); the System file's records override it */
#define PALETTE                                                                          \
    0xFF6D6D6Du,        /* outline */                                                    \
    0xFFD9D9D9u,        /* body */                                                       \
    0xFF7A7A7Au,        /* edge */                                                       \
    0xFF7E43FFu,        /* accent: purple (Platinum's is red) */                         \
    0xFFA582FFu, 0xFF4B22B8u, 0xFF5B2DCCu,   /* accent light, dark, edge */              \
    0xFF708090u         /* slate */

static WDEFProc kWDEF0 = { 0, PALETTE, WDEF0_DrawFrame };
static WDEFProc kWDEF1 = { 1, PALETTE, WDEF1_DrawBox };

const WDEFProc* WDEF_Get(SInt16 id) { return id == 1 ? &kWDEF1 : &kWDEF0; }

/* modal dialog boxes (the plain kinds) are WDEF 1; everything else has the zinc frame */
const WDEFProc* WDEF_ForWindow(WindowPtr window) {
    short p = window ? window->windowProcID : 0;
    return (p == dBoxProc || p == plainDBox || p == altDBoxProc) ? &kWDEF1 : &kWDEF0;
}

/* ---- WDEF 0: the zinc frame ---------------------------------------------------------------------------------------- */

static uint32_t ZF_Grey(uint8_t g) { return 0xFF000000u | ((uint32_t)g << 16) | ((uint32_t)g << 8) | g; }

/* A window that is out of focus is black and white: its frame art's greys are mapped onto the range from black (the art's
 * outline grey, 0x6D) to white (the art's body grey, 0xD9), so the border is black, the title bar white and the bevels
 * in between stay in between. */
#define kInactiveOutline 0x000000u
#define kInactiveFill    0xFFFFFFu
static uint32_t ZF_Col(Boolean active, uint8_t g) {
    if (active) return ZF_Grey(g);
    int t = (int)g - 0x6D; if (t < 0) t = 0; if (t > 0xD9 - 0x6D) t = 0xD9 - 0x6D;
    int span = 0xD9 - 0x6D, c = 0;
    for (int sh = 16; sh >= 0; sh -= 8) {
        int a = (kInactiveOutline >> sh) & 0xFF, b = (kInactiveFill >> sh) & 0xFF;
        c = (c << 8) | (a + (b - a) * t / span);
    }
    return 0xFF000000u | (uint32_t)c;
}

/* One pixel of the resize-box corner. An unfocused window's is black and white and has no grooves: the box's border in
 * black, everything inside it white. */
static uint8_t ZF_CornerGrey(Boolean active, int x, int y) {
    uint8_t g = ZF_BR[y][x];
    if (active) return g;
    Boolean inside = (x >= 3 && x <= ZF_BR_W - 3 && y >= 2 && y <= ZF_BR_H - 4);
    return inside ? 0xFF : (g < 0xA0 ? 0x00 : 0xFF);
}

/* the colour of one pixel of the resize box (x, y from the corner art's left and top), for DrawGrowIcon's redraw */
uint32_t WDEF0_ResizeBoxPixel(Boolean active, int x, int y) { return ZF_Grey(ZF_CornerGrey(active, x, y)); }

/* the bottom-right corner: with the resize box, or (for a window that has none) just the border turning the corner */
static void ZF_DrawCorner(const Rect* f, Boolean active, Boolean grow) {
    int W = f->right - f->left, H = f->bottom - f->top;
    if (!grow) {                                              /* the last six columns and rows of the art's corner */
        for (int y = 0; y < ZF_BOTTOM; y++)
            for (int x = 0; x < ZF_RIGHT; x++)
                WM_ChromePixel(f->left + W - ZF_RIGHT + x, f->top + H - ZF_BOTTOM + y, ZF_Col(active, ZF_BR[ZF_BR_H - ZF_BOTTOM + y][ZF_BR_W - ZF_RIGHT + x]));
        return;
    }
    for (int y = 0; y < ZF_BR_H; y++)
        for (int x = 0; x < ZF_BR_W; x++)
            WM_ChromePixel(f->left + W - ZF_BR_W + x, f->top + H - ZF_BR_H + y, ZF_Grey(ZF_CornerGrey(active, x, y)));
}

static void WDEF0_DrawFrame(WindowPtr window, const Rect* f, int gapL, int gapR) {
    int W = f->right - f->left, H = f->bottom - f->top;
    Boolean active = window->hilited;
    extern Boolean WM_WindowHasShadeBox(WindowPtr), WM_WindowHasZoomBox(WindowPtr);
    Boolean hasClose = window->goAwayFlag, hasShade = WM_WindowHasShadeBox(window), hasZoom = WM_WindowHasZoomBox(window);
    Boolean grow = (window->windowKind >= 0) && !WindowShade_IsShaded(window) && H >= ZF_BR_H + ZF_TOP;
    if (W < ZF_TL_W + ZF_TR_W + 8) return;                    /* narrower than the art's two corners: nothing sensible to draw */

    /* the sides */
    for (int y = ZF_TOP; y < H - ZF_BOTTOM; y++) {
        for (int x = 0; x < ZF_LEFT; x++)  WM_ChromePixel(f->left + x, f->top + y, ZF_Col(active, ZF_L[x]));
        for (int x = 0; x < ZF_RIGHT; x++) WM_ChromePixel(f->left + W - ZF_RIGHT + x, f->top + y, ZF_Col(active, ZF_R[x]));
    }

    /* the title bar (a pop-up window's tab is only as wide as its title: the rest of the bar is left as the desktop) */
    int tabW = W;
    if (window->refCon == 0x54414254) tabW = (gapR > gapL) ? (gapR - gapL - 7) + 24 : 40;
    for (int y = 0; y < ZF_TOP; y++) {
        for (int x = 0; x < W && x < tabW; x++) {
            uint8_t g;
            if (x < ZF_TL_W)               g = ZF_TL[y][x];
            else if (x >= W - ZF_TR_W)     g = ZF_TR[y][x - (W - ZF_TR_W)];
            else                           g = ZF_TS[y];
            Boolean inBar = (y >= 3 && y <= 15);               /* the rows the stripes and the boxes live in */
            if (inBar) {
                int closeL = ZF_CLOSE_X, closeR = ZF_CLOSE_X + ZF_BOX;
                int shadeL = W - ZF_SHADE_FROM_RIGHT, zoomL = W - ZF_ZOOM_FROM_RIGHT;
                Boolean inClose = x >= closeL && x < closeR;
                Boolean onShade = (x >= shadeL && x < shadeL + ZF_BOX), onZoom = (x >= zoomL && x < zoomL + ZF_BOX);
                if (!active && x >= 4 && x < W - 4) g = 0xD9;                            /* no stripes, no buttons */
                else if (active && ((inClose && !hasClose) || (onShade && !hasShade) || (onZoom && !hasZoom))) g = 0xD9;
                else if (active && gapR > gapL && x >= gapL && x < gapR) g = (x == gapL && y >= 4 && y <= 13) ? 0xA7 : 0xD9;   /* room for the title */
            }
            WM_ChromePixel(f->left + x, f->top + y, ZF_Col(active, g));
        }
    }

    /* the bottom */
    for (int y = 0; y < ZF_BOTTOM; y++) {
        for (int x = 0; x < ZF_LEFT; x++) WM_ChromePixel(f->left + x, f->top + H - ZF_BOTTOM + y, ZF_Col(active, ZF_BL[y][x]));
        for (int x = ZF_LEFT; x < W - ZF_RIGHT; x++) WM_ChromePixel(f->left + x, f->top + H - ZF_BOTTOM + y, ZF_Col(active, ZF_BM[y]));
    }
    ZF_DrawCorner(f, active, grow);
}

/* ---- WDEF 1: a dialog box -------------------------------------------------------------------------------------------
 * A plain box: a one-pixel outline and a two-pixel shadow on the right and bottom. With the Appearance look it also has
 * a blank title bar, and the outline and shadow take the accent colour (purple; Platinum's is red) while the dialog is in
 * front. */
static void WDEF1_DrawBox(WindowPtr window, const Rect* fr, int gapL, int gapR) {
    (void)gapL; (void)gapR;
    const WDEFProc* d = &kWDEF1;
    Rect frame = *fr;
    Boolean accent = WM_DialogHasTitleBar(window->windowProcID) && window->hilited;
    uint32_t line = accent ? Appearance_Accent(d->accentDark) : d->outline, edge = accent ? Appearance_Accent(d->accentEdge) : d->edge;
    for (int x = frame.left; x < frame.right; x++) { WM_ChromePixel(x, frame.top, line); WM_ChromePixel(x, frame.bottom - 1, line); }
    for (int y = frame.top; y < frame.bottom; y++) { WM_ChromePixel(frame.left, y, line); WM_ChromePixel(frame.right - 1, y, line); }
    for (int y = frame.top + 1; y < frame.bottom - 1; y++)
        for (int dx = 1; dx <= 2; dx++) WM_ChromePixel(frame.right - 1 - dx, y, edge);
    for (int dy = 1; dy <= 2; dy++)
        for (int x = frame.left + 1; x < frame.right - 3; x++) WM_ChromePixel(x, frame.bottom - 1 - dy, edge);
    /* The accent: a one-pixel white stripe just inside the shadow along the bottom of every dialog that cannot be resized
     * (modal ones above all). It began as an accident of the content fill and the user adopted it as part of the look. */
    for (int x = frame.left + 1; x < frame.right - 3; x++) WM_ChromePixel(x, frame.bottom - 4, 0xFFFFFFFFu);
    if (WM_DialogHasTitleBar(window->windowProcID)) {
        int barBottom = frame.top + ZF_TOP - 1;                         /* the bar's separator row, just above the content */
        if (window->contRgn && *window->contRgn && (*window->contRgn)->rgnBBox.top - 1 > barBottom)
            barBottom = (*window->contRgn)->rgnBBox.top - 1;        /* the content may start lower than the nominal bar: no gap between them */
        for (int y = frame.top + 1; y < barBottom; y++)
            for (int x = frame.left + 1; x < frame.right - 1; x++) {
                uint32_t c = !window->hilited ? d->body : (y == frame.top + 1 ? Appearance_Accent(d->accentLight) : Appearance_Accent(d->accent));
                WM_ChromePixel(x, y, c);
            }
        for (int x = frame.left; x < frame.right; x++) WM_ChromePixel(x, barBottom, accent ? Appearance_Accent(d->accentDark) : d->outline);
        /* The content's drawing origin sits a couple of rows below the bar, and the slate fill follows the origin: close
         * the strip between them with slate. (The white stripe the same offset leaves at the bottom is kept: an accent.) */
        for (int y = barBottom + 1; y < window->port.portBits.bounds.top; y++)
            for (int x = frame.left + 1; x < frame.right - 3; x++) WM_ChromePixel(x, y, d->slate);
    }
}

/* ---- the System file's records ---------------------------------------------------------------------------------------
 * WDEF 0 and WDEF 1: int16 version, int16 reserved, then eight 0xAARRGGBB colours: outline, body, edge, accent,
 * accent light, accent dark, accent edge, slate. Big-endian; see scripts/mkwindef.pl. */
static UInt32 be32(const unsigned char* p) {
    return ((UInt32)p[0] << 24) | ((UInt32)p[1] << 16) | ((UInt32)p[2] << 8) | p[3];
}

static Boolean LoadPalette(SInt16 id, WDEFProc* d) {
    Handle h = GetResource(FOURCC('W','D','E','F'), id);
    if (!h || !*h || GetResourceSizeOnDisk(h) < 36) return false;
    const unsigned char* r = (const unsigned char*)*h;
    if (((r[0] << 8) | r[1]) != kRecordVersion) return false;
    d->outline = be32(r + 4);      d->body = be32(r + 8);          d->edge = be32(r + 12);
    d->accent = be32(r + 16);      d->accentLight = be32(r + 20);  d->accentDark = be32(r + 24);
    d->accentEdge = be32(r + 28);  d->slate = be32(r + 32);
    return true;
}

int WindowDef_LoadFromSystem(void) {
    int taken = (LoadPalette(0, &kWDEF0) ? 1 : 0) + (LoadPalette(1, &kWDEF1) ? 1 : 0);
    serial_puts(taken == 2 ? "[WindowDef] WDEF 0 and WDEF 1 loaded from the System file\n"
                           : "[WindowDef] using built-in window definitions (System file records missing or invalid)\n");
    return taken;
}
