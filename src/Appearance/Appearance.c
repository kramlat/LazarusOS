/*
 * Appearance.c - monochrome setting and the zinc-to-black-and-white rule
 */
#include "Appearance/Appearance.h"
#include "QuickDraw/QuickDraw.h"
#include "QuickDraw/ColorQuickDraw.h"
#include "QuickDrawConstants.h"

#ifndef LAZARUS_MONO
#define LAZARUS_MONO 0          /* build with LAZARUS_MONO=1 to start in monochrome */
#endif

static Boolean gMonochrome = LAZARUS_MONO;

Boolean Appearance_IsMonochrome(void)        { return gMonochrome; }
void    Appearance_SetMonochrome(Boolean m)  { gMonochrome = m; }

/* 0 black, 1 white, 2 grey. The cut points put zinc's outlines (#6D) and the
 * purple selection in black, its faces (#B3 and lighter) in white, and the bars
 * and bevels between in grey. */
static int MonoClass(uint32_t c) {
    unsigned r = (c >> 16) & 0xFF, g = (c >> 8) & 0xFF, b = c & 0xFF;
    unsigned lum = (299 * r + 587 * g + 114 * b) / 1000;
    if (lum < 115) return 0;
    if (lum > 172) return 1;
    return 2;
}

uint32_t Appearance_MonoPixel(uint32_t argb, int x, int y) {
    switch (MonoClass(argb)) {
        case 0:  return 0xFF000000u;
        case 1:  return 0xFFFFFFFFu;
        default: return ((x ^ y) & 1) ? 0xFF000000u : 0xFFFFFFFFu;
    }
}

void Appearance_PaintRectRGB(const Rect* r, uint32_t argb) {
    extern QDGlobals qd;
    GrafPtr port;
    GetPort(&port);
    if (!port || !r) return;
    SInt32 fg = port->fgColor, bk = port->bkColor;

    PenNormal();
    if (!gMonochrome) {
        RGBColor c;
        c.red   = (UInt16)(((argb >> 16) & 0xFF) * 257);
        c.green = (UInt16)(((argb >> 8) & 0xFF) * 257);
        c.blue  = (UInt16)((argb & 0xFF) * 257);
        RGBForeColor(&c);
        PaintRect(r);
    } else {
        switch (MonoClass(argb)) {
            case 0:  ForeColor(blackColor); PaintRect(r); break;
            case 1:  ForeColor(whiteColor); PaintRect(r); break;
            default: ForeColor(blackColor); BackColor(whiteColor); PenPat(&qd.gray); PaintRect(r); break;
        }
    }
    PenNormal();
    port->fgColor = fg;
    port->bkColor = bk;
}
