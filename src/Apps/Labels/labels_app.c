/*
 * Labels as a control panel: an LO64 PEF fragment that is the data fork of System Folder:Control Panels:Labels ('APPC' 'labl').
 * Original code against the Toolbox as the kernel exports it to user processes (include/Platform/UserAPI.h). Seven rows, one per
 * Finder label: click a row to select it, its swatch for the Color Picker, type to rename it, click a colour below to recolour it. The labels are the
 * kernel's (LZLabelName, LZLabelEdit): the Label menu, icon tints and the list view follow a change at once.
 */
#include "SystemTypes.h"
#include "UserMain.h"
#include "Platform/UserAPI.h"

enum { kRows = 7, kRowH = 26, kTop = 38, kWinW = 390, kPalCols = 16, kPalRows = 4, kPalCell = 20, kNameMax = 31,
       kPalTop = kTop + kRows * kRowH + 24, kWinH = kPalTop + kPalRows * kPalCell + 52 };

static void* g_win;
static int   g_sel;      /* row 0..6 = label 1..7 */
static int   g_quit;

static unsigned char g_ps[4][256]; static int g_psi;
static ConstStr255Param ps(const char* s) { unsigned char* p = g_ps[g_psi++ & 3]; int n = 0; while (s[n] && n < 255) { p[1 + n] = (unsigned char)s[n]; n++; } p[0] = (unsigned char)n; return p; }
static int len(const char* s) { int n = 0; while (s[n]) n++; return n; }
static void text_at(short h, short v, const char* s) { MoveTo(h, v); DrawString(ps(s)); }
static void fill(short l, short t, short r, short b, unsigned long argb) { Rect rc = { t, l, b, r }; LZFillRGB(&rc, argb); }
static void frame(short l, short t, short r, short b) { Rect rc = { t, l, b, r }; FrameRect(&rc); }
static void themed(long kind, short l, short t, short r, short b) { Rect rc = { t, l, b, r }; LZThemeFrame(kind, &rc, 0); }

static unsigned long palette_color(int col, int row) {          /* 16 hues x 4 brightness levels */
    static const int level[kPalRows] = { 255, 205, 150, 95 };
    int h = col * 360 / kPalCols, v = level[row];
    int sector = h / 60, f = (h % 60) * 255 / 60;
    int p = v * (255 - 235) / 255, q = v * (255 - 235 * f / 255) / 255, t = v * (255 - 235 * (255 - f) / 255) / 255;
    int r, g, b;
    switch (sector) { case 0: r = v; g = t; b = p; break; case 1: r = q; g = v; b = p; break; case 2: r = p; g = v; b = t; break;
                      case 3: r = p; g = q; b = v; break; case 4: r = t; g = p; b = v; break; default: r = v; g = p; b = q; }
    return 0xFF000000ul | (unsigned long)r << 16 | (unsigned long)g << 8 | (unsigned long)b;
}

static void name_of(int label, char* buf) { if (LZLabelName(label, buf, kNameMax + 1) < 0) buf[0] = 0; }

static void draw_window(void) {
    Rect all = { 0, 0, kWinH, kWinW }; EraseRect(&all);
    TextFont(0); TextSize(12); TextFace(0);
    text_at(14, 22, "Select a label, then type to rename it.");
    for (int i = 0; i < kRows; i++) {
        short y = (short)(kTop + i * kRowH);
        char nm[kNameMax + 1]; name_of(i + 1, nm);
        themed(2, 13, (short)(y - 1), 53, (short)(y + 21)); fill(14, y, 52, (short)(y + 20), (unsigned long)LZLabelEdit(0, i + 1, 0, 0));
        themed(0, 63, (short)(y - 1), kWinW - 13, (short)(y + 21)); fill(64, y, kWinW - 14, (short)(y + 20), 0xFFFFFFFFul);
        if (i == g_sel) frame(62, (short)(y - 2), kWinW - 12, (short)(y + 22));
        text_at(70, (short)(y + 15), nm);
        if (i == g_sel) { short cx = (short)(70 + StringWidth(ps(nm))); fill(cx, (short)(y + 3), (short)(cx + 1), (short)(y + 17), 0xFF000000ul); }
    }
    text_at(14, kPalTop - 8, "Colour for the selected label:");
    for (int r = 0; r < kPalRows; r++)
        for (int c = 0; c < kPalCols; c++)
            fill((short)(14 + c * kPalCell), (short)(kPalTop + r * kPalCell), (short)(14 + (c + 1) * kPalCell - 1),
                 (short)(kPalTop + (r + 1) * kPalCell - 1), palette_color(c, r));
    short by = (short)(kPalTop + kPalRows * kPalCell + 12);
    frame(kWinW - 110, by, kWinW - 14, (short)(by + 24)); text_at(kWinW - 100, (short)(by + 16), "Defaults");
}

static void redraw(void) { SetPort(g_win); draw_window(); }

static void key(EventRecord* e) {
    char buf[kNameMax + 1]; name_of(g_sel + 1, buf);
    int n = len(buf); unsigned char ch = (unsigned char)(e->message & 0xFF);
    if (ch == 8 || ch == 0x7F) { if (!n) return; buf[n - 1] = 0; }
    else if (ch == 9 || ch == 3 || ch == 13) { g_sel = (g_sel + 1) % kRows; redraw(); return; }     /* Tab/Return: the next label */
    else if (ch >= 32 && n < kNameMax) { buf[n] = (char)ch; buf[n + 1] = 0; }
    else return;
    LZLabelEdit(1, g_sel + 1, buf, 0);
    redraw();
}

static void click(EventRecord* e) {
    Point p = e->where; SetPort(g_win); GlobalToLocal(&p);
    for (int i = 0; i < kRows; i++) {
        short y = (short)(kTop + i * kRowH);
        if (p.v >= y - 2 && p.v < y + 22 && p.h >= 12 && p.h < kWinW - 10) {
            g_sel = i;
            if (p.h < 56) {                                              /* the swatch: the Color Picker */
                unsigned long c = (unsigned long)LZLabelEdit(0, i + 1, 0, 0);
                RGBColor in = { (unsigned short)(((c >> 16) & 255) * 257), (unsigned short)(((c >> 8) & 255) * 257), (unsigned short)((c & 255) * 257) }, out;
                redraw();
                if (GetColor(e->where, ps("Pick a colour for this label:"), &in, &out))
                    LZLabelEdit(1, i + 1, 0, 0xFF000000ul | (unsigned long)(out.red >> 8) << 16 | (unsigned long)(out.green >> 8) << 8 | (out.blue >> 8));
            }
            redraw(); return;
        }
    }
    if (p.v >= kPalTop && p.v < kPalTop + kPalRows * kPalCell && p.h >= 14 && p.h < 14 + kPalCols * kPalCell) {
        LZLabelEdit(1, g_sel + 1, 0, palette_color((p.h - 14) / kPalCell, (p.v - kPalTop) / kPalCell));
        redraw(); return;
    }
    short by = (short)(kPalTop + kPalRows * kPalCell + 12);
    if (p.v >= by && p.v < by + 24 && p.h >= kWinW - 110 && p.h < kWinW - 14) { LZLabelEdit(2, 0, 0, 0); redraw(); }
}

int user_main(long arg) {
    (void)arg;
    Rect b = { 60, 120, 60 + kWinH + 25, 120 + kWinW + 12 };
    g_win = NewWindow(0, &b, ps("Labels"), 1, 4, (void*)-1, 1, 0);
    if (!g_win) return 1;
    SetPort(g_win);
    for (;;) {
        EventRecord e;
        if (g_quit) break;
        if (!WaitNextEvent(0xFFFF, &e, 4, 0) || !e.what) continue;
        if (e.what == 1) {
            void* hit = 0; short part = FindWindow(e.where, &hit);
            Rect drag = { 30, 0, 700, 1400 };
            if (hit != g_win) continue;
            if (part == 3) { if (FrontWindow() != g_win) SelectWindow(g_win); else click(&e); }
            else if (part == 6) { if (TrackGoAway(g_win, e.where)) g_quit = 1; }
            else if (part == 4) { if (FrontWindow() != g_win) SelectWindow(g_win); DragWindow(g_win, e.where, &drag); }
        } else if ((e.what == 3 || e.what == 5) && FrontWindow() == g_win) key(&e);
        else if (e.what == 6 && (void*)e.message == g_win) { BeginUpdate(g_win); draw_window(); EndUpdate(g_win); }
    }
    DisposeWindow(g_win);
    return 0;
}
