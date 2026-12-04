/* labels_cdev.c - the Labels control panel: rename each Finder label and change its colour.
 * The Label menu lists defaults; what is set here replaces them (see Finder/FinderLabels.h). */
#include <stdio.h>
#include <string.h>
#define _FILE_DEFINED
#include "SystemTypes.h"
#include "System71StdLib.h"
#include "QuickDraw/QuickDraw.h"
#include "QuickDrawConstants.h"
#include "FontManager/FontManager.h"
#include "WindowManager/WindowManager.h"
#include "Appearance/Appearance.h"
#include "Finder/FinderLabels.h"

extern QDGlobals qd;
extern void DrawTextUTF8(const char* utf8, short byteCount);
extern Boolean GetColor(Point where, ConstStr255Param prompt, const RGBColor* inColor, RGBColor* outColor);

#define ROWS        7
#define ROW_H       26
#define TOP         38
#define WIN_W       390
#define PAL_COLS    16
#define PAL_ROWS    4
#define PAL_CELL    20
#define PAL_TOP     (TOP + ROWS * ROW_H + 24)
#define WIN_H       (PAL_TOP + PAL_ROWS * PAL_CELL + 52)

static WindowPtr g_win;
static int g_sel;                      /* row 0..6 = label 1..7 */

static uint32_t palette_color(int col, int row) {          /* 16 hues x 4 brightness levels */
    static const uint8_t level[PAL_ROWS] = { 255, 205, 150, 95 };
    int h = col * 360 / PAL_COLS, v = level[row];
    int sector = h / 60, f = (h % 60) * 255 / 60;
    int p = v * (255 - 235) / 255, q = v * (255 - 235 * f / 255) / 255, t = v * (255 - 235 * (255 - f) / 255) / 255;
    int r, g, b;
    switch (sector) { case 0: r = v; g = t; b = p; break; case 1: r = q; g = v; b = p; break; case 2: r = p; g = v; b = t; break;
                      case 3: r = p; g = q; b = v; break; case 4: r = t; g = p; b = v; break; default: r = v; g = p; b = q; }
    return 0xFF000000u | (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)b;
}

static void fill_rect(short l, short t, short r, short b, uint32_t argb) { Rect rc; SetRect(&rc, l, t, r, b); Appearance_PaintRectRGB(&rc, argb); }
static void frame_rect(short l, short t, short r, short b) { Rect rc; SetRect(&rc, l, t, r, b); ForeColor(blackColor); FrameRect(&rc); }

static void draw_text(short x, short y, const char* s) { MoveTo(x, y); DrawText(s, 0, (short)strlen(s)); }

static void draw(void) {
    Rect all = g_win->port.portRect; EraseRect(&all);
    TextFont(0); TextSize(12); TextFace(0); ForeColor(blackColor);
    draw_text(14, 22, "Click a swatch to pick its colour; type to rename.");
    for (int i = 0; i < ROWS; i++) {
        short y = (short)(TOP + i * ROW_H);
        int label = i + 1;
        fill_rect(14, y, 52, y + 20, FinderLabel_Color(label)); frame_rect(13, y - 1, 53, y + 21);
        short l = 64, r = WIN_W - 14;
        fill_rect(l, y, r, y + 20, 0xFFFFFFFFu); frame_rect(l - 1, y - 1, r + 1, y + 21);
        if (i == g_sel) frame_rect(l - 2, y - 2, r + 2, y + 22);
        ForeColor(blackColor);
        const char* nm = FinderLabel_Name(label);
        draw_text(l + 6, y + 15, nm);
        if (i == g_sel) { short cx = (short)(l + 6 + TextWidth(nm, 0, (short)strlen(nm))); fill_rect(cx, y + 3, cx + 1, y + 17, 0xFF000000u); }
    }
    short py = PAL_TOP - 8;
    draw_text(14, py, "Colour for the selected label:");
    for (int r = 0; r < PAL_ROWS; r++)
        for (int c = 0; c < PAL_COLS; c++)
            fill_rect((short)(14 + c * PAL_CELL), (short)(PAL_TOP + r * PAL_CELL),
                 (short)(14 + (c + 1) * PAL_CELL - 1), (short)(PAL_TOP + (r + 1) * PAL_CELL - 1), palette_color(c, r));
    short by = (short)(PAL_TOP + PAL_ROWS * PAL_CELL + 12);
    frame_rect(WIN_W - 110, by, WIN_W - 14, by + 24); draw_text(WIN_W - 100, by + 16, "Defaults");
}

void LabelsPanel_Open(void) {
    if (g_win) { SelectWindow(g_win); return; }
    Rect b; SetRect(&b, 120, 60, 120 + WIN_W, 60 + WIN_H);
    static Str255 title; c2pstrcpy(title, "Labels");
    g_win = NewWindow(NULL, &b, title, true, documentProc, (WindowPtr)-1L, true, 0);
    if (!g_win) return;
    GrafPtr keep; GetPort(&keep); SetPort((GrafPtr)g_win); draw(); SetPort(keep);
}

static void close_panel(void) { if (g_win) { DisposeWindow(g_win); g_win = NULL; } }
static void redraw(void) { GrafPtr keep; GetPort(&keep); SetPort((GrafPtr)g_win); draw(); SetPort(keep); }

Boolean LabelsPanel_HandleEvent(EventRecord* ev) {
    if (!ev || !g_win) return false;
    switch (ev->what) {
        case updateEvt:
            if ((WindowPtr)(uintptr_t)ev->message != g_win) return false;
            BeginUpdate(g_win); { GrafPtr keep; GetPort(&keep); SetPort((GrafPtr)g_win); draw(); SetPort(keep); } EndUpdate(g_win);
            return true;
        case keyDown: case autoKey: {
            if (FrontWindow() != g_win) return false;
            int label = g_sel + 1; char buf[kFinderLabelNameMax + 1];
            strncpy(buf, FinderLabel_Name(label), kFinderLabelNameMax); buf[kFinderLabelNameMax] = 0;
            size_t n = strlen(buf); unsigned char ch = (unsigned char)(ev->message & charCodeMask);
            if (ch == 8 || ch == 0x7F) { if (n) buf[n - 1] = 0; }
            else if (ch == 9 || ch == 3 || ch == 13) { g_sel = (g_sel + 1) % ROWS; redraw(); return true; }    /* Tab/Return: next label */
            else if (ch >= 32 && ch != 0x7F && n < kFinderLabelNameMax) { buf[n] = (char)ch; buf[n + 1] = 0; }
            else return true;
            FinderLabel_Set(label, buf, 0);
            redraw();
            return true;
        }
        case mouseDown: {
            WindowPtr w = NULL; short part = FindWindow(ev->where, &w);
            if (w != g_win) return false;
            if (part == inGoAway) { if (TrackGoAway(g_win, ev->where)) close_panel(); return true; }
            if (part == inDrag) { Rect lim = qd.screenBits.bounds; DragWindow(g_win, ev->where, &lim); return true; }
            if (part != inContent) return false;
            SelectWindow(g_win);
            GrafPtr keep; GetPort(&keep); SetPort((GrafPtr)g_win);
            Point p = ev->where; GlobalToLocal(&p); SetPort(keep);
            for (int i = 0; i < ROWS; i++) {
                short y = (short)(TOP + i * ROW_H);
                if (p.v >= y - 2 && p.v < y + 22 && p.h >= 12 && p.h < WIN_W - 10) {
                    g_sel = i;
                    if (p.h < 56) {                              /* the swatch: the Color Picker */
                        uint32_t c = FinderLabel_Color(i + 1);
                        RGBColor in = { (UInt16)(((c >> 16) & 255) * 257), (UInt16)(((c >> 8) & 255) * 257), (UInt16)((c & 255) * 257) }, out;
                        Str255 prompt; c2pstrcpy(prompt, "Pick a colour for this label:");
                        redraw();
                        if (GetColor(ev->where, prompt, &in, &out))
                            FinderLabel_Set(i + 1, NULL, 0xFF000000u | (uint32_t)(out.red >> 8) << 16 | (uint32_t)(out.green >> 8) << 8 | (out.blue >> 8));
                    }
                    redraw(); return true;
                }
            }
            if (p.v >= PAL_TOP && p.v < PAL_TOP + PAL_ROWS * PAL_CELL && p.h >= 14 && p.h < 14 + PAL_COLS * PAL_CELL) {
                FinderLabel_Set(g_sel + 1, NULL, palette_color((p.h - 14) / PAL_CELL, (p.v - PAL_TOP) / PAL_CELL));
                redraw(); return true;
            }
            short by = (short)(PAL_TOP + PAL_ROWS * PAL_CELL + 12);
            if (p.v >= by && p.v < by + 24 && p.h >= WIN_W - 110 && p.h < WIN_W - 14) { FinderLabel_ResetAll(); redraw(); return true; }
            return true;
        }
        default: return false;
    }
}
