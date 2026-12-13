/*
 * Apple Menu Options as a control panel: an LO64 PEF fragment that is the data fork of System Folder:Control Panels:Apple Menu Options
 * ('APPC' 'amop'). Original code against the Toolbox as the kernel exports it to user processes (include/Platform/UserAPI.h).
 *
 * Two groups: "Submenus" (On or Off, each beside a small picture of the Apple menu it gives) and "Recent Items" (remember recently
 * used items, and how many Documents, Applications and Servers to keep, 0 to 99). A choice takes effect at once: the options are
 * the kernel's (LZAppleMenu, MenuManager/AppleMenuOptions.h), which keeps them and rebuilds the Apple menu.
 */
#include "SystemTypes.h"
#include "UserMain.h"
#include "Platform/UserAPI.h"

enum { cpCheck = 1, cpRadio = 2, kGroupBoxProc = 160 };
enum { kWinW = 300, kWinH = 266 };
enum { kCounts = 3 };                          /* Documents, Applications, Servers */

static void* g_win;
static long g_cOn; static long g_cOff; static long g_cRem;
static int   g_quit;
static int   g_sub, g_rem;                     /* the options */
static int   g_n[kCounts];                     /* the counts */
static char  g_text[kCounts][4];               /* the counts as typed */
static int   g_focus = -1;                     /* the count being typed into, -1 for none */

static unsigned char g_ps[4][256]; static int g_psi;
static ConstStr255Param ps(const char* s) { unsigned char* p = g_ps[g_psi++ & 3]; int n = 0; while (s[n] && n < 255) { p[1 + n] = (unsigned char)s[n]; n++; } p[0] = (unsigned char)n; return p; }
static void text_at(short h, short v, const char* s) { MoveTo(h, v); DrawString(ps(s)); }
static void fill(short l, short t, short r, short b, unsigned long argb) { Rect rc = { t, l, b, r }; LZFillRGB(&rc, argb); }
static void frame(short l, short t, short r, short b) { Rect rc = { t, l, b, r }; FrameRect(&rc); }

static long pack(void) { return (g_sub ? 1 : 0) | (g_rem ? 2 : 0) | ((long)g_n[0] << 8) | ((long)g_n[1] << 16) | ((long)g_n[2] << 24); }
static void apply(void) { LZAppleMenu(1, pack()); }
static void load(void) {
    long p = LZAppleMenu(0, 0);
    g_sub = (p & 1) != 0; g_rem = (p & 2) != 0;
    g_n[0] = (int)((p >> 8) & 0xFF); g_n[1] = (int)((p >> 16) & 0xFF); g_n[2] = (int)((p >> 24) & 0xFF);
    for (int i = 0; i < kCounts; i++) {
        int v = g_n[i], n = 0; char t[4]; do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
        for (int k = 0; k < n; k++) g_text[i][k] = t[n - 1 - k];
        g_text[i][n] = 0;
    }
}

/* the typed counts become the options; an empty field is 0 (at most two digits can be typed, so 0 to 99) */
static void commit_counts(void) {
    for (int i = 0; i < kCounts; i++) { int v = 0; for (int k = 0; g_text[i][k]; k++) v = v * 10 + (g_text[i][k] - '0'); g_n[i] = v; }
    apply();
}

/* what the Apple menu looks like with submenus (a menu whose first item opens a second) and without (one flat menu) */
static void menu_picture(short x, short y, int withSubmenu) {
    fill(x, y, (short)(x + 22), (short)(y + 28), 0xFFFFFFFFul); frame(x, y, (short)(x + 22), (short)(y + 28));
    for (int i = 0; i < 4; i++) fill((short)(x + 4), (short)(y + 5 + i * 6), (short)(x + 14), (short)(y + 6 + i * 6), 0xFF000000ul);
    if (!withSubmenu) return;
    fill((short)(x + 15), (short)(y + 5), (short)(x + 17), (short)(y + 7), 0xFF000000ul);            /* the arrow on the first item */
    fill((short)(x + 12), (short)(y + 12), (short)(x + 34), (short)(y + 34), 0xFFFFFFFFul); frame((short)(x + 12), (short)(y + 12), (short)(x + 34), (short)(y + 34));
    for (int i = 0; i < 3; i++) fill((short)(x + 16), (short)(y + 17 + i * 5), (short)(x + 30), (short)(y + 18 + i * 5), 0xFF000000ul);
}

static Rect field_rect(int i) { short top = (short)(150 + i * 32); Rect r = { top, 212, (short)(top + 22), 252 }; return r; }

static void draw_field(int i) {
    Rect r = field_rect(i);
    LZThemeFrame(0, &r, 0);
    text_at((short)(r.left + 8), (short)(r.top + 15), g_text[i]);
    if (g_focus == i) { short cx = (short)(r.left + 8 + StringWidth(ps(g_text[i]))); fill(cx, (short)(r.top + 4), (short)(cx + 1), (short)(r.top + 18), 0xFF000000ul); }
}

static void draw_window(void) {
    Rect all = { 0, 0, kWinH, kWinW }; EraseRect(&all);
    DrawControls(g_win);                                     /* the group boxes are controls drawn first; what is drawn by hand goes on top */
    TextFont(3); TextSize(10); TextFace(0);
    menu_picture(104, 32, 1); menu_picture(224, 32, 0);
    static const char* const label[kCounts] = { "Documents:", "Applications:", "Servers:" };
    if (g_rem) for (int i = 0; i < kCounts; i++) { TextFace(1); text_at(48, (short)(166 + i * 32), label[i]); TextFace(0); draw_field(i); }
}

static void redraw(void) { SetPort(g_win); draw_window(); }

static void build(void) {
    Rect r;
    r = (Rect){ 38, 40, 54, 100 };    g_cOn  = NewControl(g_win, &r, ps("On"), 1, g_sub ? 1 : 0, 0, 1, cpRadio, 0);
    r = (Rect){ 38, 166, 54, 226 };   g_cOff = NewControl(g_win, &r, ps("Off"), 1, g_sub ? 0 : 1, 0, 1, cpRadio, 0);
    r = (Rect){ 128, 30, 144, 280 };  g_cRem = NewControl(g_win, &r, ps("Remember recently used items"), 1, g_rem ? 1 : 0, 0, 1, cpCheck, 0);
    /* the groups are created last, so they are drawn first (under the rest) */
    r = (Rect){ 8, 14, 96, 286 };     NewControl(g_win, &r, ps("Submenus"), 1, 0, 0, 0, kGroupBoxProc, 0);
    r = (Rect){ 108, 14, 254, 286 };  NewControl(g_win, &r, ps("Recent Items"), 1, 0, 0, 0, kGroupBoxProc, 0);
}

static void focus(int i) { if (g_focus >= 0 && g_focus != i) commit_counts(); g_focus = i; redraw(); }

static void click(EventRecord* e) {
    Point lp = e->where; SetPort(g_win); GlobalToLocal(&lp);
    long c = 0; short cp = FindControl(lp, g_win, &c);
    if (cp && c && (c == g_cOn || c == g_cOff || c == g_cRem)) {
        TrackControl(c, lp, 0);
        if (g_focus >= 0) { commit_counts(); g_focus = -1; }
        if (c == g_cOn || c == g_cOff) {
            g_sub = c == g_cOn;
            SetControlValue(g_cOn, g_sub ? 1 : 0); SetControlValue(g_cOff, g_sub ? 0 : 1);
        } else g_rem = GetControlValue(c) != 0;
        apply(); redraw();
        return;
    }
    if (g_rem) for (int i = 0; i < kCounts; i++) {
        Rect r = field_rect(i);
        if (lp.h >= r.left - 3 && lp.h < r.right + 3 && lp.v >= r.top - 3 && lp.v < r.bottom + 3) { focus(i); return; }
    }
    if (g_focus >= 0) { commit_counts(); g_focus = -1; redraw(); }
}

static void key(EventRecord* e) {
    if (g_focus < 0) return;
    char* t = g_text[g_focus]; int n = 0; while (t[n]) n++;
    unsigned char ch = (unsigned char)(e->message & 0xFF);
    if (ch == 8 || ch == 0x7F) { if (n) t[n - 1] = 0; }
    else if (ch >= '0' && ch <= '9') { if (n >= 2) return; t[n] = (char)ch; t[n + 1] = 0; }
    else if (ch == 9) { commit_counts(); g_focus = (g_focus + 1) % kCounts; }                     /* Tab: the next count */
    else if (ch == 13 || ch == 3) { commit_counts(); g_focus = -1; }
    else return;
    redraw();
}

int user_main(long arg) {
    (void)arg;
    Rect b = { 70, 100, 70 + kWinH + 25, 100 + kWinW + 12 };
    g_win = NewWindow(0, &b, ps("Apple Menu Options"), 1, 4, (void*)-1, 1, 0);
    if (!g_win) return 1;
    SetPort(g_win);
    load();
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
        } else if ((e.what == 3 || e.what == 5) && FrontWindow() == g_win) key(&e);
        else if (e.what == 6 && (void*)e.message == g_win) { BeginUpdate(g_win); draw_window(); EndUpdate(g_win); }
    }
    if (g_focus >= 0) commit_counts();
    DisposeControl(g_cOn); DisposeControl(g_cOff); DisposeControl(g_cRem);
    DisposeWindow(g_win);
    return 0;
}
