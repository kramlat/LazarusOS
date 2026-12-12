/* apple_menu_options_cdev.c - the Apple Menu Options control panel.
 *
 * Two groups, laid out as the original panel's: "Submenus" (On or Off, each with a small picture of the Apple menu it gives)
 * and "Recent Items" (remember recently used items, and how many Documents, Applications and Servers to keep, 0 to 99).
 * A choice takes effect at once: the settings are kept and the Apple menu is rebuilt (AppleMenuOptions_Set). */
#include <stdio.h>
#include <string.h>
#define _FILE_DEFINED
#include "SystemTypes.h"
#include "System71StdLib.h"
#include "QuickDraw/QuickDraw.h"
#include "QuickDraw/ColorQuickDraw.h"
#include "EventManager/EventManager.h"
#include "ProcessMgr/ProcessMgr.h"
#include "QuickDrawConstants.h"
#include "FontManager/FontManager.h"
#include "WindowManager/WindowManager.h"
#include "Appearance/Appearance.h"
#include "ControlPanels/apple_menu_options_cdev.h"
#include "MenuManager/AppleMenuOptions.h"
#include "main.h"

#define WIN_W   300
#define WIN_H   266

enum { fNone, fDocs, fApps, fServers };       /* which count is being typed into */

static WindowPtr g_win;
static int g_focus;                            /* the count being typed into: fDocs, fApps, fServers, or fNone */
static char g_text[3][4];                      /* the three counts as typed */

static void text_at(short x, short y, const char* s, short face) {
    Str255 ps; c2pstrcpy(ps, s);
    TextFont(3); TextSize(10); TextFace(face); ForeColor(blackColor);
    MoveTo(x, y); DrawString(ps);
    TextFace(0);
}
static short text_w(const char* s) { Str255 ps; c2pstrcpy(ps, s); TextFont(3); TextSize(10); return StringWidth(ps); }
static void boxfill(short l, short t, short r, short b, uint32_t argb) { Rect rc; SetRect(&rc, l, t, r, b); Appearance_PaintRectRGB(&rc, argb); }
static void boxframe(short l, short t, short r, short b) { Rect rc; SetRect(&rc, l, t, r, b); ForeColor(blackColor); FrameRect(&rc); }

static void counts_to_text(const AppleMenuOptions* o) {
    snprintf(g_text[0], sizeof g_text[0], "%d", o->documents);
    snprintf(g_text[1], sizeof g_text[1], "%d", o->applications);
    snprintf(g_text[2], sizeof g_text[2], "%d", o->servers);
}

/* a group: a frame with its title set into the top edge */
static void group(short l, short t, short r, short b, const char* title) {
    boxframe(l, (short)(t + 5), r, b);
    short w = text_w(title);
    boxfill((short)(l + 8), (short)(t + 1), (short)(l + 8 + w + 8), (short)(t + 10), 0xFFEEEEEEu);
    text_at((short)(l + 12), (short)(t + 9), title, 0);
}

static void radio(short x, short y, const char* label, Boolean on) {
    Rect rc; SetRect(&rc, x, y, (short)(x + 12), (short)(y + 12));
    ThemeButtonDrawInfo info = { kThemeStateActive, on ? kThemeButtonOn : kThemeButtonOff, 0 };
    DrawThemeButton(&rc, kThemeRadioButton, &info, NULL, NULL, NULL, 0);
    text_at((short)(x + 18), (short)(y + 10), label, 0);
}

/* what the Apple menu looks like with submenus: a menu of items whose first has an arrow into a second menu; without: one flat menu */
static void menu_picture(short x, short y, Boolean withSubmenu) {
    boxfill(x, y, (short)(x + 22), (short)(y + 28), 0xFFFFFFFFu); boxframe(x, y, (short)(x + 22), (short)(y + 28));
    for (int i = 0; i < 4; i++) boxfill((short)(x + 4), (short)(y + 5 + i * 6), (short)(x + 14), (short)(y + 6 + i * 6), 0xFF000000u);
    if (!withSubmenu) return;
    boxfill((short)(x + 15), (short)(y + 5), (short)(x + 17), (short)(y + 7), 0xFF000000u);             /* the arrow on the first item */
    boxfill((short)(x + 12), (short)(y + 12), (short)(x + 34), (short)(y + 34), 0xFFFFFFFFu); boxframe((short)(x + 12), (short)(y + 12), (short)(x + 34), (short)(y + 34));
    for (int i = 0; i < 3; i++) boxfill((short)(x + 16), (short)(y + 17 + i * 5), (short)(x + 30), (short)(y + 18 + i * 5), 0xFF000000u);
}

static Rect field_rect(int which) { Rect r; short top = (short)(150 + which * 32); SetRect(&r, 212, top, 252, (short)(top + 22)); return r; }

static void draw_field(int which, Boolean enabled) {
    Rect r = field_rect(which);
    boxfill(r.left, r.top, r.right, r.bottom, 0xFFFFFFFFu); boxframe(r.left - 1, r.top - 1, r.right + 1, r.bottom + 1);
    int id = fDocs + which;
    if (g_focus == id && enabled) { boxframe(r.left - 2, r.top - 2, r.right + 2, r.bottom + 2); boxframe(r.left - 3, r.top - 3, r.right + 3, r.bottom + 3); }
    if (enabled) { text_at((short)(r.left + 8), (short)(r.top + 15), g_text[which], 0); }
    if (enabled && g_focus == id) { short cx = (short)(r.left + 8 + text_w(g_text[which])); boxfill(cx, (short)(r.top + 4), (short)(cx + 1), (short)(r.top + 18), 0xFF000000u); }
}

static void draw(void) {
    AppleMenuOptions o = AppleMenuOptions_Get();
    Rect all = g_win->port.portRect; EraseRect(&all);
    group(14, 8, WIN_W - 14, 96, "Submenus");
    radio(44, 40, "On", o.submenus);   menu_picture(104, 32, true);
    radio(172, 40, "Off", !o.submenus); menu_picture(224, 32, false);
    group(14, 108, WIN_W - 14, WIN_H - 12, "Recent Items");
    {   Rect cb; SetRect(&cb, 30, 130, 42, 142);
        ThemeButtonDrawInfo info = { kThemeStateActive, o.remember ? kThemeButtonOn : kThemeButtonOff, 0 };
        DrawThemeButton(&cb, kThemeCheckBox, &info, NULL, NULL, NULL, 0);
        text_at(48, 140, "Remember recently used items", 1); }
    static const char* const label[3] = { "Documents:", "Applications:", "Servers:" };
    for (int i = 0; i < 3; i++) {
        if (o.remember) text_at(48, (short)(166 + i * 32), label[i], 1);
        else { TextFont(3); TextSize(10); TextFace(1); SetThemeTextColor(kThemeTextColorPushButtonInactive, 32, true); Str255 ps; c2pstrcpy(ps, label[i]); MoveTo(48, (short)(166 + i * 32)); DrawString(ps); ForeColor(blackColor); TextFace(0); }
        draw_field(i, o.remember);
    }
}

static void redraw(void) { GrafPtr keep; GetPort(&keep); SetPort((GrafPtr)g_win); draw(); SetPort(keep); }

void AppleMenuOptionsPanel_Open(void) {
    if (g_win) { SelectWindow(g_win); return; }
    AppleMenuOptions o = AppleMenuOptions_Get();
    counts_to_text(&o); g_focus = fNone;
    Rect b; SetRect(&b, 100, 70, 100 + WIN_W + 12, 70 + WIN_H + 25);   /* the bounds are the whole window: add the frame and title bar */
    static Str255 title; c2pstrcpy(title, "Apple Menu Options");
    g_win = NewWindow(NULL, &b, title, true, documentProc, (WindowPtr)-1L, true, 0);
    if (!g_win) return;
    /* a plain window port, as the About window uses: drawing into the offscreen buffer is not laid out for the panels */
    if (g_win->offscreenGWorld) { DisposeGWorld((GWorldPtr)g_win->offscreenGWorld); g_win->offscreenGWorld = NULL; }
    { GrafPtr keep; GetPort(&keep); SetPort((GrafPtr)g_win); Rect pr = g_win->port.portRect; InvalRect(&pr); SetPort(keep); }
    PostEvent(updateEvt, (unsigned long)(uintptr_t)g_win);          /* painted by the update, after the Window Manager has finished with the window */
}

static void close_panel(void) { if (g_win) { DisposeWindow(g_win); g_win = NULL; g_focus = fNone; } }

/* the typed count goes into the settings; an empty field is 0, and no more than two digits can be typed (0 to 99) */
static void commit_counts(void) {
    AppleMenuOptions o = AppleMenuOptions_Get();
    o.documents = (uint8_t)(g_text[0][0] ? atoi(g_text[0]) : 0);
    o.applications = (uint8_t)(g_text[1][0] ? atoi(g_text[1]) : 0);
    o.servers = (uint8_t)(g_text[2][0] ? atoi(g_text[2]) : 0);
    AppleMenuOptions_Set(&o);
}

static void focus(int id) {
    if (g_focus != fNone && g_focus != id) commit_counts();
    g_focus = id;
    redraw();
}

Boolean AppleMenuOptionsPanel_HandleEvent(EventRecord* ev) {
    if (!ev || !g_win) return false;
    switch (ev->what) {
        case updateEvt:
            if ((WindowPtr)(uintptr_t)ev->message != g_win) return false;
            BeginUpdate(g_win); { GrafPtr keep; GetPort(&keep); SetPort((GrafPtr)g_win); draw(); SetPort(keep); } EndUpdate(g_win);
            return true;
        case keyDown: case autoKey: {
            if (FrontWindow() != g_win || g_focus == fNone) return false;
            char* t = g_text[g_focus - fDocs]; size_t n = strlen(t);
            unsigned char ch = (unsigned char)(ev->message & charCodeMask);
            if (ch == 8 || ch == 0x7F) { if (n) t[n - 1] = 0; }
            else if (ch >= '0' && ch <= '9') { if (n >= 2) return true; t[n] = (char)ch; t[n + 1] = 0; }
            else if (ch == 9) { commit_counts(); g_focus = g_focus == fServers ? fDocs : g_focus + 1; redraw(); return true; }      /* Tab: the next count */
            else if (ch == 13 || ch == 3) { commit_counts(); g_focus = fNone; redraw(); return true; }
            else return true;
            redraw();
            return true;
        }
        case mouseDown: {
            WindowPtr w = NULL; short part = FindWindow(ev->where, &w);
            if (w != g_win) return false;
            if (part == inGoAway) { if (TrackGoAway(g_win, ev->where)) { if (g_focus != fNone) commit_counts(); close_panel(); } return true; }
            if (part == inDrag) { Rect lim = qd.screenBits.bounds; DragWindow(g_win, ev->where, &lim); return true; }
            if (part != inContent) return false;
            SelectWindow(g_win);
            GrafPtr keep; GetPort(&keep); SetPort((GrafPtr)g_win);
            Point p = ev->where; GlobalToLocal(&p); SetPort(keep);
            AppleMenuOptions o = AppleMenuOptions_Get();
            if (p.v >= 32 && p.v < 72 && p.h >= 40 && p.h < 150) { if (g_focus != fNone) { commit_counts(); g_focus = fNone; } o = AppleMenuOptions_Get(); o.submenus = true; AppleMenuOptions_Set(&o); redraw(); return true; }
            if (p.v >= 32 && p.v < 72 && p.h >= 168 && p.h < 262) { if (g_focus != fNone) { commit_counts(); g_focus = fNone; } o = AppleMenuOptions_Get(); o.submenus = false; AppleMenuOptions_Set(&o); redraw(); return true; }
            if (p.v >= 128 && p.v < 144 && p.h >= 28 && p.h < WIN_W - 20) {
                if (g_focus != fNone) { commit_counts(); g_focus = fNone; }
                o = AppleMenuOptions_Get(); o.remember = !o.remember; AppleMenuOptions_Set(&o); redraw(); return true;
            }
            if (o.remember) for (int i = 0; i < 3; i++) {
                Rect r = field_rect(i);
                if (p.h >= r.left - 3 && p.h < r.right + 3 && p.v >= r.top - 3 && p.v < r.bottom + 3) { focus(fDocs + i); return true; }
            }
            if (g_focus != fNone) { commit_counts(); g_focus = fNone; redraw(); }
            return true;
        }
        default: return false;
    }
}
