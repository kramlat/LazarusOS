/* app_palette.c - the Application menu torn off into a floating palette (Mac OS 8.5+).
 *
 * Drag from the open Application menu past its bottom edge and the list of running applications comes away as a small
 * window that stays on top: a title bar of stipple dots (drag it), a close box at the left, a zoom box at the right that
 * turns the list from a column (icon and name) into a row (icons), and a box beside it that switches between 16 and 32
 * pixel icons. Clicking an application brings it to the front. The look is the Platinum utility window made a little
 * darker and flatter.
 *
 * Like the Control Strip it draws straight onto the screen over the windows, takes its own clicks ahead of the Window
 * Manager, and is redrawn from the main loop so nothing stays on top of it. */
#define _FILE_DEFINED
#include <string.h>
#include "SystemTypes.h"
#include "System71StdLib.h"
#include "Finder/app_list.h"
#include "Finder/Icon/icon_types.h"
#include "Finder/Icon/icon_system.h"
#include "QuickDraw/QuickDraw.h"
#include "QuickDrawConstants.h"
#include "FontManager/FontManager.h"
#include "EventManager/EventManager.h"
#include "Appearance/Appearance.h"

extern QDGlobals qd;
extern void QD_SetScreenPort(void);
extern void SystemTask(void);
extern void EventPumpYield(void);
extern void UpdateCursorDisplay(void);
extern void InvalidateCursor(void);
extern uint8_t GetMouseButtons(void);
extern void GetMouse(Point* pt);
extern uint32_t TickCount(void);
extern void Screen_RepaintUnder(const Rect* r);

#define TITLE_H   14
#define BOX       9
#define PAD       4
#define kMaxApps  16

static Boolean g_visible;
static Boolean g_vertical = true;
static Boolean g_big;                 /* 32 pixel icons; else 16 */
static short   g_left = 200, g_top = 80;
static short   g_w, g_h;              /* the size it was last drawn at, so it can be taken away */
static uint32_t g_last;
static char    g_seen[256];           /* what was drawn, to notice a change */

/* the flat Platinum colours */
#define C_BODY   0xFFCACACAu
#define C_TITLE  0xFFBDBDBDu
#define C_DOT    0xFF5C5C5Cu
#define C_EDGE   0xFF000000u
#define C_BOX    0xFFD8D8D8u
#define C_BOXEDGE 0xFF3A3A3Au
#define C_FRONT  0xFF9C8FC4u          /* the front application: the menu's purple, lighter */

static const IconFamily* FamilyFor(const char* name) {
    if (strcmp(name, "Finder") == 0) return IconSys_Finder();
    FileKind fk; memset(&fk, 0, sizeof fk); fk.type = 'APPL';
    IconHandle r; memset(&r, 0, sizeof r);
    if (Icon_ResolveForNode(&fk, &r) && r.fam) return r.fam;
    return IconSys_Finder();
}

static short IconSize(void) { return g_big ? 32 : 16; }
static short RowH(void)     { return (short)(IconSize() + 6); }

/* the size the palette needs for what is running now */
static void Measure(const char** names, int n, short* w, short* h) {
    if (n < 1) n = 1;
    if (g_vertical) {
        short widest = 0;
        GrafPtr cp; GetPort(&cp); short sf = cp->txFont, ss = cp->txSize; Style sfc = cp->txFace;
        TextFont(3); TextSize(9); TextFace(0);
        for (int i = 0; i < n && names[i]; i++) { Str255 p; c2pstrcpy(p, names[i]); short tw = StringWidth(p); if (tw > widest) widest = tw; }
        TextFont(sf); TextSize(ss); TextFace(sfc);
        *w = (short)(PAD + IconSize() + 6 + widest + PAD + 2);
        if (*w < 80) *w = 80;
        *h = (short)(TITLE_H + 2 + n * RowH() + PAD);
    } else {
        *w = (short)(PAD * 2 + n * (IconSize() + 10));
        if (*w < 60) *w = 60;
        *h = (short)(TITLE_H + 2 + RowH() + PAD);
    }
}

static void Box(short x, short y, int kind) {
    Rect r = { y, x, (short)(y + BOX), (short)(x + BOX) };
    Appearance_PaintRectRGB(&r, C_BOXEDGE);
    Rect in = { (short)(y + 1), (short)(x + 1), (short)(y + BOX - 1), (short)(x + BOX - 1) };
    Appearance_PaintRectRGB(&in, C_BOX);
    if (kind == 1) { Rect z = { (short)(y + 2), (short)(x + 2), (short)(y + 6), (short)(x + 6) }; Appearance_PaintRectRGB(&z, C_BOXEDGE); Rect zi = { (short)(y + 3), (short)(x + 3), (short)(y + 5), (short)(x + 5) }; Appearance_PaintRectRGB(&zi, C_BOX); }
    if (kind == 2) { short s = g_big ? 5 : 3; short o = (short)((BOX - s) / 2); Rect q = { (short)(y + o), (short)(x + o), (short)(y + o + s), (short)(x + o + s) }; Appearance_PaintRectRGB(&q, C_BOXEDGE); }
}

static void Draw(void) {
    const char* names[kMaxApps]; int n = AppList_Running(names, kMaxApps);
    short w, h; Measure(names, n, &w, &h);
    g_w = w; g_h = h;
    GrafPtr keep; GetPort(&keep); QD_SetScreenPort();
    short sf = qd.thePort->txFont, ss = qd.thePort->txSize; Style sfc = qd.thePort->txFace;
    ClipRect(&qd.screenBits.bounds);

    Rect shd = { (short)(g_top + 1), (short)(g_left + 1), (short)(g_top + h + 1), (short)(g_left + w + 1) };
    Appearance_PaintRectRGB(&shd, 0xFF000000u);
    Rect frm = { g_top, g_left, (short)(g_top + h), (short)(g_left + w) };
    Appearance_PaintRectRGB(&frm, C_EDGE);
    Rect body = { (short)(g_top + 1), (short)(g_left + 1), (short)(g_top + h - 1), (short)(g_left + w - 1) };
    Appearance_PaintRectRGB(&body, C_BODY);

    /* the title bar: stipple dots in 2x2 squares on a 4 pixel pitch, a dot where the sum of the squares is even */
    Rect tb = { (short)(g_top + 1), (short)(g_left + 1), (short)(g_top + TITLE_H), (short)(g_left + w - 1) };
    Appearance_PaintRectRGB(&tb, C_TITLE);
    for (short y = (short)(tb.top + 2); y + 2 <= tb.bottom - 1; y += 2)
        for (short x = (short)(tb.left + 2); x + 2 <= tb.right - 1; x += 2)
            if ((((x - tb.left) / 2) + ((y - tb.top) / 2)) % 2 == 0) { Rect d = { y, x, (short)(y + 2), (short)(x + 2) }; Appearance_PaintRectRGB(&d, C_DOT); }
    Rect rule = { (short)(g_top + TITLE_H), (short)(g_left + 1), (short)(g_top + TITLE_H + 1), (short)(g_left + w - 1) };
    Appearance_PaintRectRGB(&rule, C_EDGE);
    /* the boxes clear a space in the dots so they read as buttons */
    Rect clr = { (short)(g_top + 2), (short)(g_left + 3), (short)(g_top + 2 + BOX), (short)(g_left + 4 + BOX + 1) }; Appearance_PaintRectRGB(&clr, C_TITLE);
    Rect clr2 = { (short)(g_top + 2), (short)(g_left + w - 25), (short)(g_top + 2 + BOX), (short)(g_left + w - 3) }; Appearance_PaintRectRGB(&clr2, C_TITLE);
    Box((short)(g_left + 4), (short)(g_top + 2), 0);
    Box((short)(g_left + w - 13), (short)(g_top + 2), 1);
    Box((short)(g_left + w - 24), (short)(g_top + 2), 2);

    const char* front = AppList_FrontmostName();
    short s = IconSize();
    for (int i = 0; i < n; i++) {
        Boolean isFront = front && strcmp(front, names[i]) == 0;
        short cx, cy, cw, ch;
        if (g_vertical) { cx = (short)(g_left + 2); cy = (short)(g_top + TITLE_H + 2 + i * RowH()); cw = (short)(w - 4); ch = RowH(); }
        else            { cx = (short)(g_left + PAD + i * (s + 10)); cy = (short)(g_top + TITLE_H + 2); cw = (short)(s + 10); ch = RowH(); }
        if (isFront) { Rect hl = { cy, cx, (short)(cy + ch), (short)(cx + cw) }; Appearance_PaintRectRGB(&hl, C_FRONT); }
        IconHandle ih; memset(&ih, 0, sizeof ih); ih.fam = FamilyFor(names[i]);
        short ix = g_vertical ? (short)(cx + 2) : (short)(cx + 5), iy = (short)(cy + 3);
        if (g_big) Icon_Draw32(&ih, ix, iy, false); else Icon_Draw16(&ih, ix, iy);
        if (g_vertical) {
            Str255 p; c2pstrcpy(p, names[i]);
            TextFont(3); TextSize(9); TextFace(0); ForeColor(blackColor);
            MoveTo((short)(ix + s + 6), (short)(cy + ch / 2 + 4)); DrawString(p);
        }
    }
    TextFont(sf); TextSize(ss); TextFace(sfc); ForeColor(blackColor);
    SetPort(keep);

    char sig[256]; sig[0] = 0;
    for (int i = 0; i < n; i++) { strncat(sig, names[i], 20); strcat(sig, "|"); }
    if (front) strncat(sig, front, 20);
    strncpy(g_seen, sig, sizeof g_seen - 1); g_seen[sizeof g_seen - 1] = 0;
}

static void Away(void) { Rect r = { g_top, g_left, (short)(g_top + g_h + 2), (short)(g_left + g_w + 2) }; Screen_RepaintUnder(&r); }

static void Clamp(void) {
    short W = (short)qd.screenBits.bounds.right, H = (short)qd.screenBits.bounds.bottom;
    if (g_left > W - g_w) g_left = (short)(W - g_w);
    if (g_left < 0) g_left = 0;
    if (g_top > H - g_h) g_top = (short)(H - g_h);
    if (g_top < 20) g_top = 20;
}

/* the palette's size changed (orientation, icon size): take the old one away, draw the new */
static void Relayout(void) {
    Rect old = { g_top, g_left, (short)(g_top + g_h + 2), (short)(g_left + g_w + 2) };
    const char* names[kMaxApps]; int n = AppList_Running(names, kMaxApps);
    short w, h; Measure(names, n, &w, &h); g_w = w; g_h = h; Clamp();
    Screen_RepaintUnder(&old);
    Draw(); InvalidateCursor();
}

/* follow the pointer by the title bar until the button is up */
static void DragBy(Point grab) {
    short offH = (short)(grab.h - g_left), offV = (short)(grab.v - g_top);
    while (GetMouseButtons() & 1) {
        SystemTask(); EventPumpYield(); UpdateCursorDisplay();
        Point m; GetMouse(&m);
        short nl = (short)(m.h - offH), nt = (short)(m.v - offV);
        short ol = g_left, ot = g_top; g_left = nl; g_top = nt; Clamp();
        if (g_left != ol || g_top != ot) {
            Rect old = { ot, ol, (short)(ot + g_h + 2), (short)(ol + g_w + 2) };
            Screen_RepaintUnder(&old); Draw(); InvalidateCursor();
        }
    }
}

/* From the Application menu: the pointer went past its bottom edge with the button down. */
void AppPalette_TearOff(Point where) {
    if (!g_visible) {
        g_visible = true;
        const char* names[kMaxApps]; int n = AppList_Running(names, kMaxApps);
        Measure(names, n, &g_w, &g_h);
        g_left = (short)(where.h - g_w / 2); g_top = (short)(where.v - TITLE_H / 2);
        Clamp(); Draw(); InvalidateCursor();
    }
    Point grab = where; if (grab.h < g_left || grab.h >= g_left + g_w) grab.h = (short)(g_left + g_w / 2);
    if (grab.v < g_top || grab.v >= g_top + TITLE_H) grab.v = (short)(g_top + TITLE_H / 2);
    DragBy(where);
}

Boolean AppPalette_IsVisible(void) { return g_visible; }

void AppPalette_Tick(void) {
    if (!g_visible) return;
    uint32_t now = TickCount();
    if (now - g_last < 8) return;
    g_last = now;
    const char* names[kMaxApps]; int n = AppList_Running(names, kMaxApps);
    short w, h; Measure(names, n, &w, &h);
    if (w != g_w || h != g_h) Relayout(); else Draw();     /* applications came or went, or something lies on top: draw again */
}

Boolean AppPalette_HandleEvent(EventRecord* ev) {
    if (!g_visible || !ev || ev->what != mouseDown) return false;
    Point p = ev->where;
    if (p.h < g_left || p.h >= g_left + g_w || p.v < g_top || p.v >= g_top + g_h) return false;
    short rx = (short)(p.h - g_left), ry = (short)(p.v - g_top);
    if (ry < TITLE_H) {
        if (rx >= 4 && rx < 4 + BOX && ry >= 2 && ry < 2 + BOX) {                        /* close box */
            while (GetMouseButtons() & 1) { SystemTask(); EventPumpYield(); UpdateCursorDisplay(); }
            g_visible = false; Away(); InvalidateCursor(); return true;
        }
        if (rx >= g_w - 13 && rx < g_w - 13 + BOX && ry >= 2 && ry < 2 + BOX) {          /* zoom box: column or row */
            while (GetMouseButtons() & 1) { SystemTask(); EventPumpYield(); UpdateCursorDisplay(); }
            g_vertical = !g_vertical; Relayout(); return true;
        }
        if (rx >= g_w - 24 && rx < g_w - 24 + BOX && ry >= 2 && ry < 2 + BOX) {          /* icon size */
            while (GetMouseButtons() & 1) { SystemTask(); EventPumpYield(); UpdateCursorDisplay(); }
            g_big = !g_big; Relayout(); return true;
        }
        DragBy(p); return true;
    }
    /* an application */
    const char* names[kMaxApps]; int n = AppList_Running(names, kMaxApps);
    int idx = g_vertical ? (ry - TITLE_H - 2) / RowH() : (rx - PAD) / (IconSize() + 10);
    while (GetMouseButtons() & 1) { SystemTask(); EventPumpYield(); UpdateCursorDisplay(); }
    if (ry >= TITLE_H + 2 && idx >= 0 && idx < n) { AppList_Choose((short)(4 + idx)); Draw(); }
    return true;
}
