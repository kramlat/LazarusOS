/*
 * Disk First Aid: an LO64 PEF application ('APPL' 'dfas'), in Applications:Disk Tools. The system offers it after a start-up that
 * follows an improper shut down. Pick a disk, choose Verify, and read the report. Verify only reads: the checking is the kernel's
 * (LZVolCheck, FS/volcheck.h), done a few steps at a time here so the window stays alive and shows how far it has got.
 * Original code against the Toolbox as the kernel exports it to user processes (include/Platform/UserAPI.h).
 */
#include "SystemTypes.h"
#include "UserMain.h"
#include "Platform/UserAPI.h"

enum { kWinW = 380, kWinH = 300, kMaxVols = 6, kRowH = 18, kReportLines = 8, kStepsPerTurn = 40 };
enum { cpPush = 0 };

static void* g_win;
static long  g_verify;                         /* the Verify button */
static int   g_quit, g_running, g_sel;
static int   g_nvol; static long g_vref[kMaxVols]; static char g_vname[kMaxVols][34];
static int   g_shown;                          /* report lines drawn so far */

static unsigned char g_ps[4][256]; static int g_psi;
static ConstStr255Param ps(const char* s) { unsigned char* p = g_ps[g_psi++ & 3]; int n = 0; while (s[n] && n < 255) { p[1 + n] = (unsigned char)s[n]; n++; } p[0] = (unsigned char)n; return p; }
static void text_at(short h, short v, const char* s) { MoveTo(h, v); DrawString(ps(s)); }

static Rect row_rect(int i) { return (Rect){ (short)(28 + i * kRowH), 12, (short)(28 + (i + 1) * kRowH), 368 }; }
static Rect report_rect(void) { return (Rect){ 190, 12, 294, 368 }; }

static void draw_volumes(void) {
    for (int i = 0; i < g_nvol; i++) {
        Rect r = row_rect(i); EraseRect(&r);
        text_at(20, (short)(r.top + 13), g_vname[i]);
        if (i == g_sel) InvertRect(&r);
    }
}

static void draw_report(void) {
    Rect r = report_rect(); EraseRect(&r); LZThemeFrame(1, &r, 0);
    int n = (int)LZVolCheck(4, 0, 0, 0), first = n > kReportLines ? n - kReportLines : 0;
    char line[100];
    for (int i = first; i < n; i++) {
        if (LZVolCheck(3, i, line, sizeof line) < 0) break;
        text_at(18, (short)(r.top + 14 + (i - first) * 12), line);
    }
    g_shown = n;
}

static void draw_status(void) {
    Rect r = { 148, 110, 172, 368 }; EraseRect(&r);
    char b[48]; long v = LZVolCheck(4, 2, 0, 0); int k = 0;
    const char* pre = g_running ? "Checking... " : "Ready. ";
    while (*pre) b[k++] = *pre++;
    if (g_running || v) {
        char t[12]; int m = 0; do { t[m++] = (char)('0' + v % 10); v /= 10; } while (v);
        while (m) b[k++] = t[--m];
        const char* post = " items"; while (*post) b[k++] = *post++;
    }
    b[k] = 0;
    text_at(112, 164, b);
}

static void draw_window(void) {
    Rect all = { 0, 0, kWinH, kWinW }; EraseRect(&all);
    TextFont(0); TextSize(12); TextFace(0);
    text_at(12, 20, "Select a disk to check:");
    Rect box = { 27, 11, (short)(28 + kMaxVols * kRowH + 1), 369 }; LZThemeFrame(1, &box, 0);
    draw_volumes();
    draw_status();
    text_at(12, 185, "Report:");
    draw_report();
    DrawControls(g_win);
}

static void load_volumes(void) {
    g_nvol = 0;
    for (int i = 0; i < kMaxVols; i++) {
        long v = LZVolCheck(0, i, g_vname[g_nvol], sizeof g_vname[0]);
        if (v < 0) break;
        g_vref[g_nvol++] = v;
    }
}

static void begin(void) {
    if (g_running || !g_nvol) return;
    if (LZVolCheck(1, g_vref[g_sel], 0, 0) < 0) return;
    g_running = 1; SetPort(g_win); draw_report(); draw_status();
}

static void work(void) {
    if (!g_running) return;
    for (int i = 0; i < kStepsPerTurn; i++) if (!LZVolCheck(2, 0, 0, 0)) { g_running = 0; break; }
    SetPort(g_win); draw_status();
    if (g_shown != (int)LZVolCheck(4, 0, 0, 0)) draw_report();
}

static void click(EventRecord* e) {
    Point lp = e->where; SetPort(g_win); GlobalToLocal(&lp);
    long c = 0; short cp = FindControl(lp, g_win, &c);
    if (cp && c) { if (TrackControl(c, lp, 0) && c == g_verify) begin(); return; }
    for (int i = 0; i < g_nvol; i++) {
        Rect r = row_rect(i);
        if (!g_running && lp.h >= r.left && lp.h < r.right && lp.v >= r.top && lp.v < r.bottom) { g_sel = i; draw_volumes(); return; }
    }
}

int user_main(long arg) {
    (void)arg;
    Rect b = { 60, 120, 60 + kWinH + 25, 120 + kWinW + 12 };
    g_win = NewWindow(0, &b, ps("Disk First Aid"), 1, 4, (void*)-1, 1, 0);
    if (!g_win) return 1;
    SetPort(g_win);
    load_volumes();
    { Rect r = { 148, 12, 170, 98 }; g_verify = NewControl(g_win, &r, ps("Verify"), 1, 0, 0, 1, cpPush, 0); }
    for (;;) {
        EventRecord e;
        if (g_quit) break;
        if (!WaitNextEvent(0xFFFF, &e, g_running ? 0 : 6, 0) || !e.what) { work(); continue; }
        if (e.what == 1) {
            void* hit = 0; short part = FindWindow(e.where, &hit);
            Rect drag = { 30, 0, 700, 1400 };
            if (hit != g_win) continue;
            if (part == 3) { if (FrontWindow() != g_win) SelectWindow(g_win); else click(&e); }
            else if (part == 6) { if (TrackGoAway(g_win, e.where)) g_quit = 1; }
            else if (part == 4) { if (FrontWindow() != g_win) SelectWindow(g_win); DragWindow(g_win, e.where, &drag); }
        } else if (e.what == 6 && (void*)e.message == g_win) { BeginUpdate(g_win); draw_window(); EndUpdate(g_win); }
    }
    DisposeControl(g_verify);
    DisposeWindow(g_win);
    return 0;
}
