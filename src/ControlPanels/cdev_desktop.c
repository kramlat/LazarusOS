/*
 * Desktop Patterns - control panel (an APPC)
 *
 * One window: a large preview of the chosen pattern tiled across it, a scroll bar that
 * flips through the patterns, "n/total" under the preview, and a "Set Desktop Pattern"
 * button. The patterns are the 'PAT ' resources 16-47 (8x8, 1 bit), then the colour 'ppat'
 * tiles in the System file: 128 (the marble) and 129 up (the tiles drawn by
 * scripts/gen_patterns.pl). Nothing on the desktop changes until the button is pressed.
 *
 * Desktop Patterns is meant to be superseded by Desktop Pictures and then the Appearance
 * Manager, so this stays a thin panel over the Pattern Manager.
 */

#include "ControlPanels/DesktopPatterns.h"
#include "PatternMgr/pattern_manager.h"
#include "PatternMgr/pattern_resources.h"
#include "ControlManager/ControlManager.h"
#include "WindowManager/WindowManager.h"
#include "QuickDraw/QuickDraw.h"
#include "QuickDrawConstants.h"
#include "EventManager/EventManager.h"
#include "Appearance/Appearance.h"
#include "Finder/Icon/icon_port.h"
#include "System71StdLib.h"
#include <string.h>

extern QDGlobals qd;
extern UInt32 TickCount(void);
extern void TextFont(short font);
extern void TextSize(short size);
extern void TextFace(short face);
extern short StringWidth(ConstStr255Param s);
extern void HLock(Handle h);
extern void HUnlock(Handle h);
extern Size GetHandleSize(Handle h);
extern void DisposeHandle(Handle h);

#define pushButProc 0

/* the pattern list: PAT 16..47, ppat 128 (marble), ppat 129..(128+kExtraTiles) */
#define kPatCount     32
#define kExtraTiles   41
#define kTotal        (kPatCount + 1 + kExtraTiles)

/* layout, in the window's local coordinates */
#define kPrevL   8
#define kPrevT   8
#define kPrevR   222
#define kPrevB   206
#define kBarT    230
#define kBarB    246
#define kBarL    8
#define kBarR    222
#define kArrowW  16
#define kThumbW  18

static WindowPtr     gWin = NULL;
static GrafPtr       gPrevPort = NULL;
static ControlHandle gSetButton = NULL;
static int           gIndex = 0;                 /* the pattern shown */
static DesktopPref   gPref;

static uint32_t      gTile[512 * 512];           /* the decoded tile of the pattern shown */
static uint16_t      gTileW = 8, gTileH = 8;
static int           gZoom = 4;

/* ---- the pattern list -------------------------------------------------------------- */

static Boolean index_is_ppat(int i)  { return i >= kPatCount; }
static int16_t index_to_id(int i)    { return (int16_t)(i < kPatCount ? 16 + i : (i == kPatCount ? 128 : 129 + (i - kPatCount - 1))); }

static int index_from_pref(const DesktopPref* p) {
    if (p->usePixPat) {
        if (p->ppatID == 16 || p->ppatID == 128) return kPatCount;
        if (p->ppatID >= 129 && p->ppatID < 129 + kExtraTiles) return kPatCount + 1 + (p->ppatID - 129);
        return kPatCount;
    }
    if (p->patID >= 16 && p->patID < 16 + kPatCount) return p->patID - 16;
    return 0;
}

/* Decode pattern i into gTile / gTileW / gTileH. */
static void load_tile(int i) {
    gTileW = gTileH = 8;
    for (int k = 0; k < 64; k++) gTile[k] = 0xFFC0C0C0u;
    if (!index_is_ppat(i)) {
        Pattern pat;
        if (PM_LoadPAT(index_to_id(i), &pat)) {
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < 8; x++)
                    gTile[y * 8 + x] = ((pat.pat[y] >> (7 - x)) & 1) ? 0xFF000000u : 0xFFFFFFFFu;
        }
    } else {
        Handle h = PM_LoadPPAT(index_to_id(i));
        if (h) {
            HLock(h);
            uint16_t w, hh;
            if (DecodePixPat((const uint8_t*)*h, (size_t)GetHandleSize(h), gTile, &w, &hh)) { gTileW = w; gTileH = hh; }
            HUnlock(h);
            DisposeHandle(h);
        }
    }
    /* small tiles are shown magnified so the preview reads at a glance */
    gZoom = gTileW <= 8 ? 4 : (gTileW <= 32 ? 2 : 1);
}

/* ---- drawing ----------------------------------------------------------------------- */

static void paint_box(short l, short t, short r, short b, uint32_t argb) {
    Rect rc; SetRect(&rc, l, t, r, b); Appearance_PaintRectRGB(&rc, argb);
}

static void draw_preview(void) {
    SetPort((GrafPtr)gWin);
    for (int y = kPrevT + 1; y < kPrevB - 1; y++) {
        int ty = (((y - kPrevT - 1) / gZoom) % gTileH);
        const uint32_t* row = gTile + ty * gTileW;
        for (int x = kPrevL + 1; x < kPrevR - 1; x++)
            IconPort_WritePixel(x, y, row[((x - kPrevL - 1) / gZoom) % gTileW] | 0xFF000000u);
    }
    paint_box(kPrevL, kPrevT, kPrevR, kPrevT + 1, 0xFF000000u);
    paint_box(kPrevL, kPrevB - 1, kPrevR, kPrevB, 0xFF000000u);
    paint_box(kPrevL, kPrevT, kPrevL + 1, kPrevB, 0xFF000000u);
    paint_box(kPrevR - 1, kPrevT, kPrevR, kPrevB, 0xFF000000u);
}

static void draw_counter(void) {
    Rect r; SetRect(&r, kPrevR - 60, kPrevB + 2, kPrevR, kPrevB + 16);
    EraseRect(&r);
    char buf[16]; snprintf(buf, sizeof buf, "%d/%d", gIndex + 1, kTotal);
    Str255 ps; c2pstrcpy(ps, buf);
    TextFont(0); TextSize(9); TextFace(0); ForeColor(33);
    MoveTo((short)(kPrevR - 2 - StringWidth(ps)), (short)(kPrevB + 13));
    DrawString(ps);
}

static short thumb_left(void) {
    short track = (kBarR - kArrowW) - (kBarL + kArrowW) - kThumbW;
    return (short)(kBarL + kArrowW + (kTotal > 1 ? gIndex * track / (kTotal - 1) : 0));
}

static void draw_arrow(short l, Boolean left) {
    paint_box(l, kBarT, l + kArrowW, kBarB, 0xFFD9D9D9u);
    paint_box(l, kBarT, l + kArrowW, kBarT + 1, 0xFF6A6A6Au);
    paint_box(l, kBarB - 1, l + kArrowW, kBarB, 0xFF6A6A6Au);
    paint_box(left ? l : l + kArrowW - 1, kBarT, left ? l + 1 : l + kArrowW, kBarB, 0xFF6A6A6Au);
    short cx = (short)(l + kArrowW / 2), cy = (short)((kBarT + kBarB) / 2);
    for (int k = 0; k < 4; k++) {
        short x = left ? (short)(cx - 2 + k) : (short)(cx + 2 - k);
        paint_box(x, (short)(cy - k), (short)(x + 1), (short)(cy + k + 1), 0xFF303030u);
    }
}

static void draw_bar(void) {
    SetPort((GrafPtr)gWin);
    short tl = kBarL + kArrowW, tr = kBarR - kArrowW;
    paint_box(tl, kBarT, tr, kBarB, 0xFFB4B4B4u);                 /* the track */
    paint_box(tl, kBarT, tr, kBarT + 1, 0xFF6A6A6Au);
    paint_box(tl, kBarB - 1, tr, kBarB, 0xFF6A6A6Au);
    draw_arrow(kBarL, true);
    draw_arrow((short)(kBarR - kArrowW), false);
    short t = thumb_left();                                  /* the thumb: raised, with grip lines */
    paint_box(t, kBarT, (short)(t + kThumbW), kBarB, 0xFF6A6A6Au);
    paint_box((short)(t + 1), kBarT + 1, (short)(t + kThumbW - 1), kBarB - 1, 0xFFE6E6E6u);
    paint_box((short)(t + 1), kBarT + 1, (short)(t + kThumbW - 1), kBarT + 2, 0xFFFFFFFFu);
    for (int k = 0; k < 3; k++) {
        short gx = (short)(t + 6 + k * 3);
        paint_box(gx, kBarT + 4, (short)(gx + 1), kBarB - 4, 0xFF6A6A6Au);
    }
    ForeColor(33);
}

static void draw_all(void) {
    SetPort((GrafPtr)gWin);
    Rect all = gWin->port.portRect;
    EraseRect(&all);
    draw_preview();
    draw_counter();
    draw_bar();
    DrawControls(gWin);
}

static void select_index(int i) {
    if (i < 0) i = 0;
    if (i > kTotal - 1) i = kTotal - 1;
    if (i == gIndex) return;
    gIndex = i;
    load_tile(gIndex);
    draw_preview();
    draw_counter();
    draw_bar();
}

/* ---- the scroll bar ---------------------------------------------------------------- */

static void track_bar(Point pt) {
    short t = thumb_left();
    if (pt.h < kBarL + kArrowW || pt.h >= kBarR - kArrowW) {
        Boolean left = pt.h < kBarL + kArrowW;
        UInt32 next = TickCount() + 20;
        select_index(gIndex + (left ? -1 : 1));
        while (StillDown()) {                                /* held: repeat after a pause */
            Point m; GetMouse(&m);
            Boolean on = left ? (m.h >= kBarL && m.h < kBarL + kArrowW) : (m.h >= kBarR - kArrowW && m.h < kBarR);
            if (on && TickCount() >= next) { select_index(gIndex + (left ? -1 : 1)); next = TickCount() + 3; }
        }
    } else if (pt.h < t || pt.h >= t + kThumbW) {            /* the track: a page at a time */
        select_index(gIndex + (pt.h < t ? -8 : 8));
    } else {                                                 /* the thumb: drag */
        short grab = (short)(pt.h - t);
        short track = (kBarR - kArrowW) - (kBarL + kArrowW) - kThumbW;
        while (StillDown()) {
            Point m; GetMouse(&m);
            int pos = m.h - grab - (kBarL + kArrowW);
            if (pos < 0) pos = 0;
            if (pos > track) pos = track;
            select_index((pos * (kTotal - 1) + track / 2) / track);
        }
    }
}

/* ---- set the desktop --------------------------------------------------------------- */

static void set_desktop_pattern(void) {
    DesktopPref pref = gPref;
    pref.usePixPat = index_is_ppat(gIndex);
    if (pref.usePixPat) pref.ppatID = index_to_id(gIndex); else pref.patID = index_to_id(gIndex);
    PM_SaveDesktopPref(&pref);
    PM_ApplyDesktopPref(&pref);
    gPref = pref;
}

/* ---- window ------------------------------------------------------------------------ */

void OpenDesktopCdev(void) {
    if (gWin) { SelectWindow(gWin); return; }

    Rect winRect;
    SetRect(&winRect, 50, 50, 50 + (kPrevR + kPrevL), 50 + 316);
    static Str255 winTitle;
    c2pstrcpy(winTitle, "Desktop Patterns");
    gWin = NewWindow(NULL, &winRect, winTitle, true, documentProc, (WindowPtr)-1L, true, 0);
    if (!gWin) return;

    GetPort(&gPrevPort);
    SetPort((GrafPtr)gWin);
    ForeColor(33);
    BackColor(30);

    Rect b;
    SetRect(&b, 31, 256, 31 + 170, 256 + 24);
    static Str255 setTitle;
    c2pstrcpy(setTitle, "Set Desktop Pattern");
    gSetButton = NewControl(gWin, &b, setTitle, true, 0, 0, 1, pushButProc, 0);

    gPref = PM_GetSavedDesktopPref();
    gIndex = index_from_pref(&gPref);
    load_tile(gIndex);

    draw_all();
    ShowWindow(gWin);
}

void CloseDesktopCdev(void) {
    if (!gWin) return;
    if (gPrevPort) { SetPort(gPrevPort); gPrevPort = NULL; }
    DisposeWindow(gWin);
    gWin = NULL;
    gSetButton = NULL;
}

Boolean DesktopPatterns_HandleEvent(EventRecord* event) {
    if (!event || !gWin) return false;

    switch (event->what) {
        case updateEvt:
            if ((WindowPtr)(uintptr_t)event->message != gWin) return false;
            BeginUpdate(gWin);
            draw_all();
            EndUpdate(gWin);
            return true;

        case keyDown:
        case autoKey: {
            if (FrontWindow() != gWin) return false;
            char c = (char)(event->message & 0xFF);
            if (c == 0x1C) { select_index(gIndex - 1); return true; }
            if (c == 0x1D) { select_index(gIndex + 1); return true; }
            return false;
        }

        case mouseDown: {
            WindowPtr w;
            short part = FindWindow(event->where, &w);
            if (w != gWin) return false;
            switch (part) {
                case inContent: {
                    if (FrontWindow() != gWin) SelectWindow(gWin);
                    SetPort((GrafPtr)gWin);
                    Point where = event->where;
                    GlobalToLocal(&where);
                    ControlHandle control;
                    if (FindControl(where, gWin, &control) && control) {
                        if (TrackControl(control, where, NULL) && control == gSetButton) set_desktop_pattern();
                    } else if (where.v >= kBarT && where.v < kBarB && where.h >= kBarL && where.h < kBarR) {
                        track_bar(where);
                    }
                    break;
                }
                case inDrag:
                    DragWindow(gWin, event->where, &qd.screenBits.bounds);
                    break;
                case inGoAway:
                    if (TrackGoAway(gWin, event->where)) CloseDesktopCdev();
                    break;
            }
            return true;
        }

        default:
            break;
    }
    return false;
}

Boolean DesktopPatterns_IsWindow(WindowPtr window) { return window != NULL && window == gWin; }
WindowPtr DesktopPatterns_GetWindow(void) { return gWin; }
