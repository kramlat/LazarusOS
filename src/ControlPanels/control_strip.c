/* control_strip.c - the Control Strip (see ControlStrip.h). */
#define _FILE_DEFINED
#include "Display/DisplayManager.h"
#include "ControlPanels/control_strip.h"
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

extern void hal_framebuffer_present(void);
extern uint32_t TickCount(void);
extern void InvalRect(const Rect* r);
extern Handle SaveMenuBits(const Rect* menuRect);
extern OSErr RestoreMenuBits(Handle bitsHandle);
extern OSErr DiscardMenuBits(Handle bitsHandle);
extern void serial_puts(const char* s);

#define STRIP_H   kControlStripTotalHeight
#define TILE_W    30
#define CAP_L     12          /* the outer end: a plain cap */
#define BTN_W     kControlStripScrollBtnWidth
#define GRIP_W    kControlStripTabWidth     /* the grip tab: collapses, expands and resizes the strip */
#define MAX_MODULES 8
extern QDGlobals qd;

/* ---------- the modules ---------- */
typedef struct { const char* file; ControlStripModuleProc proc; int loaded; } StripModule;
static int32_t mod_controlpanels(int32_t msg, intptr_t params, Rect* r, GrafPtr port);
static int32_t mod_resolution(int32_t msg, intptr_t params, Rect* r, GrafPtr port);
static int32_t mod_display(int32_t msg, intptr_t params, Rect* r, GrafPtr port);
static int32_t mod_sound(int32_t msg, intptr_t params, Rect* r, GrafPtr port);
static StripModule g_available[] = {                 /* file name in Control Strip Modules -> native module */
    { "Control Panels", mod_controlpanels, 0 },
    { "Monitor Resolution", mod_resolution, 0 },
    { "Display", mod_display, 0 },
    { "Sound Volume", mod_sound, 0 },
};
#define NAVAIL ((int)(sizeof g_available / sizeof g_available[0]))
static StripModule* g_mods[MAX_MODULES]; static int g_nmods;

static Boolean g_visible = true, g_expanded = true;
static uint32_t g_lastTick;
static Boolean g_right;                  /* docked to the right screen edge instead of the left */
static int g_lift;                       /* pixels above the bottom of the screen */
static int g_vis;                        /* tiles visible at once; 0 = all of them */
static int g_scroll;                     /* index of the first visible tile */

static void PR(int l, int t, int r, int b, uint32_t argb) { Rect rc; SetRect(&rc, (short)l, (short)t, (short)r, (short)b); Appearance_PaintRectRGB(&rc, 0xFF000000u | argb); }

static int strip_top(void) { return (int)qd.screenBits.bounds.bottom - STRIP_H - g_lift; }
static int tile_w(int i) { int w = (int)g_mods[i]->proc(sdevGetDisplayWidth, 0, 0, 0); return w > 8 ? w : TILE_W; }
static int vis_count(void) { int v = (g_vis > 0 && g_vis < g_nmods) ? g_vis : g_nmods; if (g_scroll + v > g_nmods) v = g_nmods - g_scroll; return v < 0 ? 0 : v; }
static Boolean can_scroll(void) { return g_vis > 0 && g_vis < g_nmods; }
static int tiles_width(void) { int w = 0, v = vis_count(); for (int i = 0; i < v; i++) w += tile_w(g_scroll + i); return w; }
static int strip_width(void) { return g_expanded ? CAP_L + BTN_W + tiles_width() + BTN_W + GRIP_W : GRIP_W; }
static int strip_x0(void) { return g_right ? (int)qd.screenBits.bounds.right - strip_width() : 0; }
static void strip_rect(Rect* r) { int x0 = strip_x0(); SetRect(r, (short)x0, (short)strip_top(), (short)(x0 + strip_width()), (short)(strip_top() + STRIP_H)); }

/* Repaints what is under a screen rectangle: the desktop and every window that reaches it. The strip's
 * own tracks vacate pixels when it shrinks, collapses or is moved. */
void Screen_RepaintUnder(const Rect* r);
static void repaint_under(const Rect* r) { Screen_RepaintUnder(r); }
void Screen_RepaintUnder(const Rect* r) {
    extern void PaintBehind(WindowPtr startWindow, RgnHandle clobberedRgn);
    extern WindowPtr FrontWindow(void);
    extern RgnHandle NewRgn(void);
    extern void RectRgn(RgnHandle, const Rect*);
    extern void DisposeRgn(RgnHandle);
    extern void DrawDesktop(void);
    /* The desktop first - its pattern and icons, clipped to the rectangle - since PaintBehind paints
     * windows and leaves uncovered desktop white; then every window that reaches the rectangle. */
    GrafPtr keep; GetPort(&keep); QD_SetScreenPort();
    ClipRect(r);
    DrawDesktop();
    ClipRect(&qd.screenBits.bounds);
    SetPort(keep);
    RgnHandle rgn = NewRgn();
    if (!rgn) return;
    RectRgn(rgn, r);
    PaintBehind(FrontWindow(), rgn);
    DisposeRgn(rgn);
}

/* The zinc skin of the menu bar, turned upside down: the strip is docked to the bottom, so its dark
 * edge is on top. One row of the supplied art per pixel row, scaled to the strip's height. */
static void zinc(int l, int t, int r, int b) {
    int top = strip_top();
    for (int y = t; y < b; y++) {
        int row = STRIP_H - 1 - (y - top);                                  /* mirrored */
        if (row < 0) row = 0;
        if (row >= STRIP_H) row = STRIP_H - 1;
        PR(l, y, r, y + 1, kZincMenuBarRows[(unsigned)row * ZINC_MENUBAR_H / STRIP_H]);
    }
}

static void bevel(int l, int t, int r, int b, uint32_t hi, uint32_t lo) {
    PR(l, t, r, t + 1, hi); PR(l, t, l + 1, b, hi); PR(l, b - 1, r, b, lo); PR(r - 1, t, r, b, lo);
}

static void draw_arrow_right(int x, int y) { for (int i = 0; i < 4; i++) PR(x + i, y + i, x + i + 1, y + 7 - i, 0x000000); }
static void draw_arrow_dir(int x, int y, int dir) {             /* a small triangle for the scroll buttons: dir -1 left, +1 right */
    for (int i = 0; i < 3; i++) { int cx = dir > 0 ? x + i : x + 2 - i; PR(cx, y + i, cx + 1, y + 5 - i, 0x000000); }
}
static void draw_round_button(int x, int y, Boolean enabled, int dir) {       /* a scroll button: a small round dome */
    uint32_t c = enabled ? 0xE6E6E6 : 0xC4C4C4;
    PR(x + 2, y + 2, x + 8, y + 8, c); PR(x + 3, y + 1, x + 7, y + 9, c); PR(x + 1, y + 3, x + 9, y + 7, c);
    if (enabled) draw_arrow_dir(x + 3, y + 2, dir); else PR(x + 3, y + 3, x + 6, y + 6, 0xA8A8A8);
}

static void draw_tile(int idx, int x) {
    int top = strip_top(), w = tile_w(idx);
    zinc(x, top, x + w, top + STRIP_H);
    PR(x + w - 2, top + 2, x + w - 1, top + STRIP_H - 1, 0x808080);               /* a groove between tiles */
    PR(x + w - 1, top + 2, x + w, top + STRIP_H - 1, 0xF4F4F4);
    Rect r; SetRect(&r, (short)(x + 3), (short)(top + 3), (short)(x + 3 + 18), (short)(top + 3 + 12));
    GrafPtr keep; GetPort(&keep);
    g_mods[idx]->proc(sdevDrawStatus, 0, &r, keep);
    draw_arrow_right(x + w - 8, top + 5);
}

static void draw_strip(void) {
    if (!g_visible) return;
    GrafPtr keep; GetPort(&keep); QD_SetScreenPort();
    int top = strip_top(), x = strip_x0();
    if (g_expanded) {
        zinc(x, top, x + CAP_L, top + STRIP_H);
        PR(x + 3, top + 4, x + 9, top + 14, 0x6A5AA8); PR(x + 4, top + 5, x + 8, top + 8, 0xD4C8FF);        /* the cap's little icon, in the purple */
        x += CAP_L;
        zinc(x, top, x + BTN_W, top + STRIP_H);
        draw_round_button(x + 1, top + 4, can_scroll() && g_scroll > 0, -1);                                /* scroll left */
        x += BTN_W;
        int v = vis_count();
        for (int i = 0; i < v; i++) { draw_tile(g_scroll + i, x); x += tile_w(g_scroll + i); }
        zinc(x, top, x + BTN_W, top + STRIP_H);
        draw_round_button(x + 1, top + 4, can_scroll() && g_scroll + v < g_nmods, +1);                      /* scroll right */
        x += BTN_W;
    }
    /* the grip tab: zinc with three ridges; clicking collapses/expands, dragging resizes */
    zinc(x, top, x + GRIP_W, top + STRIP_H);
    PR(x, top + 2, x + 1, top + STRIP_H, 0xF4F4F4);
    for (int i = 0; i < 3; i++) { PR(x + 3 + i * 3, top + 5, x + 4 + i * 3, top + 15, 0x6E6E6E); PR(x + 4 + i * 3, top + 5, x + 5 + i * 3, top + 15, 0xF4F4F4); }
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
static int popup_slider(int x, int value, int max, const char* label, void (*action)(int16_t)) {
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
            if (nv != v) { v = nv; if (action) action((int16_t)v); break; }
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
static int32_t mod_sound(int32_t msg, intptr_t params, Rect* r, GrafPtr port) {
    (void)port;
    switch (msg) {
        case sdevInitModule: return 0;
        case sdevGetDisplayWidth: return TILE_W;
        case sdevFeatures: return sdevWantMouseClicks;
        case sdevDrawStatus: icon_speaker(r); return 0;
        case sdevMouseClick: {
            int tileX = (int)(params & 0xFFFF);
            g_volume = popup_slider(tileX + 2, g_volume, 7, "vol", 0);
            return 1;
        }
        case sdevShowBalloonHelp: return 0;
        default: return 0;
    }
}

static int32_t mod_display(int32_t msg, intptr_t params, Rect* r, GrafPtr port) {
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

/* Monitor Resolution (the grid icon): every display with its modes; a click on a mode switches that display. */
static int32_t mod_resolution(int32_t msg, intptr_t params, Rect* r, GrafPtr port) {
    (void)port;
    switch (msg) {
        case sdevInitModule: return 0;
        case sdevGetDisplayWidth: return TILE_W;
        case sdevFeatures: return sdevWantMouseClicks;
        case sdevDrawStatus: icon_patterns(r); return 0;
        case sdevMouseClick: {
            enum { MAXI = 100 };
            static char text[MAXI][40]; PopItem items[MAXI]; int disp[MAXI], mode[MAXI]; int n = 0;
            int count = DM_Count();
            for (int d = 0; d < count && n < MAXI - 2; d++) {
                DMDisplayInfo inf; if (DM_GetInfo(d, &inf)) continue;
                if (count > 1) { snprintf(text[n], sizeof text[n], "%s", inf.name); items[n] = (PopItem){ text[n], false, false }; disp[n] = -1; mode[n] = -1; n++; }
                int nm = DM_CountModes(d);
                for (int m = 0; m < nm && n < MAXI; m++) {
                    int w, h; if (DM_GetMode(d, m, &w, &h)) continue;
                    snprintf(text[n], sizeof text[n], "%d x %d", w, h);
                    items[n] = (PopItem){ text[n], inf.canSwitch ? true : false, (w == inf.width && h == inf.height) ? true : false };
                    disp[n] = d; mode[n] = m; n++;
                }
            }
            if (count > 1 && n < MAXI) { snprintf(text[n], sizeof text[n], "Mirror Displays"); items[n] = (PopItem){ text[n], true, DM_GetMirror() ? true : false }; disp[n] = -2; mode[n] = -1; n++; }
            int c = popup_menu((int)(params & 0xFFFF), items, n);
            if (c >= 0 && disp[c] == -2) DM_SetMirror(!DM_GetMirror());
            else if (c >= 0 && disp[c] >= 0) {
                int w, h;
                if (!DM_GetMode(disp[c], mode[c], &w, &h)) DM_SetMode(disp[c], w, h);
            }
            return 0;
        }
        default: return 0;
    }
}

static int32_t mod_controlpanels(int32_t msg, intptr_t params, Rect* r, GrafPtr port) {
    (void)port;
    switch (msg) {
        case sdevInitModule: return 0;
        case sdevGetDisplayWidth: return TILE_W;
        case sdevFeatures: return sdevWantMouseClicks;
        case sdevDrawStatus: icon_folder(r); return 0;
        case sdevMouseClick: {
            static const char* names[] = { "Appearance", "Control Strip", "Date & Time", "Keyboard", "Labels", "Monitors & Sound", "Mouse", "Sound" };
            PopItem items[8]; for (int i = 0; i < 8; i++) { items[i].text = names[i]; items[i].enabled = true; items[i].checked = false; }
            int c = popup_menu((int)(params & 0xFFFF), items, 8);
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
        if (entries[i].type != kControlStripModuleFileType) continue;
        for (int k = 0; k < NAVAIL; k++) if (strcmp(entries[i].name, g_available[k].file) == 0) bind(&g_available[k]);
    }
    serial_puts("[Strip] modules loaded from Control Strip Modules\n");
    return g_nmods;
}

/* A module file was put in Control Strip Modules: load it now. */
void ControlStrip_ModuleDropped(const char* fileName) {
    for (int k = 0; k < NAVAIL; k++)
        if (strcmp(fileName, g_available[k].file) == 0) {
            bind(&g_available[k]);
            if (g_visible) { Rect r; strip_rect(&r); draw_strip(); }
        }
}

/* ---------- the host callbacks modules use ---------- */
bool SBIsControlStripVisible(void) { return g_visible; }
void SBShowHideControlStrip(bool showIt) { if (showIt) ControlStrip_Show(); else ControlStrip_Hide(); }

static struct { char name[32]; Handle data; } g_prefs[8];
int16_t SBSavePreferences(ConstStr255Param prefResourceName, Handle preferences) {
    /* Held in memory: "Control Strip Preferences" is written once the kernel can write the volume. */
    if (!prefResourceName || !preferences) return -50;
    for (int i = 0; i < 8; i++) {
        char nm[32]; size_t n = prefResourceName[0] > 31 ? 31 : prefResourceName[0]; memcpy(nm, &prefResourceName[1], n); nm[n] = 0;
        if (!g_prefs[i].data || strcmp(g_prefs[i].name, nm) == 0) { strcpy(g_prefs[i].name, nm); g_prefs[i].data = preferences; return 0; }
    }
    return -108;
}

void SBShowHelpString(const Rect* statusRect, ConstStr255Param helpString) {
    if (!statusRect || !helpString) return;
    GrafPtr keep; GetPort(&keep); QD_SetScreenPort();
    char text[200]; size_t n = (unsigned char)helpString[0]; if (n > 190) n = 190; memcpy(text, &helpString[1], n); text[n] = 0;
    TextFont(0); TextSize(12);
    int w = TextWidth(text, 0, (short)n) + 14, h = 22, l = statusRect->left, t = statusRect->top - h - 3;
    if (l + w > (int)qd.screenBits.bounds.right - 2) l = (int)qd.screenBits.bounds.right - w - 2;
    Rect under; SetRect(&under, (short)l, (short)t, (short)(l + w + 4), (short)(t + h + 4));
    Handle saved = SaveMenuBits(&under);
    PR(l + 3, t + 3, l + w + 3, t + h + 3, 0x434343); PR(l, t, l + w, t + h, 0xFFFFC8); bevel(l, t, l + w, t + h, 0x000000, 0x000000);
    ForeColor(blackColor); MoveTo((short)(l + 7), (short)(t + 15)); DrawText(text, 0, (short)n);
    hal_framebuffer_present();
    Point m0; GetMouse(&m0); uint32_t t0 = TickCount();
    for (;;) { SystemTask(); EventPumpYield(); UpdateCursorDisplay(); Point m; GetMouse(&m);
               if (m.h != m0.h || m.v != m0.v || TickCount() - t0 > 240) break; }
    if (saved) { RestoreMenuBits(saved); DiscardMenuBits(saved); }
    SetPort(keep);
}

int16_t SBTrackPopupMenu(const Rect* statusRect, MenuHandle theMenu) {
    extern short CountMenuItems(MenuHandle);
    extern void GetMenuItemText(MenuHandle, short, Str255);
    extern Boolean CheckMenuItemEnabled(MenuHandle, short);
    if (!statusRect || !theMenu) return 0;
    PopItem items[24]; static char texts[24][64];
    int n = CountMenuItems(theMenu); if (n > 24) n = 24;
    for (int i = 0; i < n; i++) { { Str255 ps; GetMenuItemText(theMenu, (short)(i + 1), ps); size_t l = ps[0] > 62 ? 62 : ps[0]; memcpy(texts[i], &ps[1], l); texts[i][l] = 0; } items[i].text = texts[i]; items[i].enabled = CheckMenuItemEnabled(theMenu, (short)(i + 1)); items[i].checked = false; }
    int c = popup_menu(statusRect->left, items, n);
    return (int16_t)(c >= 0 ? c + 1 : 0);
}

int16_t SBTrackSlider(const Rect* statusRect, int16_t ticksOnSlider, int16_t initialValue, void (*actionProc)(int16_t newValue)) {
    if (!statusRect || ticksOnSlider < 1) return initialValue;
    return (int16_t)popup_slider(statusRect->left + 2, initialValue, ticksOnSlider, "", actionProc);
}

/* ---------- the strip itself ---------- */
void ControlStrip_Show(void) {
    if (!g_nmods) ControlStrip_ScanModulesFolder();
    g_visible = true; draw_strip(); g_lastTick = TickCount();
}
void ControlStrip_Hide(void) {
    if (!g_visible) return;
    Rect r; strip_rect(&r); g_visible = false; repaint_under(&r);
}
void ControlStrip_Toggle(void) { if (g_visible) ControlStrip_Hide(); else ControlStrip_Show(); }
Boolean ControlStrip_IsVisible(void) { return g_visible; }

static void relayout(const Rect* old) { repaint_under(old); draw_strip(); }

void ControlStrip_Tick(void) {
    if (!g_visible) return;
    uint32_t now = TickCount();
    if (now - g_lastTick < 6) return;                      /* ~10 Hz: tickle the modules and keep the strip on top */
    g_lastTick = now;
    int need = 0;
    for (int i = 0; i < g_nmods; i++) {
        int32_t r = g_mods[i]->proc(sdevPeriodicTickle, 0, 0, 0);
        if (r & sdevNeedToSave) g_mods[i]->proc(sdevSaveSettings, 0, 0, 0);
        if (r & (sdevDirtyState | sdevResizeDisplay)) need = 1;
    }
    if (need) { Rect old; strip_rect(&old); relayout(&old); } else draw_strip();
}

/* Option-drag the whole strip: it slides up and down the screen's left or right edge. */
static void drag_strip(void) {
    const int top = 24, bottom = (int)qd.screenBits.bounds.bottom, W = (int)qd.screenBits.bounds.right;
    while (GetMouseButtons() & 1) {
        SystemTask(); EventPumpYield(); UpdateCursorDisplay();
        Point m; GetMouse(&m);
        int lift = bottom - m.v - STRIP_H / 2;
        if (lift < 0) lift = 0;
        if (lift > bottom - STRIP_H - top) lift = bottom - STRIP_H - top;
        Boolean right = m.h > W / 2;
        if (lift != g_lift || right != g_right) { Rect old; strip_rect(&old); g_lift = lift; g_right = right; relayout(&old); }
    }
}

/* Option-drag a tile sideways to reorder the modules. */
static void drag_tile(int idx) {
    int cur = idx;
    while (GetMouseButtons() & 1) {
        SystemTask(); EventPumpYield(); UpdateCursorDisplay();
        Point m; GetMouse(&m);
        int x = strip_x0() + CAP_L + BTN_W, target = cur;
        for (int i = 0; i < vis_count(); i++) { int w = tile_w(g_scroll + i); if (m.h >= x && m.h < x + w) target = g_scroll + i; x += w; }
        if (target != cur) { StripModule* t = g_mods[cur]; g_mods[cur] = g_mods[target]; g_mods[target] = t; cur = target; Rect r; strip_rect(&r); draw_strip(); }
    }
}

/* Drag the end tab: a click collapses or expands; dragging sideways sets how many tiles show. */
static void track_grip(Point start) {
    Rect old; strip_rect(&old);
    Boolean moved = false;
    while (GetMouseButtons() & 1) {
        SystemTask(); EventPumpYield(); UpdateCursorDisplay();
        Point m; GetMouse(&m);
        if (!moved && (m.h - start.h > 5 || start.h - m.h > 5)) moved = true;
        if (moved && g_expanded) {
            int fixed = CAP_L + BTN_W + BTN_W + GRIP_W, avail = (g_right ? (start.h - m.h) + strip_width() : m.h) - fixed, tiles = 0, used = 0;
            if (g_right) avail = strip_width() + (start.h - m.h) - fixed;
            for (int i = 0; i < g_nmods; i++) { int w = tile_w(i); if (used + w <= avail) { used += w; tiles = i + 1; } else break; }
            if (tiles < 1) tiles = 1;
            int vis = tiles >= g_nmods ? 0 : tiles;
            if (vis != g_vis) { Rect before; strip_rect(&before); g_vis = vis; if (g_scroll + vis_count() > g_nmods) g_scroll = 0; relayout(&before); }
        }
    }
    if (!moved) { g_expanded = !g_expanded; relayout(&old); }
}

Boolean ControlStrip_HandleEvent(EventRecord* ev) {
    if (!ev) return false;
    if (ev->what == keyDown || ev->what == autoKey) {            /* the hot key: Command-Control-S */
        unsigned char ch = (unsigned char)(ev->message & 0xFF);
        if ((ev->modifiers & cmdKey) && (ev->modifiers & controlKey) && (ch == 's' || ch == 'S' || ch == 0x13)) { ControlStrip_Toggle(); return true; }
        return false;
    }
    if (!g_visible || ev->what != mouseDown) return false;
    Rect r; strip_rect(&r); Point p = ev->where;
    if (p.h < r.left || p.h >= r.right || p.v < r.top || p.v >= r.bottom) return false;
    Boolean option = (ev->modifiers & optionKey) != 0;
    int gripLeft = g_right ? (g_expanded ? r.right - GRIP_W : r.left) : (g_expanded ? r.right - GRIP_W : r.left);
    if (p.h >= gripLeft) { track_grip(p); return true; }
    if (!g_expanded) return true;
    int x = r.left + CAP_L;
    if (p.h < x) { if (option) drag_strip(); return true; }
    if (p.h < x + BTN_W) { if (can_scroll() && g_scroll > 0) { Rect o; strip_rect(&o); g_scroll--; relayout(&o); } return true; }   /* scroll left */
    x += BTN_W;
    for (int i = 0; i < vis_count(); i++) {
        int w = tile_w(g_scroll + i);
        if (p.h >= x && p.h < x + w) {
            if (option) { drag_tile(g_scroll + i); return true; }
            Rect tr; SetRect(&tr, (short)x, r.top, (short)(x + w), r.bottom);
            int32_t res = g_mods[g_scroll + i]->proc(sdevMouseClick, (intptr_t)x, &tr, 0);
            if (res & sdevNeedToSave) g_mods[g_scroll + i]->proc(sdevSaveSettings, 0, 0, 0);
            draw_strip();
            return true;
        }
        x += w;
    }
    if (p.h >= x && p.h < x + BTN_W) {                                                                      /* scroll right */
        if (can_scroll() && g_scroll + vis_count() < g_nmods) { Rect o; strip_rect(&o); g_scroll++; relayout(&o); }
        return true;
    }
    return true;                                                 /* the strip owns its rectangle */
}

/* ---------- the Control Strip control panel ('APPC', creator 'sdev') ---------- */
#define PW 330
#define PH 164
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
    MoveTo(16, 112); DrawText("Hot key: Command-Control-S shows or hides the strip.", 0, 51);
    MoveTo(16, 128); DrawText("Option-drag moves it; drag the end tab to resize it.", 0, 51);
    MoveTo(16, 144); DrawText("Modules live in the Control Strip Modules folder.", 0, 49);
}

WindowPtr ControlStripPanel_GetWindow(void) { return g_panel; }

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
