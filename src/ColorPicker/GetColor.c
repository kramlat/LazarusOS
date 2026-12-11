/* GetColor.c - the Color Picker's GetColor: a modal dialog that edits one colour.
 *
 *   Boolean GetColor(Point where, ConstStr255Param prompt, const RGBColor* inColor, RGBColor* outColor);
 *
 * Red, green and blue sliders, the old colour beside the new one, a palette for quick picks, and
 * OK / Cancel. It runs its own loop (like the menu tracker) polling the mouse, and returns true
 * when the user confirms. outColor is only written on OK. */
#include <string.h>
#include "ColorPicker/GetColor.h"
#define _FILE_DEFINED
#include "SystemTypes.h"
#include "System71StdLib.h"
#include "QuickDraw/QuickDraw.h"
#include "QuickDrawConstants.h"
#include "FontManager/FontManager.h"
#include "WindowManager/WindowManager.h"
#include "EventManager/EventManager.h"
#include "Appearance/Appearance.h"
#include "DeskManager/DeskManagerCore.h"
#include "FontManager/FontManagerCore.h"
#include "Platform/x86_64/hal_boot.h"
#include "Platform/x86_64/ps2.h"
#include "main.h"
#include "DeskManager/DeskManager.h"
#include "EventManager/ModernInput.h"
#include "FontManager/UnicodeFont.h"
#include "PS2Controller.h"
#include "ProcessMgr/ProcessMgr.h"
#include "SystemInternal.h"
#include "TimeManager/TimeBase.h"
#include "stdio.h"



#define W 306
#define H 208
#define TRACK_L 30
#define TRACK_W 180
#define PAL_CELL 17
#define PAL_COLS 16
#define PAL_TOP 108

static void rect(short l, short t, short r, short b, uint32_t argb) { Rect rc; SetRect(&rc, l, t, r, b); Appearance_PaintRectRGB(&rc, argb); }
static void box(short l, short t, short r, short b) { Rect rc; SetRect(&rc, l, t, r, b); ForeColor(blackColor); FrameRect(&rc); }
static void text(short x, short y, const char* s) { MoveTo(x, y); DrawTextUTF8(s, (short)strlen(s)); }
static uint32_t argb(int r, int g, int b) { return 0xFF000000u | (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)b; }

static uint32_t pal(int col, int row) {                 /* 16 hues, two brightness levels */
    int h = col * 360 / PAL_COLS, v = row == 0 ? 255 : 150;
    int sector = h / 60, f = (h % 60) * 255 / 60;
    int p = v * 20 / 255, q = v * (255 - 235 * f / 255) / 255, t = v * (255 - 235 * (255 - f) / 255) / 255, r, g, b;
    switch (sector) { case 0: r = v; g = t; b = p; break; case 1: r = q; g = v; b = p; break; case 2: r = p; g = v; b = t; break;
                      case 3: r = p; g = q; b = v; break; case 4: r = t; g = p; b = v; break; default: r = v; g = p; b = q; }
    return argb(r, g, b);
}

typedef struct { int v[3]; int oldv[3]; const char* prompt; } Picker;

static void draw(WindowPtr w, const Picker* p) {
    Rect all = w->port.portRect; EraseRect(&all);
    TextFont(0); TextSize(12); TextFace(0); ForeColor(blackColor);
    text(12, 20, p->prompt);
    static const char* names = "RGB";
    for (int i = 0; i < 3; i++) {
        short y = (short)(40 + i * 24);
        char c[2] = { names[i], 0 }; text(12, (short)(y + 12), c);
        rect(TRACK_L, y + 3, TRACK_L + TRACK_W, y + 11, argb(i == 0 ? 255 : 0, i == 1 ? 255 : 0, i == 2 ? 255 : 0));
        box(TRACK_L - 1, y + 2, TRACK_L + TRACK_W + 1, y + 12);
        short kx = (short)(TRACK_L + p->v[i] * (TRACK_W - 6) / 255);
        rect(kx, y, kx + 7, y + 14, 0xFFE0E0E0u); box(kx, y, kx + 7, y + 14);
        char num[8]; snprintf(num, sizeof num, "%d", p->v[i]); text(TRACK_L + TRACK_W + 8, (short)(y + 12), num);
    }
    rect(250, 40, 292, 62, argb(p->oldv[0], p->oldv[1], p->oldv[2])); box(249, 39, 293, 63);
    rect(250, 64, 292, 86, argb(p->v[0], p->v[1], p->v[2])); box(249, 63, 293, 87);
    text(252, 98, "old/new");
    for (int r = 0; r < 2; r++) for (int c = 0; c < PAL_COLS; c++)
        rect((short)(12 + c * PAL_CELL), (short)(PAL_TOP + r * PAL_CELL), (short)(12 + (c + 1) * PAL_CELL - 1), (short)(PAL_TOP + (r + 1) * PAL_CELL - 1), pal(c, r));
    box(W - 150, H - 40, W - 84, H - 14); text(W - 134, H - 22, "Cancel");
    box(W - 82, H - 40, W - 14, H - 14); box(W - 84, H - 42, W - 12, H - 12); text(W - 56, H - 22, "OK");
}

Boolean GetColor(Point where, ConstStr255Param prompt, const RGBColor* inColor, RGBColor* outColor) {
    if (!inColor || !outColor) return false;
    Picker p;
    p.oldv[0] = p.v[0] = inColor->red >> 8; p.oldv[1] = p.v[1] = inColor->green >> 8; p.oldv[2] = p.v[2] = inColor->blue >> 8;
    char pc[64]; size_t n = prompt ? prompt[0] : 0; if (n > 60) n = 60; if (n) memcpy(pc, prompt + 1, n); pc[n] = 0;
    p.prompt = pc;

    Rect b; short left = where.h - W / 2, top = where.v - H / 2;
    if (left < 4) left = 4;
    if (top < 24) top = 24;
    if (left + W > (short)qd.screenBits.bounds.right - 4) left = (short)(qd.screenBits.bounds.right - W - 4);
    if (top + H > (short)qd.screenBits.bounds.bottom - 4) top = (short)(qd.screenBits.bounds.bottom - H - 4);
    SetRect(&b, left, top, left + W, top + H);
    static Str255 title; c2pstrcpy(title, "Color Picker");
    WindowPtr w = NewWindow(NULL, &b, title, true, dBoxProc, (WindowPtr)-1L, false, 0);
    if (!w) return false;
    GrafPtr keep; GetPort(&keep); SetPort((GrafPtr)w);
    draw(w, &p);
    hal_framebuffer_present();

    Boolean ok = false, done = false, wasDown = true;        /* the click that opened us is still down */
    int drag = -1;                                           /* slider being dragged */
    uint32_t startTick = TickCount();
    while (!done && TickCount() - startTick < 60 * 600) {
        SystemTask(); EventPumpYield(); UpdateCursorDisplay();
        Point m; GetMouse(&m);
        Point lp = m; GlobalToLocal(&lp);
        Boolean down = (GetMouseButtons() & 1) != 0;
        Boolean changed = false;
        if (down && !wasDown) {                              /* a new press */
            for (int i = 0; i < 3; i++) {
                short y = (short)(40 + i * 24);
                if (lp.v >= y && lp.v < y + 14 && lp.h >= TRACK_L - 4 && lp.h <= TRACK_L + TRACK_W + 4) drag = i;
            }
            if (lp.v >= PAL_TOP && lp.v < PAL_TOP + 2 * PAL_CELL && lp.h >= 12 && lp.h < 12 + PAL_COLS * PAL_CELL) {
                uint32_t c = pal((lp.h - 12) / PAL_CELL, (lp.v - PAL_TOP) / PAL_CELL);
                p.v[0] = (c >> 16) & 255; p.v[1] = (c >> 8) & 255; p.v[2] = c & 255; changed = true;
            }
            if (lp.v >= H - 40 && lp.v < H - 14) {
                if (lp.h >= W - 82 && lp.h < W - 14) { ok = true; done = true; }
                else if (lp.h >= W - 150 && lp.h < W - 84) { done = true; }
            }
        }
        if (down && drag >= 0) {
            int v = (lp.h - TRACK_L - 3) * 255 / (TRACK_W - 6);
            if (v < 0) v = 0;
            if (v > 255) v = 255;
            if (v != p.v[drag]) { p.v[drag] = v; changed = true; }
        }
        if (!down) drag = -1;
        wasDown = down;
        if (changed) { draw(w, &p); hal_framebuffer_present(); }
    }

    DisposeWindow(w);
    SetPort(keep);
    FlushEvents(mDownMask | mUpMask, 0);        /* the click that pressed OK/Cancel is ours, not the window beneath */
    hal_framebuffer_present();
    if (ok) { outColor->red = (UInt16)(p.v[0] * 257); outColor->green = (UInt16)(p.v[1] * 257); outColor->blue = (UInt16)(p.v[2] * 257); }
    return ok;
}
