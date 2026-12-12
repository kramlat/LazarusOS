/*
 * General Controls as a control panel: an LO64 PEF fragment that is the data fork of System Folder:Control Panels:General
 * Controls ('APPC' 'misc'). Original code written against the Toolbox as the kernel exports it to user processes
 * (include/Platform/UserAPI.h). The window follows the arrangement of the classic panel's groups: Desktop, Menu Blinking,
 * Insertion Point Blinking and Documents. The settings live in the kernel (LZSetting, ControlPanels/GeneralControls.h):
 * a change is kept at once and is in the preferences file when the click ends.
 */
#include "SystemTypes.h"
#include "UserMain.h"
#include "Platform/UserAPI.h"
#include "ControlPanels/GeneralControls.h"
#include "ControlPanels/SystemSettings.h"

/* The settings are the kernel's: reached through the Toolbox call, not linked to. */
static long get_setting(long key) { return LZSetting(SETTING_KEY(kPanelGeneral, key), 0, 0); }
static long set_setting(long key, long value) { return LZSetting(SETTING_KEY(kPanelGeneral, key), value, 1); }

enum { kBox = 0, kSlider = 48 };
enum { cpCheck = 1, cpRadio = 2 };

static void* g_win;
static long  g_desktop, g_blink, g_caret, g_doc[3];
static int   g_quit;

static unsigned char g_ps[4][256]; static int g_psi;
static ConstStr255Param ps(const char* s) { unsigned char* p = g_ps[g_psi++ & 3]; int n = 0; while (s[n] && n < 255) { p[1 + n] = (unsigned char)s[n]; n++; } p[0] = (unsigned char)n; return p; }

static void text_at(short h, short v, const char* s) { MoveTo(h, v); DrawString(ps(s)); }
static void group(short l, short t, short r, short b, const char* title) {
    Rect f = { (short)(t + 6), l, b, r }; FrameRect(&f);
    short w = StringWidth(ps(title));
    Rect gap = { t, (short)(l + 8), (short)(t + 12), (short)(l + 8 + w + 6) }; EraseRect(&gap);
    text_at((short)(l + 11), (short)(t + 11), title);
}

/* The caret's slider has five places, from slow to fast: the interval in ticks for each. */
static long ticks_of(long place) { return kGCCaretSlow - place * (kGCCaretSlow - kGCCaretFast) / 4; }
static long place_of(long ticks) {
    long best = 0, bd = 1000;
    for (long p = 0; p <= 4; p++) { long d = ticks_of(p) > ticks ? ticks_of(p) - ticks : ticks - ticks_of(p); if (d < bd) { bd = d; best = p; } }
    return best;
}

static void draw_window(void) {
    Rect all = { 0, 0, 360, 350 }; EraseRect(&all);
    TextFont(0); TextSize(12); TextFace(0);
    group(11, 5, 337, 58, "Desktop");
    group(11, 68, 337, 148, "Menu Blinking");
    text_at(22, 130, "Off"); text_at(136, 130, "1"); text_at(214, 130, "2"); text_at(292, 130, "3");
    group(11, 158, 337, 238, "Insertion Point Blinking");
    text_at(22, 220, "Slow"); text_at(290, 220, "Fast");
    group(11, 248, 337, 358, "Documents");
    text_at(25, 284, "Open and Save dialogs start in:");
    DrawControls(g_win);
}

static void build(void) {
    Rect r;
    r = (Rect){ 30, 22, 46, 320 };   g_desktop = NewControl(g_win, &r, ps("Show Desktop when in background"), 1, (short)get_setting(kGCShowDesktopInBackground), 0, 1, cpCheck, 0);
    r = (Rect){ 92, 60, 112, 300 };  g_blink = NewControl(g_win, &r, ps("Menu Blink Slider"), 1, (short)get_setting(kGCMenuBlink), 0, 3, kSlider, 0);
    r = (Rect){ 182, 60, 202, 280 }; g_caret = NewControl(g_win, &r, ps("Insertion Point Slider"), 1, (short)place_of(get_setting(kGCCaretTicks)), 0, 4, kSlider, 0);
    static const char* const lbl[3] = { "Folder that is set by the application.", "Last folder used in the application.", "Documents folder." };
    long cur = get_setting(kGCDocFolder);
    for (int i = 0; i < 3; i++) {
        r = (Rect){ (short)(292 + i * 18), 24, (short)(308 + i * 18), 330 };
        g_doc[i] = NewControl(g_win, &r, ps(lbl[i]), 1, cur == i ? 1 : 0, 0, 1, cpRadio, 0);
    }
}

static void click(EventRecord* e) {
    Point lp = e->where; SetPort(g_win); GlobalToLocal(&lp);
    long c = 0; short cp = FindControl(lp, g_win, &c);
    if (!cp || !c) return;
    TrackControl(c, lp, 0);
    if (c == g_desktop) { if (cp != 0) set_setting(kGCShowDesktopInBackground, GetControlValue(c)); }
    else if (c == g_blink) set_setting(kGCMenuBlink, GetControlValue(c));
    else if (c == g_caret) set_setting(kGCCaretTicks, ticks_of(GetControlValue(c)));
    else for (int i = 0; i < 3; i++) if (c == g_doc[i]) {
        for (int k = 0; k < 3; k++) SetControlValue(g_doc[k], k == i ? 1 : 0);
        set_setting(kGCDocFolder, i);
    }
}

int user_main(long arg) {
    (void)arg;
    Rect b = { 50, 100, 50 + 360 + 25, 100 + 350 + 12 };
    g_win = NewWindow(0, &b, ps("General Controls"), 1, 4, (void*)-1, 1, 0);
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
    DisposeControl(g_desktop); DisposeControl(g_blink); DisposeControl(g_caret);
    for (int i = 0; i < 3; i++) DisposeControl(g_doc[i]);
    DisposeWindow(g_win);
    return 0;
}
