/* control_strip.c - the Control Strip (see ControlStrip.h). */
#define _FILE_DEFINED
#include <string.h>
#include "SystemTypes.h"
#include "System71StdLib.h"
#include "ControlPanels/ControlStrip.h"
#include "ControlPanels/CdevRegistry.h"
#include "FS/vfs.h"
#include "FS/hfs_types.h"
#include "QuickDraw/QuickDraw.h"
#include "QuickDrawConstants.h"
#include "FontManager/FontManager.h"
#include "WindowManager/WindowManager.h"
#include "EventManager/EventManager.h"
#include "Appearance/Appearance.h"
#include "PatternMgr/pattern_manager.h"
#include "zinc_menubar.h"

extern QDGlobals qd;
extern void QD_SetScreenPort(void);
extern void SystemTask(void);
extern void EventPumpYield(void);
extern void UpdateCursorDisplay(void);
extern uint8_t GetMouseButtons(void);
extern void GetMouse(Point* pt);
extern void hal_framebuffer_present(void);
extern uint32_t TickCount(void);
extern void InvalRect(const Rect* r);
extern Handle SaveMenuBits(const Rect* menuRect);
extern OSErr RestoreMenuBits(Handle bitsHandle);
extern OSErr DiscardMenuBits(Handle bitsHandle);
extern void serial_puts(const char* s);

#define STRIP_H   18
#define TILE_W    30
#define CAP_L     12          /* the left end: a plain cap */
#define BTN_W     12          /* scroll buttons */
#define GRIP_W    14          /* the right end: the grip tab that collapses and expands the strip */
#define MAX_MODULES 8

/* ---------- the modules ---------- */
typedef struct { const char* file; SdevProc proc; int loaded; } StripModule;
static long mod_controlpanels(long msg, long params, Rect* r, GrafPtr port);
static long mod_patterns(long msg, long params, Rect* r, GrafPtr port);
static long mod_display(long msg, long params, Rect* r, GrafPtr port);
static long mod_sound(long msg, long params, Rect* r, GrafPtr port);
static StripModule g_available[] = {                 /* file name in Control Strip Modules -> native module */
    { "Control Panels", mod_controlpanels, 0 },
    { "Desktop Patterns", mod_patterns, 0 },
    { "Display", mod_display, 0 },
    { "Sound Volume", mod_sound, 0 },
};
#define NAVAIL ((int)(sizeof g_available / sizeof g_available[0]))
static StripModule* g_mods[MAX_MODULES]; static int g_nmods;

static Boolean g_visible = true, g_expanded = true;
static uint32_t g_lastTick;

static void PR(int l, int t, int r, int b, uint32_t argb) { Rect rc; SetRect(&rc, (short)l, (short)t, (short)r, (short)b); Appearance_PaintRectRGB(&rc, 0xFF000000u | argb); }

/* The zinc skin of the menu bar, turned upside down: the strip is docked to the bottom edge, so its dark
 * edge is on top. One row of the supplied art per pixel row, scaled to the strip's height. */
static void zinc(int l, int t, int r, int b) {
    int top = (int)qd.screenBits.bounds.bottom - STRIP_H;
    for (int y = t; y < b; y++) {
        int row = STRIP_H - 1 - (y - top);                                  /* mirrored */
        if (row < 0) row = 0;
        if (row >= STRIP_H) row = STRIP_H - 1;
        PR(l, y, r, y + 1, kZincMenuBarRows[(unsigned)row * ZINC_MENUBAR_H / STRIP_H]);
    }
}

static int strip_top(void) { return (int)qd.screenBits.bounds.bottom - STRIP_H; }
static int strip_width(void) {
    if (!g_expanded) return GRIP_W;
    int w = CAP_L + BTN_W;
    for (int i = 0; i < g_nmods; i++) w += TILE_W;
    return w + BTN_W + GRIP_W;
}
static void strip_rect(Rect* r) { SetRect(r, 0, (short)strip_top(), (short)strip_width(), (short)(strip_top() + STRIP_H)); }

/* ---------- drawing ---------- */
static void bevel(int l, int t, int r, int b, uint32_t hi, uint32_t lo) {
    PR(l, t, r, t + 1, hi); PR(l, t, l + 1, b, hi); PR(l, b - 1, r, b, lo); PR(r - 1, t, r, b, lo);
}

static void draw_arrow_right(int x, int y) { for (int i = 0; i < 4; i++) PR(x + i, y + i, x + i + 1, y + 7 - i, 0x000000); }

static void draw_round_button(int x, int y, Boolean enabled) {       /* a scroll button: a small round dome */
    uint32_t c = enabled ? 0xE6E6E6 : 0xC4C4C4;
    PR(x + 2, y + 2, x + 8, y + 8, c); PR(x + 3, y + 1, x + 7, y + 9, c); PR(x + 1, y + 3, x + 9, y + 7, c);
    PR(x + 3, y + 3, x + 6, y + 6, enabled ? 0x7E43FF : 0xA8A8A8);
}

static void draw_tile(int idx, int x) {
    int top = strip_top();
    zinc(x, top, x + TILE_W, top + STRIP_H);
    PR(x + TILE_W - 2, top + 2, x + TILE_W - 1, top + STRIP_H - 1, 0x808080);      /* a groove between tiles */
    PR(x + TILE_W - 1, top + 2, x + TILE_W, top + STRIP_H - 1, 0xF4F4F4);
    Rect r; SetRect(&r, (short)(x + 3), (short)(top + 3), (short)(x + 3 + 18), (short)(top + 3 + 12));
    GrafPtr keep; GetPort(&keep);
    g_mods[idx]->proc(sdevDrawStatus, 0, &r, keep);
    draw_arrow_right(x + 22, top + 5);
}

static void draw_strip(void) {
    if (!g_visible) return;
    GrafPtr keep; GetPort(&keep); QD_SetScreenPort();
    int top = strip_top(), x = 0;
    if (g_expanded) {
        zinc(x, top, x + CAP_L, top + STRIP_H);
        PR(x + 3, top + 4, x + 9, top + 14, 0x6A5AA8); PR(x + 4, top + 5, x + 8, top + 8, 0xD4C8FF);        /* the left cap's little icon, in the purple */
        x += CAP_L;
        zinc(x, top, x + BTN_W, top + STRIP_H);
        draw_round_button(x + 1, top + 4, false);                                                          /* scroll left: nothing to scroll */
        x += BTN_W;
        for (int i = 0; i < g_nmods; i++, x += TILE_W) draw_tile(i, x);
        zinc(x, top, x + BTN_W, top + STRIP_H);
        draw_round_button(x + 1, top + 4, false);
        x += BTN_W;
    }
    /* the grip tab: lighter zinc with grip lines and a rounded outer corner; clicking it collapses or expands */
    zinc(x, top, x + GRIP_W, top + STRIP_H);
    PR(x, top + 2, x + 1, top + STRIP_H, 0xF4F4F4);
    for (int i = 0; i < 3; i++) { PR(x + 3 + i * 3, top + 5, x + 4 + i * 3, top + 15, 0x6E6E6E); PR(x + 4 + i * 3, top + 5, x + 5 + i * 3, top + 15, 0xF4F4F4); }
    PR(x + GRIP_W - 2, top, x + GRIP_W, top + 2, 0x000000 | 0x000000);
    SetPort(keep);
}

/* ---------- pop-ups ---------- */
typedef struct { const char* text; Boolean enabled; Boolean checked; } PopItem;

/* A pop-up menu above (x, top): tracks the mouse while the button is down; returns the item chosen (0-based) or -1. */
static int popup_menu(int x, const PopItem* items, int n) {
    GrafPtr keep; GetPort(&keep); QD_SetScreenPort();
    TextFont(0); TextSize(12); TextFace(0);
    int w = 60;
    for (int i = 0; i < n; i++) { int tw = TextWidth(items[i].text, 0, (short)strlen(items[i].text)) + 30; if (tw > w) w = tw; }
    int h = n * 16 + 4, l = x, t = strip_top() - h - 1;
    if (l + w > (int)qd.screenBits.bounds.right - 2) l = (int)qd.screenBits.bounds.right - w - 2;
    int hot = -1, result = -2;
    Rect under; SetRect(&under, (short)l, (short)t, (short)(l + w + 4), (short)(t + h + 4));
    Handle saved = SaveMenuBits(&under);                                                      /* what the pop-up covers */
    for (;;) {
        PR(l + 3, t + 3, l + w + 3, t + h + 3, 0x434343);                                  /* shadow */
        PR(l, t, l + w, t + h, 0xD6D6D6); bevel(l, t, l + w, t + h, 0xFFFFFF, 0x555555);
        for (int i = 0; i < n; i++) {
            int y = t + 2 + i * 16; Boolean on = (i == hot);
            if (on) PR(l + 2, y, l + w - 2, y + 16, 0x7E43FF);
            ForeColor(on ? whiteColor : blackColor);
            if (items[i].checked) { MoveTo((short)(l + 6), (short)(y + 12)); DrawText("\xC3", 0, 1); }
            if (!items[i].enabled) ForeColor(0x808080 & 0 ? blackColor : blackColor);
            MoveTo((short)(l + 18), (short)(y + 12)); DrawText(items[i].text, 0, (short)strlen(items[i].text));
            ForeColor(blackColor);
            if (!items[i].enabled && !on) { /* dimmed: lighten the text row with a pattern */ }
        }
        hal_framebuffer_present();
        for (;;) {
            SystemTask(); EventPumpYield(); UpdateCursorDisplay();
            Point m; GetMouse(&m);
            int nh = (m.h >= l && m.h < l + w && m.v >= t + 2 && m.v < t + 2 + n * 16) ? (m.v - t - 2) / 16 : -1;
            if (nh >= 0 && !items[nh].enabled) nh = -1;
            if (nh != hot) { hot = nh; break; }
            if (!(GetMouseButtons() & 1)) { result = hot; break; }
        }
        if (result != -2) break;
    }
    if (saved) { RestoreMenuBits(saved); DiscardMenuBits(saved); }
    SetPort(keep);
    FlushEvents(mDownMask | mUpMask, 0);
    return result;
}

/* A vertical slider pop-up (the volume): drag, release to set. Returns the new value 0..max. */
static int popup_slider(int x, int value, int max, const char* label) {
    GrafPtr keep; GetPort(&keep); QD_SetScreenPort();
    const int w = 34, h = 116, l = x, t = strip_top() - h - 1;
    int v = value;
    Rect under; SetRect(&under, (short)l, (short)t, (short)(l + w + 4), (short)(t + h + 4));
    Handle saved = SaveMenuBits(&under);
    for (;;) {
        PR(l + 3, t + 3, l + w + 3, t + h + 3, 0x434343);
        PR(l, t, l + w, t + h, 0xD6D6D6); bevel(l, t, l + w, t + h, 0xFFFFFF, 0x555555);
        PR(l + 15, t + 10, l + 19, t + h - 22, 0x3C3C3C);                                       /* the track */
        int ky = t + h - 22 - 4 - v * (h - 22 - 10 - 8) / max;
        PR(l + 8, ky - 3, l + 26, ky + 5, 0xE8E8E8); bevel(l + 8, ky - 3, l + 26, ky + 5, 0xFFFFFF, 0x555555);
        PR(l + 11, ky, l + 23, ky + 1, 0x7E43FF);
        TextFont(0); TextSize(12); ForeColor(blackColor);
        MoveTo((short)(l + 3), (short)(t + h - 6)); DrawText(label, 0, (short)strlen(label));
        hal_framebuffer_present();
        for (;;) {
            SystemTask(); EventPumpYield(); UpdateCursorDisplay();
            Point m; GetMouse(&m);
            int span = h - 22 - 10 - 8, nv = (t + h - 22 - 4 - m.v) * max / (span ? span : 1);
            if (nv < 0) nv = 0;
            if (nv > max) nv = max;
            if (!(GetMouseButtons() & 1)) { if (saved) { RestoreMenuBits(saved); DiscardMenuBits(saved); } SetPort(keep); FlushEvents(mDownMask | mUpMask, 0); return v; }
            if (nv != v) { v = nv; break; }
        }
    }
}

/* ---------- the built-in modules ---------- */
static void icon_folder(const Rect* r) {
    int x = r->left, y = r->top;
    PR(x + 1, y + 1, x + 8, y + 3, 0x3B3B9C); PR(x + 1, y + 2, x + 17, y + 11, 0x3B3B9C);
    PR(x + 2, y + 3, x + 16, y + 10, 0xB8C8FF); PR(x + 2, y + 3, x + 16, y + 4, 0xE6EEFF);
}
static void icon_patterns(const Rect* r) {
    int x = r->left + 2, y = r->top;
    PR(x, y, x + 14, y + 12, 0x444444);
    for (int j = 0; j < 5; j++) for (int i = 0; i < 6; i++) PR(x + 1 + i * 2, y + 1 + j * 2, x + 2 + i * 2, y + 2 + j * 2, ((i + j) & 1) ? 0xFFFFFF : 0x202020);
}
static void icon_display(const Rect* r) {
    int x = r->left + 1, y = r->top;
    PR(x, y, x + 16, y + 12, 0x4A4A4A); PR(x + 1, y + 1, x + 15, y + 11, 0x202020);
    static const uint32_t bars[4] = { 0xE02020, 0xF0D020, 0x20B020, 0x2040E0 };
    for (int i = 0; i < 4; i++) PR(x + 2 + i * 3, y + 2, x + 4 + i * 3, y + 10, bars[i]);
}
static void icon_speaker(const Rect* r) {
    int x = r->left + 1, y = r->top;
    PR(x + 1, y + 4, x + 5, y + 8, 0x3030C0);
    for (int i = 0; i < 5; i++) PR(x + 5 + i, y + 3 - i, x + 6 + i, y + 9 + i, 0x5050E0);
    PR(x + 11, y + 3, x + 12, y + 9, 0x9090D0); PR(x + 13, y + 1, x + 14, y + 11, 0xB0B0D8);
}

static int g_volume = 5;                                        /* 0..7 */
static long mod_sound(long msg, long params, Rect* r, GrafPtr port) {
    (void)port;
    switch (msg) {
        case sdevInitModule: return 0;
        case sdevGetDisplayWidth: return TILE_W;
        case sdevFeatures: return sdevWantMouseClicks;
        case sdevDrawStatus: icon_speaker(r); return 0;
        case sdevMouseClick: {
            int tileX = (int)(params & 0xFFFF);
            g_volume = popup_slider(tileX + 2, g_volume, 7, "vol");
            return 1;
        }
        case sdevShowBalloonHelp: return 0;
        default: return 0;
    }
}

static long mod_display(long msg, long params, Rect* r, GrafPtr port) {
    (void)port;
    switch (msg) {
        case sdevInitModule: return 0;
        case sdevGetDisplayWidth: return TILE_W;
        case sdevFeatures: return sdevWantMouseClicks;
        case sdevDrawStatus: icon_display(r); return 0;
        case sdevMouseClick: {
            char res[40]; snprintf(res, sizeof res, "%d x %d", (int)qd.screenBits.bounds.right, (int)qd.screenBits.bounds.bottom);
            PopItem items[] = { { res, true, true }, { "Millions of colors", true, true } };
            popup_menu((int)(params & 0xFFFF), items, 2);
            return 0;
        }
        default: return 0;
    }
}

static long mod_patterns(long msg, long params, Rect* r, GrafPtr port) {
    (void)port;
    switch (msg) {
        case sdevInitModule: return 0;
        case sdevGetDisplayWidth: return TILE_W;
        case sdevFeatures: return sdevWantMouseClicks;
        case sdevDrawStatus: icon_patterns(r); return 0;
        case sdevMouseClick: {
            PopItem items[] = { { "Marble Purple", true, false }, { "Gray", true, false }, { "Desktop Patterns...", true, false } };
            int c = popup_menu((int)(params & 0xFFFF), items, 3);
            if (c == 2) Cdev_Open("Desktop Patterns");
            else if (c == 0 || c == 1) {
                DesktopPref p = PM_GetSavedDesktopPref();
                p.usePixPat = (c == 0); p.patID = 16; p.ppatID = 16;
                PM_ApplyDesktopPref(&p);
            }
            return 0;
        }
        default: return 0;
    }
}

static long mod_controlpanels(long msg, long params, Rect* r, GrafPtr port) {
    (void)port;
    switch (msg) {
        case sdevInitModule: return 0;
        case sdevGetDisplayWidth: return TILE_W;
        case sdevFeatures: return sdevWantMouseClicks;
        case sdevDrawStatus: icon_folder(r); return 0;
        case sdevMouseClick: {
            static const char* names[] = { "Control Strip", "Date & Time", "Desktop Patterns", "Keyboard", "Labels", "Mouse", "Sound" };
            PopItem items[7]; for (int i = 0; i < 7; i++) { items[i].text = names[i]; items[i].enabled = true; items[i].checked = false; }
            int c = popup_menu((int)(params & 0xFFFF), items, 7);
            if (c >= 0) Cdev_Open(names[c]);
            return 0;
        }
        default: return 0;
    }
}

/* ---------- the modules folder ---------- */
static void bind(StripModule* m) { if (g_nmods < MAX_MODULES && !m->loaded && m->proc(sdevInitModule, 0, 0, 0) >= 0) { m->loaded = 1; g_mods[g_nmods++] = m; } }

int ControlStrip_ScanModulesFolder(void) {
    VRefNum vref = VFS_GetBootVRef(); CatEntry sys, dir;
    g_nmods = 0; for (int i = 0; i < NAVAIL; i++) g_available[i].loaded = 0;
    if (!VFS_Lookup(vref, 2, "System Folder", &sys) || !VFS_Lookup(vref, sys.id, "Control Strip Modules", &dir)) {
        serial_puts("[Strip] no Control Strip Modules folder\n"); return 0;
    }
    CatEntry entries[32]; int n = 0;
    if (!VFS_Enumerate(vref, dir.id, entries, 32, &n)) return 0;
    for (int i = 0; i < n; i++) {
        if (entries[i].type != 0x73646576u /* 'sdev' */) continue;
        for (int k = 0; k < NAVAIL; k++) if (strcmp(entries[i].name, g_available[k].file) == 0) bind(&g_available[k]);
    }
    serial_puts("[Strip] modules loaded from Control Strip Modules\n");
    return g_nmods;
}

/* ---------- the strip itself ---------- */
void ControlStrip_Show(void) {
    if (!g_nmods) ControlStrip_ScanModulesFolder();
    g_visible = true; draw_strip(); g_lastTick = TickCount();
}
void ControlStrip_Hide(void) {
    if (!g_visible) return;
    Rect r; strip_rect(&r); g_visible = false; InvalRect(&r);
}
void ControlStrip_Toggle(void) { if (g_visible) ControlStrip_Hide(); else ControlStrip_Show(); }
Boolean ControlStrip_IsVisible(void) { return g_visible; }

void ControlStrip_Tick(void) {
    if (!g_visible) return;
    uint32_t now = TickCount();
    if (now - g_lastTick < 6) return;                      /* ~10 Hz: tickle the modules and keep the strip on top */
    g_lastTick = now;
    for (int i = 0; i < g_nmods; i++) g_mods[i]->proc(sdevPeriodicTickle, 0, 0, 0);
    draw_strip();
}

Boolean ControlStrip_HandleEvent(EventRecord* ev) {
    if (!ev || !g_visible) return false;
    if (ev->what == updateEvt) { return false; }
    if (ev->what != mouseDown) return false;
    Rect r; strip_rect(&r); Point p = ev->where;
    if (p.h < r.left || p.h >= r.right || p.v < r.top || p.v >= r.bottom) return false;
    int x = 0;
    if (g_expanded) {
        x = CAP_L + BTN_W;
        for (int i = 0; i < g_nmods; i++, x += TILE_W)
            if (p.h >= x && p.h < x + TILE_W) {
                Rect tr; SetRect(&tr, (short)x, (short)r.top, (short)(x + TILE_W), (short)r.bottom);
                if (g_mods[i]->proc(sdevMouseClick, (long)(x & 0xFFFF), &tr, 0)) draw_strip();
                draw_strip();
                return true;
            }
        x += BTN_W + BTN_W;                                 /* skip the right scroll button: the grip tab follows */
        x = strip_width() - GRIP_W;
    }
    if (p.h >= (g_expanded ? strip_width() - GRIP_W : 0)) {     /* the grip tab */
        Rect all; SetRect(&all, 0, r.top, (short)strip_width(), r.bottom);
        g_expanded = !g_expanded;
        InvalRect(&all);                                         /* the strip changed width: repaint the old extent */
        draw_strip();
    }
    (void)x;
    return true;                                                 /* the strip owns its rectangle */
}

/* ---------- the Control Strip control panel ('APPC', creator 'sdev') ---------- */
#define PW 330
#define PH 150
static WindowPtr g_panel;

static void panel_draw(void) {
    Rect all = g_panel->port.portRect; EraseRect(&all);
    TextFont(0); TextSize(12); TextFace(0); ForeColor(blackColor);
    MoveTo(16, 26); DrawText("Control Strip", 0, 13);
    const char* labels[2] = { "Show Control Strip", "Hide Control Strip" };
    for (int i = 0; i < 2; i++) {
        short y = (short)(46 + i * 26);
        Rect o; SetRect(&o, 18, y, 30, (short)(y + 12)); FrameOval(&o);
        if ((i == 0) == g_visible) { Rect d; SetRect(&d, 21, (short)(y + 3), 27, (short)(y + 9)); PaintOval(&d); }
        MoveTo(40, (short)(y + 11)); DrawText(labels[i], 0, (short)strlen(labels[i]));
    }
    MoveTo(16, 118); DrawText("Click the tab at the end of the strip to collapse it.", 0, 51);
    MoveTo(16, 136); DrawText("Modules live in the Control Strip Modules folder.", 0, 49);
}

void ControlStripPanel_Open(void) {
    if (g_panel) { SelectWindow(g_panel); return; }
    Rect b; SetRect(&b, 140, 90, 140 + PW, 90 + PH);
    static Str255 title; c2pstrcpy(title, "Control Strip");
    g_panel = NewWindow(NULL, &b, title, true, documentProc, (WindowPtr)-1L, true, 0);
    if (!g_panel) return;
    GrafPtr keep; GetPort(&keep); SetPort((GrafPtr)g_panel); panel_draw(); SetPort(keep);
}

Boolean ControlStripPanel_HandleEvent(EventRecord* ev) {
    if (!ev || !g_panel) return false;
    switch (ev->what) {
        case updateEvt:
            if ((WindowPtr)(uintptr_t)ev->message != g_panel) return false;
            BeginUpdate(g_panel); { GrafPtr k; GetPort(&k); SetPort((GrafPtr)g_panel); panel_draw(); SetPort(k); } EndUpdate(g_panel);
            return true;
        case mouseDown: {
            WindowPtr w = NULL; short part = FindWindow(ev->where, &w);
            if (w != g_panel) return false;
            if (part == inGoAway) { if (TrackGoAway(g_panel, ev->where)) { DisposeWindow(g_panel); g_panel = NULL; } return true; }
            if (part == inDrag) { Rect lim = qd.screenBits.bounds; DragWindow(g_panel, ev->where, &lim); return true; }
            if (part != inContent) return false;
            SelectWindow(g_panel);
            GrafPtr k; GetPort(&k); SetPort((GrafPtr)g_panel); Point p = ev->where; GlobalToLocal(&p);
            for (int i = 0; i < 2; i++) {
                short y = (short)(46 + i * 26);
                if (p.v >= y - 2 && p.v < y + 16 && p.h >= 14 && p.h < 200) {
                    if (i == 0) ControlStrip_Show(); else ControlStrip_Hide();
                    panel_draw();
                }
            }
            SetPort(k);
            return true;
        }
        default: return false;
    }
}
