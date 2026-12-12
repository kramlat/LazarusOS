/*
 * Mouse as a control panel: an LO64 PEF fragment that is the data fork of System Folder:Control Panels:Mouse ('APPC' 'mous').
 * Original code against the Toolbox as the kernel exports it to user processes (include/Platform/UserAPI.h). A slider sets how
 * fast the pointer follows the mouse; two checkboxes swap the buttons and give double-clicking more room. The settings are the
 * kernel's (LZSetting, ControlPanels/SystemSettings.h): a change takes effect at once and is saved.
 */
#include "SystemTypes.h"
#include "UserMain.h"
#include "Platform/UserAPI.h"
#include "ControlPanels/SystemSettings.h"

enum { kSlider = 48, cpCheck = 1 };

static void* g_win;
static long  g_speed, g_swap, g_assist;
static int   g_quit;

static long get_setting(long key) { return LZSetting(key, 0, 0); }
static long set_setting(long key, long value) { return LZSetting(key, value, 1); }

static unsigned char g_ps[4][256]; static int g_psi;
static ConstStr255Param ps(const char* s) { unsigned char* p = g_ps[g_psi++ & 3]; int n = 0; while (s[n] && n < 255) { p[1 + n] = (unsigned char)s[n]; n++; } p[0] = (unsigned char)n; return p; }
static void text_at(short h, short v, const char* s) { MoveTo(h, v); DrawString(ps(s)); }
static void group(short l, short t, short r, short b, const char* title) {
    Rect f = { (short)(t + 6), l, b, r }; FrameRect(&f);
    short w = StringWidth(ps(title));
    Rect gap = { t, (short)(l + 8), (short)(t + 12), (short)(l + 8 + w + 6) }; EraseRect(&gap);
    text_at((short)(l + 11), (short)(t + 11), title);
}

static void draw_window(void) {
    Rect all = { 0, 0, 200, 300 }; EraseRect(&all);
    TextFont(0); TextSize(12); TextFace(0);
    group(11, 5, 289, 82, "Mouse Tracking");
    text_at(22, 68, "Slow"); text_at(250, 68, "Fast");
    group(11, 92, 289, 190, "Buttons");
    DrawControls(g_win);
}

static void build(void) {
    Rect r;
    r = (Rect){ 34, 28, 54, 270 };   g_speed = NewControl(g_win, &r, ps("Tracking Speed"), 1, (short)get_setting(kMouseSpeed), 1, 10, kSlider, 0);
    r = (Rect){ 114, 24, 130, 280 }; g_swap = NewControl(g_win, &r, ps("Swap Left/Right Buttons"), 1, (short)get_setting(kMouseSwapButtons), 0, 1, cpCheck, 0);
    r = (Rect){ 140, 24, 156, 280 }; g_assist = NewControl(g_win, &r, ps("Assist with Double-Clicking"), 1, (short)get_setting(kMouseDoubleClickAssist), 0, 1, cpCheck, 0);
}

static void click(EventRecord* e) {
    Point lp = e->where; SetPort(g_win); GlobalToLocal(&lp);
    long c = 0; short cp = FindControl(lp, g_win, &c);
    if (!cp || !c) return;
    TrackControl(c, lp, 0);
    if (c == g_speed) set_setting(kMouseSpeed, GetControlValue(c));
    else if (c == g_swap) set_setting(kMouseSwapButtons, GetControlValue(c));
    else if (c == g_assist) set_setting(kMouseDoubleClickAssist, GetControlValue(c));
}

int user_main(long arg) {
    (void)arg;
    Rect b = { 60, 120, 60 + 200 + 25, 120 + 300 + 12 };
    g_win = NewWindow(0, &b, ps("Mouse"), 1, 4, (void*)-1, 1, 0);
    if (!g_win) return 1;
    SetPort(g_win);
    build();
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
        } else if (e.what == 6 && (void*)e.message == g_win) { BeginUpdate(g_win); draw_window(); EndUpdate(g_win); }
    }
    DisposeControl(g_speed); DisposeControl(g_swap); DisposeControl(g_assist);
    DisposeWindow(g_win);
    return 0;
}
